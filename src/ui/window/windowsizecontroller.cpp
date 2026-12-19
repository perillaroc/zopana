#include "windowsizecontroller.h"
#include "videosurface.h"
#include "windowsizing.h"
#include "ui/actions/playeractions.h"
#include "ui/controls/controlbar.h"
#include "ui/playlist/playlisthost.h"
#include "video/videowidget.h"

#include <QAction>
#include <QEvent>
#include <QLayout>
#include <QMainWindow>
#include <QScopedValueRollback>
#include <QScreen>
#include <QWindow>
#include <cmath>
#include <utility>

WindowSizeController::WindowSizeController(WindowWidgets widgets) : QObject(&widgets.window), ui_(widgets)
{
    connect(ui_.actions.get(PlayerActions::Scale100), &QAction::triggered, &ui_.video, &VideoWidget::resetView);
    for (int i = 0; i < 5; ++i) {
        connect(ui_.actions.get(PlayerActions::Id(PlayerActions::Scale50 + i)), &QAction::triggered, this,
                [this, i] { scheduleVideoResize(i == 4 ? 0.0 : .5 * (i + 1)); });
    }
    videoResizeTimer_.setSingleShot(true);
    connect(&videoResizeTimer_, &QTimer::timeout, this, &WindowSizeController::resizeForVideo);
    playlistDockExtent_ = ui_.playlist.dockExtent();
    connect(&ui_.playlist, &PlaylistHost::changed, this, [this] {
        const int extent = ui_.playlist.dockExtent();
        if (std::exchange(playlistDockExtent_, extent) == extent) return;
        if (sizePolicy_ == WindowSizePolicy::LastGeometry)
            ui_.playlist.clearVideoSizing();
        else
            scheduleVideoResize();
    });
}

void WindowSizeController::setVideoSize(QSize size)
{
    if (size.isEmpty()) cancelVideoResize();
    if (std::exchange(videoSize_, size) != size) scheduleVideoResize();
}

void WindowSizeController::endMove()
{
    if (!std::exchange(movingWindow_, false)) return;
    if (std::exchange(resizingWindow_, false)) emit interactiveResizeChanged(false);
    resumeResize();
}

void WindowSizeController::resumeResize()
{
    if (videoResizeDeferred_) scheduleVideoResize();
}

void WindowSizeController::manualResize()
{
    if (applyingVideoResize_) return;
    if (movingWindow_ && !std::exchange(resizingWindow_, true)) emit interactiveResizeChanged(true);
    if (sizePolicy_ == WindowSizePolicy::LastGeometry) {
        cancelVideoResize();
        ui_.playlist.clearVideoSizing();
    } else {
        setPolicy(WindowSizePolicy::LastGeometry, lastVideoScale_);
    }
}

bool WindowSizeController::eventFilter(QObject *object, QEvent *event)
{
    if (object == watchedWindow_) {
        switch (event->type()) {
        case QEvent::DevicePixelRatioChange: scheduleVideoResize(); break;
        case QEvent::WindowStateChange:
        case QEvent::WindowDeactivate:
        case QEvent::Hide:
            endMove();
            break;
        default: break;
        }
    }
    return QObject::eventFilter(object, event);
}

void WindowSizeController::setPolicy(WindowSizePolicy policy, double scale)
{
    if (sizePolicy_ == policy && lastVideoScale_ == scale) return;
    sizePolicy_ = policy;
    lastVideoScale_ = scale;
    if (policy == WindowSizePolicy::LastGeometry) {
        cancelVideoResize();
        ui_.playlist.clearVideoSizing();
    } else {
        scheduleVideoResize();
    }
    emit policyChanged();
}

void WindowSizeController::watchWindowScreen()
{
    auto *handle = ui_.window.windowHandle();
    if (!handle) return;
    if (watchedWindow_ != handle) {
        if (watchedWindow_) watchedWindow_->removeEventFilter(this);
        disconnect(screenChanged_);
        watchedWindow_ = handle;
        handle->installEventFilter(this);
        screenChanged_ = connect(handle, &QWindow::screenChanged, this, [this] {
            watchWindowScreen();
            scheduleVideoResize();
        });
    }
    if (sizingScreen_ != handle->screen()) {
        disconnect(workAreaChanged_);
        sizingScreen_ = handle->screen();
        if (sizingScreen_)
            workAreaChanged_ =
                connect(sizingScreen_, &QScreen::availableGeometryChanged, this, [this] { scheduleVideoResize(); });
    }
}

void WindowSizeController::scheduleVideoResize(std::optional<double> requestedScale)
{
    if (applyingVideoResize_ || videoSize_.isEmpty()) return;
    if (requestedScale) requestedVideoScale_ = requestedScale;
    if (!requestedVideoScale_ && sizePolicy_ == WindowSizePolicy::LastGeometry) return;
    if (movingWindow_ && !requestedVideoScale_) {
        videoResizeDeferred_ = true;
        return;
    }
    videoResizeTimer_.start(requestedVideoScale_ ? 0 : 40);
}

void WindowSizeController::cancelVideoResize()
{
    videoResizeTimer_.stop();
    requestedVideoScale_.reset();
    videoResizeDeferred_ = false;
}

void WindowSizeController::resizeForVideo()
{
    const auto requested = std::exchange(requestedVideoScale_, std::nullopt);
    if (videoSize_.isEmpty() || !ui_.window.isVisible() || (!requested && sizePolicy_ == WindowSizePolicy::LastGeometry))
        return;
    if (!requested && (movingWindow_ || ui_.window.isMinimized() || ui_.window.isFullScreen() || ui_.window.isMaximized())) {
        videoResizeDeferred_ = true;
        return;
    }
    videoResizeDeferred_ = false;
    QScopedValueRollback resizing(applyingVideoResize_, true);
    auto *targetScreen = ui_.window.screen();
    if (ui_.window.isFullScreen() || ui_.window.isMaximized() || ui_.window.isMinimized()) {
        ui_.window.showNormal();
        if (targetScreen && ui_.window.screen() != targetScreen)
            ui_.window.move(targetScreen->availableGeometry().center() - ui_.window.rect().center());
    }
    ui_.window.centralWidget()->layout()->activate();
    const auto area = ui_.window.screen()->availableGeometry();
    const double dpr = ui_.window.windowHandle()->devicePixelRatio();
    const double scale = requested.value_or(sizePolicy_ == WindowSizePolicy::FitWorkArea ? 0.0 : lastVideoScale_);
    const auto solved =
        solveVideoWindow(videoSize_, dpr, scale, area, ui_.window.frameGeometry(), ui_.window.windowHandle()->frameMargins(),
                         ui_.window.minimumSize(), ui_.topBar.height() + ui_.controls.height(), ui_.playlist.dockExtent(),
                         ui_.playlist.dockThreshold());
    ui_.playlist.beginVideoSizing(solved.docked);
    ui_.window.setGeometry(solved.client);
    ui_.window.centralWidget()->layout()->activate();
    ui_.playlist.endVideoSizing();
    const auto viewport = ui_.video.size();
    const double actual =
        dpr * qMin(double(viewport.width()) / videoSize_.width(), double(viewport.height()) / videoSize_.height());
    const bool limited = scale > 0 && std::abs(actual - scale) * qMax(videoSize_.width(), videoSize_.height()) > 2;
    if (limited) {
        ui_.surface.showOsd(
            "window-size",
            tr("Requested %1%, limited to %2% by the window or work area").arg(qRound(scale * 100)).arg(qRound(actual * 100)));
    } else if (requested) {
        ui_.surface.showOsd("window-size", scale == 0 ? tr("Window fitted to work area")
                                                      : tr("Window %1%").arg(qRound(scale * 100)));
    }
    if (requested) ui_.video.setFocus();
}
