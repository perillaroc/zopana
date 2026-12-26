#include "app/uilanguage.h"
#include "ui/mainwindow.h"
#include "ui/actions/playeractions.h"
#include "ui/dialogs/playbackdialogs.h"
#include "video/videowidget.h"
#include "playlist/playlistcontroller.h"

#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QSlider>
#include <QTableWidget>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QWheelEvent>
#include <qt_windows.h>
#include <cmath>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <vector>

namespace {
bool until(const std::function<bool()> &condition, int timeout = 6000)
{
    QElapsedTimer timer; timer.start();
    while (!condition() && timer.elapsed() < timeout) QTest::qWait(10);
    return condition();
}

class Suite
{
public:
    Player player;
    MainWindow window;
    VideoWidget *video;
    QString fixtures, output, path;
    Player::State state = Player::State::Idle;
    mpv_handle *observer = nullptr;
    QJsonArray checks;
    int loads = 0;
    Suite(QString media, QString destination) : window(initialize()), fixtures(QDir::fromNativeSeparators(media)), output(destination)
    {
        QDir().mkpath(output);
        observer = mpv_create_client(player.handle(), "m2-test-observer");
        video = widget<VideoWidget>("videoWidget");
        QObject::connect(&player, &Player::mediaChanged, &window, [this](auto value, const QString &file, const QString &) {
            state = value; path = file; if (value == Player::State::Loaded) ++loads;
        });
        window.show(); window.raise(); window.activateWindow();
        require("renderer ready", until([this] { return video->rendererReady(); }));
        require("window active", QTest::qWaitForWindowActive(&window)); video->setFocus();
    }
    Player &initialize() { if (!player.initialize()) throw std::runtime_error("initialization failed"); return player; }
    ~Suite() { player.shutdown(); if (observer) mpv_destroy(observer); }
    template<class T> T *widget(const QString &name) { return window.findChild<T *>(name); }
    QAction *action(const char *name) { return widget<QAction>(name); }
    void check(const QString &name, bool passed, QJsonObject fields = {})
    {
        fields["name"] = name; fields["passed"] = passed; checks.append(fields);
        std::printf("%s %s\n", passed ? "PASS" : "FAIL", name.toUtf8().constData()); std::fflush(stdout);
    }
    void require(const QString &name, bool passed) { check(name, passed); if (!passed) throw std::runtime_error(name.toStdString()); }
    double number(const char *name)
    {
        double value = -100; mpv_get_property(observer, name, MPV_FORMAT_DOUBLE, &value); return value;
    }
    bool flag(const char *name) { int value = 0; mpv_get_property(observer, name, MPV_FORMAT_FLAG, &value); return value; }
    void command(const QStringList &arguments)
    {
        std::vector<QByteArray> bytes; for (const auto &argument : arguments) bytes.push_back(argument.toUtf8());
        std::vector<const char *> args; for (const auto &argument : bytes) args.push_back(argument.constData()); args.push_back(nullptr);
        if (mpv_command(observer, args.data()) < 0) throw std::runtime_error("test command failed");
    }
    int seekEvents()
    {
        int count = 0;
        for (;;) { auto *event = mpv_wait_event(observer, 0); if (event->event_id == MPV_EVENT_NONE) return count; if (event->event_id == MPV_EVENT_SEEK) ++count; }
    }
    void open(const QString &name = QString::fromUtf8("网格 multi.mkv"))
    {
        const int before = loads; player.openFile(fixtures + '/' + name);
        require("load " + name, until([&] { return loads > before && state == Player::State::Loaded; }));
        require("seek ready", until([this] { return action("seek.goto")->isEnabled() && player.lastPosition() > 0; }));
        player.setPaused(true); require("pause confirmed", until([this] { return flag("pause"); }));
        QTest::qWait(80); video->setFocus();
    }
    bool atPosition(double target)
    {
        return !player.seekInProgress() && std::abs(player.position() - target) < .08
            && std::abs(number("time-pos") - target) < .08;
    }
    void seek(double target)
    {
        player.seek(target);
        require(QString("seek %1").arg(target), until([&] { return atPosition(target); }));
    }
    void key(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) { QTest::keyClick(video, key, modifiers); }
    void wheel(double steps, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        const auto point = video->rect().center();
        QWheelEvent event(point, video->mapToGlobal(point), {}, QPoint(0, qRound(120 * steps)), Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
        QApplication::sendEvent(video, &event);
    }
    void screenshot(const QString &name) { check("screenshot " + name, window.grab().save(output + '/' + name + ".png")); }
    void drop(const QStringList &files, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QMimeData mime; QList<QUrl> urls;
        for (const auto &file : files) urls.append(file.contains("://") ? QUrl(file) : QUrl::fromLocalFile(file));
        mime.setUrls(urls);
        const auto position = video->mapTo(&window, video->rect().center());
        QDragEnterEvent enter(position, Qt::CopyAction, &mime, Qt::LeftButton, modifiers); QApplication::sendEvent(&window, &enter);
        QDropEvent event(position, Qt::CopyAction, &mime, Qt::LeftButton, modifiers); QApplication::sendEvent(&window, &event);
    }
    void playback()
    {
        check("stop and seek require media", !action("play.stop")->isEnabled() && !action("seek.goto")->isEnabled());
        auto *volume = widget<QSlider>("volumeSlider");
        auto *mute = widget<QToolButton>("volumeButton");
        require("empty player offers volume and mute", volume->isEnabled() && mute->isEnabled()
            && action("audio.volumeUp")->isEnabled() && action("audio.volumeDown")->isEnabled());
        volume->setValue(40);
        QTest::mouseClick(mute, Qt::LeftButton);
        require("volume slider and mute work before opening a file", until([&] { return number("volume") == 40 && flag("mute") && mute->isChecked(); }));
        video->setFocus();
        key(Qt::Key_Up);
        require("idle volume shortcut unmutes and raises volume", until([&] { return volume->value() == 45 && !flag("mute"); }));
        action("view.mode.standard")->trigger();
        wheel(-.5);
        require("regular-mode wheel adjusts idle volume", until([&] { return std::abs(number("volume") - 42.5) < .01; }));
        action("view.mode.feature")->trigger();
        open();
        check("first file uses the preset volume", mute->isEnabled() && std::abs(number("volume") - 42.5) < .01);
        key(Qt::Key_S); require("S stops", until([this] { return state == Player::State::Idle && flag("idle-active"); }));
        check("volume remains adjustable after stopping", volume->isEnabled() && mute->isEnabled());
        const int before = loads; QTest::qWait(300);
        check("stop retains path without automatic replay", path.endsWith(QString::fromUtf8("网格 multi.mkv")) && loads == before && action("play.toggle")->isEnabled());
        key(Qt::Key_Space); require("Space replays stopped file", until([&] { return loads > before && !flag("pause"); }));
        check("replay starts at beginning", number("time-pos") < 1);
        player.openFile(fixtures + "/motion-4k.mp4"); player.stop();
        require("stop while loading drains and stays stopped", until([this] { return state == Player::State::Idle && flag("idle-active"); }));
        open(); seek(1); seekEvents();
        QSignalSpy targets(&player, &Player::seekRequested);
        for (int i = 0; i < 100; ++i) player.seekRelative(.05);
        check("relative input accumulates before engine updates", std::abs(player.positionTarget() - 6) < .08 && targets.count() == 100);
        require("coalesced seek reaches accumulated target", until([this] { return std::abs(number("time-pos") - 6) < .08; })); QTest::qWait(120);
        const int submitted = seekEvents(); check("100 inputs submit bounded seeks", submitted <= 2 && submitted >= 1, {{"engineSeeks", submitted}});
        check("seek preserves paused state", flag("pause"));
        seek(0); key(Qt::Key_Right); require("Right seeks five seconds", until([this] { return atPosition(5); }));
        key(Qt::Key_Left); require("Left returns to start", until([this] { return atPosition(0); }));
        for (auto modifiers : {Qt::ShiftModifier, Qt::ControlModifier}) {
            video->setFocus(Qt::TabFocusReason);
            require("video owns focus for the seek shortcut", until([this] { return video->hasFocus() && window.isActiveWindow(); }));
            targets.clear();
            key(Qt::Key_Right, modifiers);
            require("large seek shortcut requests the last frame", targets.size() == 1
                    && std::abs(targets.front().front().toDouble() - player.lastPosition()) < .08);
            require("large seek clamps to final frame", until([this] { return atPosition(player.lastPosition()); }));
            key(Qt::Key_Left, modifiers); require("large backward seek clamps at zero", until([this] { return atPosition(0); }));
        }
        key(Qt::Key_End); require("End reaches final video frame", until([this] { return std::abs(number("time-pos") - 15.96) < .08; }));
        check("End does not emit EOF while paused", state == Player::State::Loaded && flag("pause"));
        screenshot("last-frame"); QTest::qWait(70); key(Qt::Key_Home); require("Home reaches start", until([this] { return number("time-pos") < .08; }));
        seek(4); player.seekRelative(8); player.openFile(fixtures + "/grid.mp4"); player.openFile(fixtures + QString::fromUtf8("/换片 C.mkv"));
        require("rapid replacement selects newest file", until([this] { return state == Player::State::Loaded && path.endsWith(QString::fromUtf8("换片 C.mkv")); }));
        QTest::qWait(250); check("previous pending seek never applies to next file", number("time-pos") < 1);
        player.setPaused(true); until([this] { return flag("pause"); });
        open("../zopana-ui-m2-v1/long-grid.mp4");
        for (auto [modifiers, step] : {std::pair{Qt::NoModifier, 5}, {Qt::ShiftModifier, 30}, {Qt::ControlModifier, 60}}) {
            seek(70); key(Qt::Key_Right, modifiers);
            require(QString("forward shortcut moves %1 seconds").arg(step), until([&] { return std::abs(number("time-pos") - 70 - step) < .08; })); QTest::qWait(70);
            key(Qt::Key_Left, modifiers);
            require(QString("back shortcut moves %1 seconds").arg(step), until([&] { return std::abs(number("time-pos") - 70) < .08; })); QTest::qWait(70);
        }
        seek(70); seekEvents();
        key(Qt::Key_Right); QTest::qWait(40);
        for (int i = 0; i < 30; ++i) player.seekRelative(.1);
        require("new targets coalesce while prior seek is running", until([this] { return std::abs(number("time-pos") - 78) < .1; }));
        QTest::qWait(150); check("in-flight seek queue stays bounded", seekEvents() <= 3 && flag("pause"));
        open("audio.m4a"); key(Qt::Key_End); QTest::qWait(200);
        check("audio End remains loaded and paused", state == Player::State::Loaded && flag("pause") && number("time-pos") > 15.5,
            {{"position", number("time-pos")}, {"endTarget", player.lastPosition()}});
        open(); command({"set", "speed", "8"}); command({"seek", "15.7", "absolute+exact"}); player.setPaused(false);
        require("EOF distinct from user stop", until([this] { return state == Player::State::Ended; }));
        check("volume remains adjustable after EOF", volume->isEnabled() && mute->isEnabled());
        const auto completion = widget<QLabel>("playerOsd")->text();
        check("EOF reports completion and allows replay", action("play.toggle")->isEnabled()
            && (completion == QStringLiteral("播放完毕") || completion == QStringLiteral("播放列表已结束")));
        command({"set", "speed", "1"}); action("play.toggle")->trigger(); require("replay after EOF", until([this] { return state == Player::State::Loaded; }));
        player.setPaused(true); until([this] { return flag("pause"); });
    }
    void audioAndView()
    {
        player.setVolume(50); until([this] { return std::abs(number("volume") - 50) < .01; });
        key(Qt::Key_M); require("M mutes with engine feedback", until([this] { return flag("mute"); }));
        auto *mute = widget<QToolButton>("volumeButton");
        check("mute button reflects engine state and has no popup", until([&] { return action("audio.mute")->isChecked()
            && mute->isChecked() && !mute->menu() && mute->toolTip().contains(QStringLiteral("取消静音")); }));
        QTest::mouseClick(mute, Qt::LeftButton);
        require("left click unmutes without opening a menu", until([&] { return !flag("mute") && !QApplication::activePopupWidget(); }));
        video->setFocus(); key(Qt::Key_M);
        require("restore muted state before changing volume", until([this] { return flag("mute"); }));
        key(Qt::Key_Up); require("volume key unmutes from saved volume", until([this] { return !flag("mute") && std::abs(number("volume") - 55) < .01; }));
        key(Qt::Key_Down); require("Down lowers five points", until([this] { return std::abs(number("volume") - 50) < .01; }));
        key(Qt::Key_M); until([this] { return flag("mute"); });
        widget<QSlider>("volumeSlider")->setValue(48); require("volume slider unmutes", until([this] { return !flag("mute") && std::abs(number("volume") - 48) < .01; }));
        video->setFocus(); key(Qt::Key_V);
        check("V switches to regular mode", action("view.mode.standard")->isChecked());
        for (int i = 0; i < 12; ++i) wheel(.1);
        require("fractional wheel volume accumulates", until([this] { return std::abs(number("volume") - 54) < .01; }));
        wheel(100); require("volume upper bound", until([this] { return std::abs(number("volume") - 100) < .01; }));
        wheel(-100); require("volume lower bound", until([this] { return std::abs(number("volume")) < .01; }));
        const auto fit = video->grabFramebuffer();
        wheel(2, Qt::ControlModifier); QTest::qWait(140);
        check("Ctrl wheel zooms without changing mode or volume", video->zoomScale() > 1.3 && action("view.mode.standard")->isChecked() && number("volume") == 0);
        key(Qt::Key_R); QTest::qWait(80); check("R restores original paused frame", video->grabFramebuffer() == fit && video->zoomScale() == 1);
        for (auto [keyValue, modifiers] : {std::pair{Qt::Key_Equal, Qt::NoModifier}, {Qt::Key_Plus, Qt::ShiftModifier}, {Qt::Key_Plus, Qt::KeypadModifier}}) {
            key(keyValue, modifiers); QTest::qWait(110);
            check("zoom keyboard alias increases scale", video->zoomScale() > 1.1); key(Qt::Key_R); QTest::qWait(30);
        }
        key(Qt::Key_Equal, Qt::ControlModifier); QTest::qWait(80); check("Ctrl equals does not trigger plain zoom", video->zoomScale() == 1);
        key(Qt::Key_Equal); QTest::qWait(100); key(Qt::Key_Minus, Qt::KeypadModifier); QTest::qWait(100);
        check("keypad minus zooms out", video->zoomScale() == 1);
        for (int i = 0; i < 40; ++i) key(Qt::Key_Equal);
        auto *zoom = widget<QLabel>("zoomLabel");
        QTest::qWait(150); check("zoom clamps at eight", video->zoomScale() == 8 && zoom->isVisible() && zoom->text() == QStringLiteral("缩放 8.00×"));
        key(Qt::Key_R); QTest::qWait(80); key(Qt::Key_V); check("V returns to zoom mode", action("view.mode.feature")->isChecked());
        check("fit zoom stays hidden", zoom->isHidden());
        key(Qt::Key_V); QTest::qWait(80);
    }
    void cancelSelection()
    {
        auto *select = action("view.zoomToSelection");
        auto *outline = widget<QWidget>("viewOutline");
        const bool fullscreen = window.isFullScreen();
        video->setFocus();
        require("selection ready", until([&] { return video->hasFocus() && select->isEnabled(); }));
        video->setZoomScale(.5);
        const auto center = video->rect().center();
        const auto end = center + QPoint(50, 40);
        const auto before = video->framing();
        QSignalSpy toggles(video, &VideoWidget::playbackToggleRequested);
        QSignalSpy moves(video, &VideoWidget::windowMoveRequested);
        const auto begin = [&] {
            select->trigger();
            QTest::mousePress(video, Qt::LeftButton, Qt::ControlModifier, center);
            QMouseEvent move(QEvent::MouseMove, end, video->mapToGlobal(end), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(video, &move);
            require("the one-shot drag takes precedence over Ctrl and the current mouse mode",
                    video->gestureActive() && outline->isVisible() && moves.isEmpty());
        };
        const auto canceled = [&] {
            return !select->isChecked() && !video->selectingZoom() && !video->gestureActive() && !outline->isVisible()
                && video->framing() == before && !window.isMinimized() && window.isFullScreen() == fullscreen;
        };
        for (const auto *mode : {"view.mode.feature", "view.mode.standard"}) {
            action(mode)->trigger();
            select->trigger();
            key(Qt::Key_Escape);
            check("Esc disarms before a drag without changing window state", canceled());
            select->trigger();
            QTest::mouseClick(video, Qt::LeftButton, Qt::NoModifier, center);
            QTest::mouseDClick(video, Qt::LeftButton, Qt::NoModifier, center);
            QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, center);
            check("an accidental double click does not play or zoom", canceled() && toggles.isEmpty());
            select->trigger();
            QTest::mousePress(video, Qt::LeftButton, Qt::NoModifier, QPoint(15, 15));
            QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, QPoint(65, 50));
            check("a selection wholly in the black margin is discarded", canceled());
            begin();
            wheel(3, Qt::ControlModifier);
            key(Qt::Key_Escape);
            QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, end);
            check("first Esc cancels the drag and ignores a late release", canceled() && action(mode)->isChecked());
            begin();
            QFocusEvent lost(QEvent::FocusOut);
            QApplication::sendEvent(video, &lost);
            QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, end);
            check("focus loss discards the pending selection", canceled());
        }
        begin();
        QEvent ungrab(QEvent::UngrabMouse);
        QApplication::sendEvent(video, &ungrab);
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, end);
        check("losing the mouse grab removes the outline", canceled());
        if (!fullscreen) {
            const auto size = window.size();
            begin();
            window.resize(size + QSize(30, 20));
            require("resizing cancels before release", until([&] { return !video->selectingZoom(); }));
            QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, end);
            window.resize(size);
            check("restoring the window size reveals the unchanged framing", until(canceled));
        }
        key(Qt::Key_R);
    }
    void panAndZoomOut()
    {
        const auto fit = video->grabFramebuffer();
        const auto drag = [&](QPoint start, Qt::KeyboardModifiers modifiers) {
            const auto before = video->framing().picture;
            const QPoint delta(48, 32);
            const auto end = start + delta;
            QTest::mousePress(video, Qt::LeftButton, modifiers, start);
            // Keep the target chosen on press even when Ctrl is released first.
            QMouseEvent move(QEvent::MouseMove, end, video->mapToGlobal(end), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(video, &move);
            QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, end);
            const auto after = video->framing().picture;
            const auto moved = after.topLeft() - before.topLeft();
            return (moved - delta * video->devicePixelRatioF()).manhattanLength() <= 2;
        };
        QSignalSpy windowMoves(video, &VideoWidget::windowMoveRequested);
        const auto center = video->rect().center();
        require("plain drag requests a window move after selection is canceled",
                !drag(center, Qt::NoModifier) && windowMoves.size() == 1 && video->framing().scale == 1);
        windowMoves.clear();
        require("Ctrl drag pans at fit without leaving regular mode", drag(center, Qt::ControlModifier)
            && action("view.mode.standard")->isChecked() && windowMoves.isEmpty() && video->zoomScale() == 1);
        key(Qt::Key_R);
        key(Qt::Key_Minus);
        require("minus shrinks below fit", until([&] { return std::abs(video->zoomScale() - 1 / 1.15) < .00001; }));
        wheel(-40, Qt::ControlModifier);
        require("Ctrl wheel stops at 0.1x and preserves volume", until([&] { return video->zoomScale() == .1; })
            && widget<QLabel>("zoomLabel")->text() == QStringLiteral("缩放 0.10×") && number("volume") == 0);
        key(Qt::Key_R);
        action("view.mode.feature")->trigger();
        require("plain drag at 1x moves the picture and offers Restore Fit", drag(center, Qt::NoModifier)
            && widget<QToolButton>("resetViewButton")->isVisible() && video->grabFramebuffer() != fit);
        key(Qt::Key_R);
        wheel(-5);
        require("wheel shrinks the picture in zoom mode", until([&] {
            return std::abs(video->zoomScale() - std::pow(1.15, -5)) < .00001;
        }));
        require("drag from the black margin pans the reduced picture", drag({24, 24}, Qt::NoModifier));
        const auto picture = video->framing().picture;
        const auto image = video->grabFramebuffer();
        check("the rendered picture has black margins at the new position",
            image.rect().contains(picture) && picture.left() > 0 && picture.top() > 0
            && image.pixelColor(picture.left() - 1, picture.center().y()) == Qt::black
            && image.pixelColor(picture.center().x(), picture.top() - 1) == Qt::black
            && image.pixelColor(picture.topLeft() + QPoint(3, 3)) != Qt::black);
        screenshot("zoom-out-pan");
        key(Qt::Key_R);
        check("R recenters the original paused frame after zooming out and dragging",
              video->grabFramebuffer() == fit && !widget<QToolButton>("resetViewButton")->isVisible() && flag("pause"));
    }
    void mouse()
    {
        QSignalSpy toggles(action("play.toggle"), &QAction::triggered);
        const auto point = video->rect().center();
        for (const auto *mode : {"view.mode.standard", "view.mode.feature"}) {
            action(mode)->trigger();
            for (const bool paused : {true, false}) {
                toggles.clear();
                QTest::mouseClick(video, Qt::LeftButton, Qt::NoModifier, point);
                QTest::qWait(QApplication::doubleClickInterval() + 80);
                check(QString("single click keeps playback state (%1, paused=%2)").arg(mode).arg(paused),
                      toggles.isEmpty() && flag("pause") == paused && !window.isFullScreen());

                QTest::mouseClick(video, Qt::LeftButton, Qt::NoModifier, point);
                QTest::mouseDClick(video, Qt::LeftButton, Qt::NoModifier, point);
                QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, point);
                require(QString("double click %1 (%2)").arg(paused ? "resumes" : "pauses").arg(mode),
                        until([&] { return flag("pause") != paused; }));
                QTest::qWait(QApplication::doubleClickInterval() + 80);
                check(QString("double click toggles playback once and keeps windowed mode (%1)").arg(mode),
                      toggles.count() == 1 && flag("pause") != paused && !window.isFullScreen());
            }
        }
        toggles.clear();
        action("view.mode.standard")->trigger();
        QTest::mousePress(video, Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseMove(video, point + QPoint(QApplication::startDragDistance() + 20, 0)); QTest::mouseMove(video, point);
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, point); QTest::qWait(QApplication::doubleClickInterval() + 50);
        check("drag crossing threshold and returning keeps playback paused", toggles.isEmpty() && flag("pause"));
        QTest::mousePress(video, Qt::LeftButton, Qt::NoModifier, point);
        action("view.mode.feature")->trigger();
        check("mode change cancels active video gesture", !video->gestureActive());
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, point);
        action("view.mode.standard")->trigger();
        QTest::mousePress(video, Qt::LeftButton, Qt::NoModifier, point);
        QFocusEvent lost(QEvent::FocusOut); QApplication::sendEvent(video, &lost);
        check("focus loss cancels active video gesture", !video->gestureActive());
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, point);
        QTest::mousePress(video, Qt::LeftButton, Qt::NoModifier, point); const auto scale = video->zoomScale(), volume = number("volume");
        wheel(2); wheel(2, Qt::ControlModifier); QTest::mouseMove(video, point + QPoint(50, 0)); QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, point + QPoint(50, 0));
        QTest::qWait(150); check("wheel is consumed during drag in regular mode", video->zoomScale() == scale && number("volume") == volume);
        action("view.mode.feature")->trigger();
    }
    void timelineAndDialogs()
    {
        auto *slider = widget<QSlider>("seekSlider"); seek(2);
        QSignalSpy requests(&player, &Player::seekRequested);
        const auto hover = slider->rect().center();
        QCursor::setPos(slider->mapToGlobal(hover)); QTest::qWait(30);
        QMouseEvent hoverEvent(QEvent::MouseMove, hover, slider->mapToGlobal(hover), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(slider, &hoverEvent); QTest::qWait(50);
        auto *hoverTime = widget<QLabel>("seekHoverTime");
        check("hover displays time without seeking", requests.isEmpty() && hoverTime->isVisible() && hoverTime->text().contains(':'),
            {{"seekRequests", requests.count()}, {"previewVisible", hoverTime->isVisible()}, {"previewText", hoverTime->text()}});
        const auto point = QPoint(slider->width() * 3 / 4, slider->height() / 2);
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, point); QTest::mouseMove(slider, point - QPoint(20, 0));
        check("drag only previews", slider->isSliderDown() && requests.isEmpty() && number("time-pos") < 2.1);
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, point);
        check("release commits one seek", requests.count() == 1); QTest::qWait(200);
        seek(2); requests.clear();
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, point); QTest::keyClick(slider, Qt::Key_Escape);
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, point); QTest::qWait(100);
        check("Escape cancels drag without seek", !slider->isSliderDown() && requests.isEmpty() && std::abs(number("time-pos") - 2) < .08);
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, point); QEvent ungrab(QEvent::UngrabMouse); QApplication::sendEvent(slider, &ungrab);
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, point); check("grab loss cancels drag", !slider->isSliderDown() && requests.isEmpty());
        slider->setFocus(); const auto before = number("time-pos"); QTest::keyClick(slider, Qt::Key_Right);
        require("focused slider uses the five-second default", until([&] { return std::abs(number("time-pos") - before - 5) < .08; }));
        bool invalidShown = false, safe = false;
        QTimer::singleShot(80, &window, [&] {
            auto *dialog = QApplication::activeModalWidget(); if (!dialog) return;
            auto *edit = dialog->findChild<QLineEdit *>("gotoTimeEdit"); if (!edit) return;
            edit->setText("99:99"); QTest::keyClick(edit, Qt::Key_Return);
            invalidShown = dialog->isVisible() && !dialog->findChild<QLabel *>("gotoTimeError")->text().isEmpty();
            QTest::keyClick(edit, Qt::Key_F11); safe = !window.isFullScreen() && flag("pause");
            edit->setText("00:04.125"); QTest::keyClick(edit, Qt::Key_Return);
        });
        video->setFocus(); key(Qt::Key_G, Qt::ControlModifier);
        check("Ctrl G validates in place and protects modal input", invalidShown && safe);
        require("millisecond time dialog commits exact target", until([this] { return std::abs(number("time-pos") - 4.125) < .08; }));
        bool help = false;
        QTimer::singleShot(80, &window, [&] {
            auto *dialog = QApplication::activeModalWidget(); if (!dialog) return;
            auto *table = dialog->findChild<QTableWidget *>("shortcutsTable");
            help = table && table->rowCount() == PlayerActions::Count;
            auto *actions = window.findChild<PlayerActions *>();
            for (int row = 0; help && row < PlayerActions::Count; ++row) {
                auto *a = actions->get(PlayerActions::Id(row)); QStringList keys;
                for (const auto &key : a->shortcuts()) keys.append(key.toString(QKeySequence::NativeText));
                help &= table->item(row, 0)->text() == a->text() && (keys.isEmpty() || table->item(row, 1)->text() == keys.join(" / "));
            }
            screenshot("shortcuts"); QTest::keyClick(dialog, Qt::Key_Escape);
        });
        key(Qt::Key_F1); check("F1 help matches live action table", help);
        auto *edit = new QLineEdit(&window); edit->setGeometry(20, 70, 220, 32); edit->show(); edit->raise(); edit->setFocus();
        QSignalSpy play(action("play.toggle"), &QAction::triggered); requests.clear();
        QTest::keyClicks(edit, "svmr +=- "); QTest::keyClick(edit, Qt::Key_Right); QTest::keyClick(edit, Qt::Key_Up);
        check("editing protects all watching commands", state == Player::State::Loaded && flag("pause") && play.isEmpty() && requests.isEmpty() && !window.isFullScreen());
        delete edit; video->setFocus();
    }
    void fullscreen()
    {
        auto *top = widget<QWidget>("playerTopBar"); auto *bar = widget<QWidget>("controlBar");
        auto *context = video->context(); const int before = loads;
        window.raise(); window.activateWindow(); video->setFocus();
        require("fullscreen test window active", QTest::qWaitForWindowActive(&window));
        video->setFocus(); key(Qt::Key_Return);
        require("Enter starts fullscreen with both bars hidden", window.isFullScreen() && !top->isVisible() && !bar->isVisible());
        const auto originalCursor = QCursor::pos();
        const auto restoreCursor = qScopeGuard([=] { QCursor::setPos(originalCursor); });
        QCursor::setPos(video->mapToGlobal(video->rect().center())); QTest::qWait(100);
        const auto geometry = video->geometry(); const auto frame = video->grabFramebuffer();
        const auto moveOverVideo = [this](QPoint point, Qt::MouseButtons buttons = Qt::NoButton) {
            QMouseEvent move(QEvent::MouseMove, point, video->mapToGlobal(point), Qt::NoButton, buttons, Qt::NoModifier);
            QApplication::sendEvent(video, &move);
        };
        const auto center = video->rect().center();
        const auto bottom = QPoint(center.x(), video->rect().bottom());
        moveOverVideo(center);
        check("fullscreen center motion keeps both bars hidden", !top->isVisible() && !bar->isVisible());
        moveOverVideo(QPoint(center.x(), video->rect().top()));
        check("fullscreen top edge reveals the top bar only", top->isVisible() && !bar->isVisible());
        moveOverVideo(bottom);
        require("leaving the top edge hides its bar while revealing the playback bar", !top->isVisible() && bar->isVisible());
        const auto barImage = bar->grab().toImage();
        check("fullscreen bar has an opaque palette background", barImage.pixelColor(2, 2) == bar->palette().color(QPalette::Button));
        auto *play = widget<QToolButton>("playPauseButton");
        play->setFocus(Qt::MouseFocusReason);
        moveOverVideo(center);
        require("moving back to the video immediately hides the mouse-focused playback bar",
                !top->isVisible() && !bar->isVisible() && video->hasFocus());

        const auto hwnd = reinterpret_cast<HWND>(window.winId());
        MONITORINFO monitor{sizeof(MONITORINFO)};
        require("fullscreen monitor pixel coordinates available",
                GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor));
        const auto screenRect = monitor.rcMonitor;
        const int screenCenterX = screenRect.left + (screenRect.right - screenRect.left) / 2;
        const auto moveToScreenRow = [&](int row) {
            POINT cursor{};
            const bool positioned = SetCursorPos(screenCenterX, row) && GetCursorPos(&cursor) && cursor.y == row;
            const auto point = video->mapFromGlobal(QCursor::pos());
            // Deliver the real pointer coordinate even if another desktop window receives the native mouse move.
            if (positioned) moveOverVideo(point);
            if (!positioned || !bar->isVisible()) {
                std::fprintf(stderr, "Fullscreen hover: requested row=%d, native cursor=%ld,%ld, video point=%d,%d, video=%dx%d, DPR=%.2f\n",
                    row, cursor.x, cursor.y, point.x(), point.y(), video->width(), video->height(), window.devicePixelRatioF());
            }
            return positioned;
        };
        const int hoverRow = screenRect.bottom - qRound(bar->height() * window.devicePixelRatioF() * .75);
        require("moving near the bottom reveals the playback bar", moveToScreenRow(hoverRow) && bar->isVisible());
        require("moving to the last physical pixel row keeps the playback bar visible",
                moveToScreenRow(screenRect.bottom - 1) && bar->isVisible());
        if (video->mapFromGlobal(QCursor::pos()).y() == video->height()) {
            const auto atEdge = [&] { return video->mapFromGlobal(QCursor::pos()).y() == video->height(); };
            const auto waitAtEdge = [&] {
                QElapsedTimer idle;
                idle.start();
                while (atEdge() && idle.elapsed() < 2800) QTest::qWait(25);
                return atEdge() && idle.elapsed() >= 2800;
            };
            // Only restart the idle interval if the actual desktop pointer moved.
            bool stationary = waitAtEdge();
            if (!stationary && moveToScreenRow(screenRect.bottom - 1)) stationary = waitAtEdge();
            check("pointer stays at the rounded screen edge for a full idle interval", stationary,
                  {{"localCursorY", video->mapFromGlobal(QCursor::pos()).y()}, {"videoHeight", video->height()}});
            check("playback bar survives the idle timer at the rounded screen edge", stationary && bar->isVisible());
        }
        QCursor::setPos(video->mapToGlobal(center));
        moveOverVideo(center);
        require("returning from the last screen row to the video hides the playback bar", !bar->isVisible());

        check("hiding preserves viewport and paused frame", geometry == video->geometry() && frame == video->grabFramebuffer());
        window.raise(); window.activateWindow();
        require("player is active after the native edge check", QTest::qWaitForWindowActive(&window));
        video->setFocus();
        QTest::qWait(100);
        screenshot("fullscreen-hidden"); key(Qt::Key_M); QTest::qWait(80);
        check("keyboard action reveals controls and cursor", top->isVisible() && bar->isVisible() && window.cursor().shape() != Qt::BlankCursor);
        const bool hidden = until([&] { return !top->isVisible() && !bar->isVisible() && window.cursor().shape() == Qt::BlankCursor; }, 6000);
        check("keyboard-revealed controls still hide after inactivity", hidden,
              {{"active", window.isActiveWindow()}, {"videoFocused", video->hasFocus()},
               {"pointerY", video->mapFromGlobal(QCursor::pos()).y()}, {"videoHeight", video->height()}});
        cancelSelection();
        moveOverVideo(bottom);
        auto *slider = widget<QSlider>("seekSlider");
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, slider->rect().center());
        moveOverVideo(center, Qt::LeftButton);
        check("leaving the playback bar during a seek keeps it visible", bar->isVisible() && slider->isSliderDown());
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, slider->mapFromGlobal(video->mapToGlobal(center)));
        require("releasing a seek over the video hides the playback bar",
                until([&] { return !bar->isVisible() && !slider->isSliderDown(); }, 500));
        QTest::mousePress(video, Qt::LeftButton, Qt::NoModifier, QPoint(100, 100)); key(Qt::Key_Escape);
        check("first Escape cancels video gesture only", window.isFullScreen() && !video->gestureActive());
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, QPoint(100, 100));
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, slider->rect().center()); QTest::keyClick(slider, Qt::Key_Escape);
        check("first Escape cancels timeline without leaving fullscreen", !slider->isSliderDown() && window.isFullScreen());
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, slider->rect().center());
        play->setFocus(); QTest::qWait(2700);
        check("focused controls prevent auto hide", bar->isVisible()); video->setFocus();
        QMenu menu(&window); menu.addAction(action("play.toggle")); menu.popup(video->mapToGlobal(QPoint(100, 100))); QTest::qWait(2700);
        check("open menu prevents auto hide", bar->isVisible()); QTest::keyClick(&menu, Qt::Key_Escape); QTest::qWait(50);
        check("menu Escape closes one layer", !menu.isVisible() && window.isFullScreen()); screenshot("fullscreen-visible");
        key(Qt::Key_Escape); QTest::qWait(100);
        for (int i = 0; i < 20; ++i) { action("window.fullscreen")->trigger(); QTest::qWait(15); action("window.fullscreen")->trigger(); QTest::qWait(15); }
        check("20 fullscreen cycles preserve context media pause and cursor", video->context() == context && loads == before && flag("pause") && !window.isFullScreen() && window.cursor().shape() != Qt::BlankCursor && bar->isVisible());
        const auto beforeOsd = video->grabFramebuffer(); action("view.mode.standard")->trigger();
        auto *osd = widget<QLabel>("playerOsd");
        check("OSD is a mouse-transparent sibling outside video FBO", osd->parentWidget() == video->parentWidget() && osd->testAttribute(Qt::WA_TransparentForMouseEvents));
        check("production OSD stays outside framebuffer and passes pointer to video", osd->isVisible() && video->grabFramebuffer() == beforeOsd && video->parentWidget()->childAt(osd->geometry().center()) == video);
    }
    void windowDragRegions()
    {
        auto *bar = widget<QWidget>("controlBar");
        auto *duration = widget<QLabel>("durationTimeLabel");
        auto *rate = widget<QToolButton>("playbackRateButton");
        const auto handle = reinterpret_cast<HWND>(window.winId());
        const auto hitTest = [&](QWidget *target, QPoint point) {
            const auto local = target->mapTo(&window, point) * window.devicePixelRatioF();
            POINT screen{local.x(), local.y()};
            ClientToScreen(handle, &screen);
            return SendMessageW(handle, WM_NCHITTEST, 0, MAKELPARAM(screen.x, screen.y));
        };
        const auto blank = [&] {
            return QPoint((duration->geometry().right() + rate->geometry().left()) / 2, rate->geometry().center().y());
        };
        require("playback bar has a gap beside the time label", bar->isVisible() && bar->rect().contains(blank()) && !bar->childAt(blank()));
        check("blank playback bar is a native window drag region", hitTest(bar, blank()) == HTCAPTION);
        for (auto *name : {"seekSlider", "volumeSlider", "playPauseButton", "playbackRateButton", "playlistButton"}) {
            auto *target = widget<QWidget>(name);
            check(QStringLiteral("playback control stays clickable: %1").arg(QLatin1String(name)),
                target->isVisible() && hitTest(target, target->rect().center()) == HTCLIENT);
        }
        check("bottom edge still resizes the window", hitTest(bar, {blank().x(), bar->rect().bottom()}) == HTBOTTOM);
        action("window.fullscreen")->trigger();
        require("fullscreen opens for drag region check", window.isFullScreen());
        const QPoint bottom(video->rect().center().x(), video->rect().bottom());
        QMouseEvent hover(QEvent::MouseMove, bottom, video->mapToGlobal(bottom), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(video, &hover);
        check("fullscreen playback bar stays in the client area", bar->isVisible() && hitTest(bar, blank()) == HTCLIENT);
        action("window.fullscreen")->trigger();
    }
    void escapeMinimizes()
    {
        open("grid.mp4");
        const auto handle = reinterpret_cast<HWND>(window.winId());
        player.setPaused(false);
        require("playing before fullscreen Escape", until([&] { return !flag("pause"); }));
        key(Qt::Key_F11);
        require("entered fullscreen before Escape", window.isFullScreen());
        key(Qt::Key_Escape);
        check("fullscreen Escape exits without pausing or minimizing", !window.isFullScreen() && !IsIconic(handle) && !flag("pause"));
        for (const auto maximized : {false, true}) {
            if (maximized) widget<QToolButton>("windowMaximizeButton")->click();
            video->setFocus();
            const auto mode = maximized ? QStringLiteral("maximized playback") : QStringLiteral("windowed playback");
            require("playing before Escape in " + mode, until([&] { return !flag("pause"); }));
            key(Qt::Key_Escape);
            require("Escape pauses and minimizes " + mode, until([&] { return IsIconic(handle) && flag("pause"); }));
            ShowWindow(handle, SW_RESTORE);
            window.activateWindow();
            require("restored window active", QTest::qWaitForWindowActive(&window));
            check("restoring keeps playback paused in " + mode, flag("pause") && window.isFullScreen() == maximized);
            player.setPaused(false);
        }
        widget<QToolButton>("windowMaximizeButton")->click();
    }
    void dropping()
    {
        video->setFocus();
        action("view.zoomToSelection")->trigger();
        QTest::mousePress(video, Qt::LeftButton);
        require("selection active before switching files", video->selectingZoom() && video->gestureActive());
        drop({fixtures + "/grid.mp4", fixtures + "/audio.m4a"});
        require("multiple media drop opens first queued item", until([this] { return state == Player::State::Loaded && path.endsWith("grid.mp4"); }));
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, QPoint(60, 50));
        check("a late selection release cannot change the next file", !video->selectingZoom()
            && !video->gestureActive() && !widget<QWidget>("viewOutline")->isVisible() && video->zoomScale() == 1);
        player.setPaused(true); require("dropped item pauses", until([this] { return flag("pause"); }));
        const auto current = path;
        auto *queue = window.findChild<PlaylistController *>();
        check("multiple media drop retains every item", queue->model().rowCount() == 2);
        drop({"https://example.invalid/file.mp4"}); check("remote URL drop rejected", path == current && widget<QLabel>("playerOsd")->text().contains(QStringLiteral("本地")));
        const auto currentId = queue->model().currentId();
        QTemporaryDir folder;
        require("prepare empty folder drop", folder.isValid());
        drop({folder.path()});
        auto *osd = widget<QLabel>("playerOsd");
        require("empty folder drop gives feedback", until([&] { return osd->text().contains(QStringLiteral("没有可导入的视频")); }));
        check("empty folder drop preserves the playlist and paused video",
              osd->isVisible()
              && queue->model().rowCount() == 2 && queue->model().currentId() == currentId
              && path == current && flag("pause"), {{"notice", osd->text()}});
        drop({fixtures + "/grid.mp4"}, Qt::ControlModifier); check("Ctrl append deduplicates without replacing current", path == current && queue->model().rowCount() == 2);
        for (auto extension : {"srt", "ass", "vtt"}) {
            QSignalSpy loaded(&player, &Player::subtitleLoaded); drop({fixtures + "/external." + extension});
            require(QString("single %1 subtitle drop confirmed").arg(extension), until([&] { return loaded.count() == 1; }));
            check("subtitle drop preserves media and pause", path == current && flag("pause"));
        }
        require("prepare Ctrl folder drop", QFile::copy(fixtures + "/portrait.mp4", folder.filePath("extra.MP4")));
        drop({folder.path()}, Qt::ControlModifier);
        require("Ctrl folder drop appends the video", until([&] { return queue->model().rowCount() == 3; }));
        check("Ctrl folder drop preserves paused playback", queue->model().currentId() == currentId && path == current && flag("pause"));
        drop({fixtures + "/portrait.mp4"}); require("single media drop opens file", until([this] { return state == Player::State::Loaded && path.endsWith("portrait.mp4"); }));
        auto *slider = widget<QSlider>("seekSlider"); QTest::qWait(100); QSignalSpy requests(&player, &Player::seekRequested);
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, slider->rect().center()); player.openFile(fixtures + "/broken.mkv");
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, slider->rect().center());
        require("broken media gives persistent error", until([this] { return state == Player::State::Error; }));
        check("volume is available after a failed load", widget<QSlider>("volumeSlider")->isEnabled() && action("audio.mute")->isEnabled());
        check("replacement cancels timeline preview", !slider->isSliderDown() && requests.isEmpty());
        key(Qt::Key_F11); QTest::qWait(2700); check("error state keeps fullscreen controls visible", widget<QWidget>("controlBar")->isVisible()); key(Qt::Key_Escape);
        drop({fixtures + "/external.srt"}); check("subtitle without loaded media gives useful feedback", widget<QLabel>("playerOsd")->text().contains(QStringLiteral("请先")));
        open();
        for (const auto size : {QSize(1120, 720), QSize(800, 500), QSize(640, 400)}) { window.resize(size); QTest::qWait(60); screenshot(QString("m2-%1x%2").arg(size.width()).arg(size.height())); }
    }
    void run() { playback(); audioAndView(); cancelSelection(); panAndZoomOut(); mouse(); timelineAndDialogs(); windowDragRegions(); fullscreen(); escapeMinimizes(); dropping(); }
    bool save()
    {
        bool passed = true; for (const auto &value : checks) passed &= value.toObject()["passed"].toBool();
        QFile file(output + "/results.json"); if (!file.open(QIODevice::WriteOnly)) return false;
        file.write(QJsonDocument(QJsonObject{{"passed", passed}, {"devicePixelRatio", video->devicePixelRatioF()}, {"checks", checks}}).toJson()); return passed;
    }
};
}

int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    app.setApplicationName("zopana"); app.setQuitOnLastWindowClosed(false);
    if (app.arguments().size() != 3) return 2;
    try {
        Suite suite(app.arguments()[1], app.arguments()[2]);
        try { suite.run(); } catch (const std::exception &error) { suite.check("aborted", false, {{"reason", error.what()}}); }
        return suite.save() ? 0 : 1;
    } catch (const std::exception &error) { std::fprintf(stderr, "%s\n", error.what()); return 2; }
}
