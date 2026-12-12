#include "fullscreencontroller.h"
#include "videosurface.h"
#include "playback/player.h"
#include "ui/actions/playeractions.h"
#include "ui/controls/controlbar.h"
#include "ui/playlist/playlisthost.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QMainWindow>
#include <QMouseEvent>
#include <QSlider>
#include <QVBoxLayout>
#include <windows.h>

FullscreenController::FullscreenController(WindowWidgets widgets, const Player &player)
    : QObject(&widgets.window), ui_(widgets), player_(player)
{
    hideTimer_.setSingleShot(true);
    hideTimer_.setInterval(2500);
    connect(&hideTimer_, &QTimer::timeout, this, &FullscreenController::hideControls);
    connect(&ui_.actions, &PlayerActions::invoked, this, &FullscreenController::revealControls);
    connect(ui_.actions.get(PlayerActions::Fullscreen), &QAction::triggered, this, &FullscreenController::toggleFullscreen);
}

bool FullscreenController::isImmersive() const
{
    return ui_.window.isFullScreen() && !fullscreenWithControls_;
}

bool FullscreenController::restoreMaximized() const
{
    return ui_.window.isFullScreen() ? wasMaximized_ : ui_.window.isMaximized();
}

QRect FullscreenController::windowedGeometry() const
{
    if (ui_.window.isFullScreen() && geometryBeforeFullscreen_.isValid()) return geometryBeforeFullscreen_;
    return ui_.window.isMaximized() || ui_.window.isFullScreen() || ui_.window.isMinimized() ? ui_.window.normalGeometry() : ui_.window.geometry();
}

void FullscreenController::toggleFullscreen()
{
    if (!ui_.window.isFullScreen()) {
        enterFullscreen(false);
    } else if (fullscreenWithControls_ || restoreFullscreenWithControls_) {
        restoreFullscreenWithControls_ = fullscreenWithControls_;
        fullscreenWithControls_ = !fullscreenWithControls_;
        updateControls();
    } else {
        leaveFullscreen();
    }
    ui_.video.setFocus();
}

void FullscreenController::toggleMaximize()
{
    if (isImmersive()) {
        fullscreenWithControls_ = true;
        restoreFullscreenWithControls_ = false;
        updateControls();
    } else if (ui_.window.isFullScreen()) {
        leaveFullscreen();
    } else if (ui_.window.isMaximized()) {
        ui_.window.showNormal();
    } else {
        enterFullscreen(true);
    }
    ui_.video.setFocus();
}

void FullscreenController::enterFullscreen(bool withControls)
{
    // On Windows, Qt can report a different normal rectangle after the native frame changes.
    geometryBeforeFullscreen_ = windowedGeometry();
    wasMaximized_ = ui_.window.isMaximized();
    fullscreenWithControls_ = withControls;
    restoreFullscreenWithControls_ = false;
    ui_.window.showFullScreen();
}

void FullscreenController::leaveFullscreen()
{
    if (wasMaximized_) ui_.window.showMaximized();
    else ui_.window.showNormal();
}

void FullscreenController::updateControls()
{
    const bool immersive = isImmersive();
    ui_.actions.setFullscreen(immersive);
    emit modeChanged();
    hideTimer_.stop();
    const bool show = !immersive || player_.state() == Player::State::Error || ui_.surface.resumePromptOpen();
    ui_.topBar.setVisible(show);
    ui_.controls.setVisible(show);
    if (show) {
        ui_.window.unsetCursor();
        if (immersive) hideTimer_.start();
    } else {
        ui_.window.setCursor(Qt::BlankCursor);
    }
}

void FullscreenController::windowStateChanged()
{
    const bool fullscreen = ui_.window.isFullScreen();
    auto *layout = static_cast<QVBoxLayout *>(ui_.window.centralWidget()->layout());
    if (fullscreen && layout->indexOf(&ui_.topBar) >= 0) {
        layout->removeWidget(&ui_.topBar);
        ui_.topBar.setGeometry(0, 0, ui_.window.centralWidget()->width(), ui_.topBar.height());
    } else if (!fullscreen && layout->indexOf(&ui_.topBar) < 0) layout->insertWidget(0, &ui_.topBar);
    ui_.surface.setFullscreen(fullscreen, fullscreen ? ui_.topBar.height() : 0);
    ui_.playlist.setFullscreen(fullscreen);
    updateControls();
}

void FullscreenController::activationChanged()
{
    if (!ui_.window.isActiveWindow()) {
        ui_.window.unsetCursor();
        hideTimer_.stop();
        ui_.video.cancelInput();
        ui_.controls.cancelSeekPreview();
    } else if (isImmersive()) {
        if (ui_.topBar.isVisible() || ui_.controls.isVisible()) hideTimer_.start();
        else ui_.window.setCursor(Qt::BlankCursor);
    }
}

void FullscreenController::revealControls()
{
    if (!isImmersive()) return;
    ui_.topBar.show();
    ui_.topBar.raise();
    ui_.controls.show();
    ui_.controls.raise();
    ui_.window.unsetCursor();
    hideTimer_.start();
}

bool FullscreenController::controlsBusy() const
{
    return !ui_.window.isActiveWindow() || QApplication::activePopupWidget() || QApplication::activeModalWidget()
        || ui_.opacity.isSliderDown() || ui_.controls.seekPreviewActive() || ui_.video.gestureActive() || ui_.playlist.overlayVisible()
        || ui_.surface.resumePromptOpen() || player_.state() == Player::State::Error;
}

QWidget *FullscreenController::barAt(QPoint globalPosition) const
{
    const auto point = ui_.window.centralWidget()->mapFromGlobal(globalPosition);
    const auto bounds = ui_.window.centralWidget()->rect();
    if (!bounds.contains(point)) {
        // High-DPI rounding can place the last physical pixel one logical pixel outside the window.
        if (!bounds.adjusted(-1, -1, 1, 1).contains(point)) return nullptr;
        const auto monitor = MonitorFromWindow(reinterpret_cast<HWND>(ui_.window.winId()), MONITOR_DEFAULTTONULL);
        POINT cursor{};
        if (!monitor || !GetCursorPos(&cursor) || MonitorFromPoint(cursor, MONITOR_DEFAULTTONULL) != monitor)
            return nullptr;
    }
    if (point.y() < ui_.topBar.height()) return &ui_.topBar;
    if (point.y() >= bounds.height() - ui_.controls.height()) return &ui_.controls;
    return nullptr;
}

void FullscreenController::updateHover(QPoint globalPosition, Qt::MouseButtons buttons)
{
    if (!isImmersive()) return;
    const auto *hoveredBar = barAt(globalPosition);
    const bool canHide = buttons == Qt::NoButton && !controlsBusy();
    const auto updateBar = [this, canHide](QWidget *bar, bool hovered) {
        if (hovered) {
            bar->show();
            bar->raise();
        } else if (canHide && bar->isVisible()) {
            const auto *focus = QApplication::focusWidget();
            if (focus && bar->isAncestorOf(focus)) ui_.video.setFocus(Qt::MouseFocusReason);
            bar->hide();
        }
    };
    updateBar(&ui_.topBar, hoveredBar == &ui_.topBar);
    updateBar(&ui_.controls, hoveredBar == &ui_.controls);
    ui_.window.unsetCursor();
    hideTimer_.start();
}

void FullscreenController::hideControls()
{
    if (!isImmersive()) return;
    auto *focus = QApplication::focusWidget();
    const bool controlFocus = focus && (ui_.controls.isAncestorOf(focus) || ui_.topBar.isAncestorOf(focus));
    const auto *hoveredBar = barAt(QCursor::pos());
    const bool pointerInControls = hoveredBar && hoveredBar->isVisible();
    if (controlsBusy() || controlFocus || pointerInControls || QApplication::mouseButtons() != Qt::NoButton) {
        hideTimer_.start(); return;
    }
    ui_.topBar.hide();
    ui_.controls.hide();
    ui_.window.setCursor(Qt::BlankCursor);
}

void FullscreenController::handleEvent(QWidget *widget, QEvent *event)
{
    if (!ui_.window.isFullScreen() || !widget || widget->window() != &ui_.window) return;
    switch (event->type()) {
    case QEvent::Resize:
        if (widget == ui_.window.centralWidget()) ui_.topBar.resize(ui_.window.centralWidget()->width(), ui_.topBar.height());
        break;
    case QEvent::MouseMove: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        updateHover(mouse->globalPosition().toPoint(), mouse->buttons());
        break;
    }
    case QEvent::Leave:
        if (widget == &ui_.window) updateHover(QCursor::pos(), QApplication::mouseButtons());
        break;
    case QEvent::MouseButtonRelease: {
        if (!isImmersive()) break;
        const auto *mouse = static_cast<QMouseEvent *>(event);
        QWidget *bar = nullptr;
        if (ui_.topBar.isAncestorOf(widget)) bar = &ui_.topBar;
        else if (ui_.controls.isAncestorOf(widget)) bar = &ui_.controls;
        if (bar && mouse->buttons() == Qt::NoButton
            && !bar->rect().contains(bar->mapFromGlobal(mouse->globalPosition().toPoint()))) {
            // Let the slider finish its drag before deciding whether to hide the bar.
            QTimer::singleShot(0, this, [this] { updateHover(QCursor::pos(), QApplication::mouseButtons()); });
        }
        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
    case QEvent::KeyPress:
        revealControls(); break;
    default: break;
    }
}
