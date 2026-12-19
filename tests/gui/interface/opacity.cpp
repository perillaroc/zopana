#include "app/uilanguage.h"
#include "sessionreport.h"
#include "capture/captureservice.h"
#include "ui/actions/playeractions.h"
#include "ui/mainwindow.h"
#include "ui/playlist/playlisthost.h"
#include "ui/theme.h"
#include "ui/window/videosurface.h"

#include <QAction>
#include <QApplication>
#include <QHelpEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QToolButton>
#include <QToolTip>
#include <QWheelEvent>
#include <windows.h>

namespace {
struct OpacityChecks {
    Report &r;
    MainWindow &window;
    Player &player;
    MainWindow::SessionUi ui = window.sessionUi();
    QWidget *top = window.findChild<QWidget *>("playerTopBar");
    QSlider *slider = window.findChild<QSlider *>("opacitySlider");
    QLabel *osd = ui.surface.findChild<QLabel *>("playerOsd");
    CaptureService *captures = window.findChild<CaptureService *>();

    void invoke(PlayerActions::Id id) { ui.actions.get(id)->trigger(); }

    bool matches(int percent) const
    {
        return qRound(window.windowOpacity() * 100) == percent && slider->value() == percent
            && window.opacity().percent == percent;
    }

    bool showsOpacity(int percent) const
    {
        return osd->isVisible() && osd->property("kind") == "opacity"
            && osd->text() == QStringLiteral("窗口不透明度 %1%").arg(percent);
    }

    void pointer()
    {
        r.require("opacity slider on the top bar", top && slider && osd && slider->parentWidget() == top
            && !slider->accessibleName().isEmpty() && matches(100));
        r.check("no opacity toggle button beside the slider", !top->findChild<QToolButton *>("opacityButton"));
        r.check("no permanent percentage beside the slider", !top->findChild<QLabel *>("opacityLabel"));
        invoke(PlayerActions::OpacityToggle);
        r.check("first toggle is available while idle", matches(70));
        // Leave the middle of the short track clear of the handle.
        slider->setValue(50);
        const auto right = QPoint(slider->width() - 1, slider->height() / 2);
        const auto center = QPoint(slider->width() / 2, slider->height() / 2);
        const auto requestTip = [&] {
            QHelpEvent help(QEvent::ToolTip, center, slider->mapToGlobal(center));
            QApplication::sendEvent(slider, &help);
        };
        requestTip();
        r.check("hover shows the current value before dragging", until([] {
            return QToolTip::isVisible() && QToolTip::text().contains("50%");
        }, 1000));
        QSignalSpy committed(&window, &MainWindow::opacityChanged);
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, center);
        r.check("absolute track click previews without committing", slider->isSliderDown()
            && qAbs(qRound(window.windowOpacity() * 100) - 65) <= 1 && committed.isEmpty() && window.opacity().percent == 50);
        r.check("press replaces the hover tip with a preview over the video", until([&] {
            return !QToolTip::isVisible() && showsOpacity(slider->sliderPosition());
        }, 750));
        requestTip();
        QTest::qWait(300);
        r.check("hover events during a drag cannot reopen the tooltip", !QToolTip::isVisible());
        QTest::mouseMove(slider, right);
        r.check("drag updates the on-screen percentage before release", showsOpacity(100) && !QToolTip::isVisible()
            && committed.isEmpty() && window.opacity().percent == 50);
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, right);
        r.check("only the release commits a drag to opaque", matches(100) && committed.size() == 1 && showsOpacity(100));
        invoke(PlayerActions::OpacityToggle);
        r.check("the drag did not replace the previous translucent value", matches(50));
        QTest::mouseClick(slider, Qt::LeftButton, Qt::NoModifier, center);
        QTest::mouseDClick(slider, Qt::LeftButton, Qt::NoModifier, center);
        r.check("double click restores opacity without maximizing or losing memory",
                matches(100) && showsOpacity(100) && window.opacity().lastTranslucent == 50 && !window.isFullScreen());
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, center);
        QEvent ungrab(QEvent::UngrabMouse);
        QApplication::sendEvent(slider, &ungrab);
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, center);
        r.check("lost capture cancels an unfinished preview", !slider->isSliderDown() && matches(100) && showsOpacity(100));

        const auto size = window.size();
        window.resize(208, 128);
        QTest::qWait(50);
        slider->setValue(61);
        QStyleOptionSlider track;
        track.initFrom(slider);
        track.orientation = Qt::Horizontal;
        track.minimum = slider->minimum();
        track.maximum = slider->maximum();
        track.sliderPosition = slider->value();
        const QRect thumb = slider->style()->subControlRect(QStyle::CC_Slider, &track, QStyle::SC_SliderHandle, slider);
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, thumb.center());
        const int textHeight = osd->heightForWidth(osd->width());
        const int singleLineHeight = osd->heightForWidth(2 * osd->width());
        r.check("the minimum window shows the value on one line above the controls", showsOpacity(61)
            && ui.video.geometry().contains(osd->geometry()) && textHeight == singleLineHeight
            && osd->height() >= osd->fontMetrics().height(),
            {{"videoHeight", ui.video.height()}, {"osdHeight", osd->height()},
             {"textHeight", textHeight}, {"singleLineHeight", singleLineHeight}});
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, thumb.center());
        r.check("pressing the narrow handle without moving preserves the exact percentage", matches(61));
        const QPoint leftEdge(1, slider->height() / 2);
        const QPoint rightEdge(slider->width() - 1, slider->height() / 2);
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, thumb.center());
        QTest::mouseMove(slider, leftEdge);
        r.check("the 30 DIP track previews minimum opacity", slider->width() == 30 && showsOpacity(30));
        QTest::mouseMove(slider, rightEdge);
        r.check("the 30 DIP track previews full opacity", showsOpacity(100));
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, rightEdge);
        r.check("the narrow track reaches full opacity", matches(100));
        QTest::mouseClick(slider, Qt::LeftButton, Qt::NoModifier, leftEdge);
        r.check("narrow track reaches 30 percent and shows its value on hover", matches(30) && slider->toolTip().contains("30%"));
        slider->setValue(100);
        window.resize(size);
        QTest::qWait(50);
    }

    void layout(const QString &fixtures)
    {
        const auto names = QDir(fixtures).entryList({"long-*.mkv"}, QDir::Files);
        r.require("long-title fixture found", !names.isEmpty());
        player.setMuted(true);
        player.openFile(QDir(fixtures).filePath(names.first()));
        r.require("video loaded", until([&] { return captures->canCaptureViewport() && player.seekable(); }));
        player.setPaused(true);
        invoke(PlayerActions::Rate150);
        ui.video.setZoomScale(2);
        r.require("paused with both detail labels", until([&] {
            return player.paused() && window.findChild<QLabel *>("zoomLabel")->isVisible()
                && window.findChild<QLabel *>("rateLabel")->isVisible();
        }));
        const auto original = window.geometry();
        auto *pin = top->findChild<QToolButton *>("alwaysOnTopButton");
        r.require("topmost button on the top bar", pin);
        for (int boundary : {208, 224, 240, 248, 255, 272, 300, 340, 376, 424, 468, 540, 552, 560, 640, 720, 1120}) {
            for (int delta : {-1, 0, 1}) {
                const int width = boundary + delta;
                if (width < window.minimumWidth()) continue;
                window.resize(width, width == 208 ? 128 : 260);
                QTest::qWait(25);
                bool fits = top->width() == width && top->height() == 38 && slider->isVisible() && pin->isVisible()
                    && slider->width() >= 30 && slider->width() <= 70 && ui.video.height() > 0;
                if (width >= 560) fits &= slider->width() == 70;
                QRegion occupied;
                for (auto *child : top->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) {
                    if (!child->isVisible() || child->size().isEmpty()) continue;
                    fits &= top->rect().contains(child->geometry()) && !occupied.intersects(child->geometry());
                    occupied += child->geometry();
                }
                r.check(QString("top bar fits at %1 DIP").arg(width), fits);
            }
        }
        window.setGeometry(original);
        auto *theme = window.findChild<Theme::Controller *>();
        const bool contrast = theme->highContrast();
        theme->apply(true);
        QTest::qWait(80);
        r.check("high contrast retains the opacity slider", slider->isVisible() && slider->isEnabled());
        theme->apply(contrast);
        QTest::qWait(120);
        const auto hwnd = reinterpret_cast<HWND>(window.winId());
        const auto hit = [&](QWidget *target) {
            const auto point = target->mapTo(&window, target->rect().center()) * r.dpr;
            POINT pos{point.x(), point.y()};
            ClientToScreen(hwnd, &pos);
            return SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(pos.x, pos.y));
        };
        r.check("track and pin receive clicks and caption and Snap are preserved", hit(slider) == HTCLIENT && hit(pin) == HTCLIENT
            && hit(window.findChild<QWidget *>("windowTitleLabel")) == HTCAPTION
            && hit(window.findChild<QWidget *>("windowMaximizeButton")) == HTMAXBUTTON);
    }

    void keysAndWheel()
    {
        const auto original = window.geometry();
        const auto center = slider->rect().center();
        const auto position = player.position();
        const auto volume = player.volumeTarget();
        const auto framing = ui.video.framing();
        slider->setFocus(Qt::TabFocusReason);
        QTest::keyClick(slider, Qt::Key_Left);
        r.check("left arrow changes opacity by one", matches(99) && showsOpacity(99));
        QTest::keyClick(slider, Qt::Key_Right);
        r.check("right arrow changes opacity by one", matches(100));
        const auto wheel = [&](int angle) {
            QWheelEvent event(center, slider->mapToGlobal(center), {}, {0, angle}, Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QApplication::sendEvent(slider, &event);
        };
        wheel(-60);
        wheel(-60);
        r.check("two partial wheel events make one five-point step", matches(95) && showsOpacity(95));
        wheel(120);
        wheel(120);
        r.check("wheel clamps at 100", matches(100));
        slider->setValue(30);
        wheel(-120);
        r.check("wheel clamps at 30", matches(30));
        ui.video.setFocus();
        const auto modifiers = Qt::ControlModifier | Qt::AltModifier;
        QTest::keyClick(&ui.video, Qt::Key_PageUp, modifiers);
        r.check("increase shortcut and OSD agree", matches(35) && showsOpacity(35));
        QTest::keyClick(&ui.video, Qt::Key_PageDown, modifiers);
        r.check("decrease shortcut", matches(30));
        QTest::keyClick(&ui.video, Qt::Key_0, modifiers);
        r.check("toggle shortcut and no playback side effects", matches(100) && window.geometry() == original
            && player.volumeTarget() == volume && player.position() == position && ui.video.framing() == framing);
    }

    void images()
    {
        const auto hwnd = reinterpret_cast<HWND>(window.winId());
        captures->setDirectory(r.output + "/captures");
        const auto capture = [&](bool source) {
            QSignalSpy saved(captures, &CaptureService::saved);
            if (source) captures->source();
            else captures->viewport();
            r.require("capture saved", until([&] { return !saved.isEmpty(); }));
            return QImage(saved.first().first().toString());
        };
        const auto source = capture(true);
        const auto viewport = capture(false);
        r.require("pin paused viewport", !source.isNull() && !viewport.isNull() && captures->pinReference());
        slider->setValue(60);
        BYTE alpha = 0;
        DWORD flags = 0;
        r.check("Windows applies constant alpha to the main window", GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags)
            && (flags & LWA_ALPHA) && qAbs(int(alpha) - 153) <= 1);
        r.check("source and viewport PNG pixels remain identical", capture(true) == source && capture(false) == viewport);
        captures->toggleReference();
        r.check("pinned frame pixels stay unchanged", captures->shownReference()
            && captures->viewportImage().convertToFormat(QImage::Format_RGB32) == viewport.convertToFormat(QImage::Format_RGB32));
        captures->clearReference();
    }

    void windows()
    {
        invoke(PlayerActions::ControlWindowToggle);
        auto *controls = window.findChild<QWidget *>("controlWindow");
        r.check("F7 window and menu stay opaque", controls->isVisible() && controls->windowOpacity() == 1.0
            && window.findChild<QMenu *>("playerMenu")->windowOpacity() == 1.0);
        invoke(PlayerActions::ControlWindowToggle);
        ui.host.setVisible(true);
        ui.host.setDetached(true);
        r.check("detached playlist stays opaque", ui.host.window()->windowOpacity() == 1.0 && matches(60));
        ui.host.setDetached(false);
        ui.host.setVisible(false);
        invoke(PlayerActions::AlwaysOnTop);
        r.check("topmost keeps opacity", matches(60));
        invoke(PlayerActions::AlwaysOnTop);
        window.raise();
        window.activateWindow();
        r.require("reactivated after tool windows", QTest::qWaitForWindowActive(&window));
        window.findChild<QToolButton *>("windowMaximizeButton")->click();
        r.require("maximized with slider", until([&] { return window.isFullScreen() && slider->isVisible() && matches(60); }));
        invoke(PlayerActions::Fullscreen);
        ui.surface.dismissOsd();
        const auto cursor = QCursor::pos();
        const auto restoreCursor = qScopeGuard([cursor] { QCursor::setPos(cursor); });
        QCursor::setPos(window.mapToGlobal(window.rect().center()));
        QTest::qWait(100);
        const QPoint edge(100, 1);
        QMouseEvent enter(QEvent::MouseMove, edge, ui.video.mapToGlobal(edge), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&ui.video, &enter);
        r.require("top edge reveals the fullscreen slider", until([&] { return slider->isVisible(); }));
        const auto start = slider->rect().center();
        const auto outside = start + QPoint(10, 110);
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, start);
        QMouseEvent drag(QEvent::MouseMove, outside, slider->mapToGlobal(outside), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(slider, &drag);
        QTest::qWait(3000);
        r.check("fullscreen drag keeps the top bar visible past timeout", slider->isVisible() && slider->isSliderDown()
            && slider->sliderPosition() != slider->value());
        r.check("fullscreen preview stays below the top bar throughout the drag", showsOpacity(slider->sliderPosition())
            && osd->mapTo(&window, QPoint()).y() >= top->height() && !QToolTip::isVisible());
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, outside);
        r.check("release lets the preview expire", showsOpacity(slider->value()) && until([&] { return !osd->isVisible(); }, 2500));
        r.check("release outside resumes hiding", until([&] { return !top->isVisible(); }));
        const int committedPercent = window.opacity().percent;
        invoke(PlayerActions::Fullscreen);
        window.findChild<QToolButton *>("windowMaximizeButton")->click();
        r.check("leaving fullscreen and maximized modes retains the final value",
                until([&] { return !window.isFullScreen() && slider->isVisible() && matches(committedPercent); }));
    }
};
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    if (app.arguments().size() != 3) return 2;
    Report report(app.arguments().at(2));
    Player player;
    if (!player.initialize()) return 2;
    MainWindow window(player);
    window.show();
    window.raise();
    window.activateWindow();
    report.dpr = window.devicePixelRatioF();
    try {
        report.require("active window", QTest::qWaitForWindowActive(&window));
        OpacityChecks checks{report, window, player};
        checks.pointer();
        checks.layout(app.arguments().at(1));
        checks.keysAndWheel();
        checks.images();
        checks.windows();
    } catch (const std::exception &error) {
        report.check("aborted", false, {{"reason", error.what()}});
    }
    player.shutdown();
    return report.save() ? 0 : 1;
}
