#include "app/uilanguage.h"
#include "ui/mainwindow.h"
#include "ui/actions/playeractions.h"
#include "ui/theme.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QShortcut>
#include <QSignalSpy>
#include <QSlider>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include <QDir>

#include <cmath>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <vector>

namespace {
// Form the protected member pointer in a derived class. The actual senders
// remain the same QActions used by the menus and every toolbar.
struct ActionProbe : QAction
{
    static int observers(const QAction &action)
    {
        const auto count = &ActionProbe::receivers;
        return (action.*count)(SIGNAL(changed()));
    }
};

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
    QString fixtures, output;
    Player::State state = Player::State::Idle;
    mpv_handle *observer = nullptr;
    QJsonArray checks, layouts;
    QJsonObject details;

    Suite(QString media, QString destination) : window(initialize()),
        fixtures(QDir::fromNativeSeparators(media)), output(QDir::fromNativeSeparators(destination))
    {
        QDir().mkpath(output);
        observer = mpv_create_client(player.handle(), "m1-test-observer");
        video = window.findChild<VideoWidget *>("videoWidget");
        QObject::connect(&player, &Player::mediaChanged, &window, [this](auto value, const QString &, const QString &) { state = value; });
        window.show(); window.raise(); window.activateWindow();
        require("renderer ready", until([this] { return video->rendererReady(); }));
        require("window active", QTest::qWaitForWindowActive(&window, 3000));
        details["devicePixelRatio"] = video->devicePixelRatioF();
        details["qt"] = qVersion();
        QJsonObject colors;
        for (auto [name, role] : {std::pair{"window", QPalette::Window}, {"surface", QPalette::Button},
                {"text", QPalette::WindowText}, {"secondary", QPalette::PlaceholderText},
                {"accent", QPalette::Highlight}, {"accentText", QPalette::HighlightedText}})
            colors[name] = window.palette().color(role).name();
        details["palette"] = colors;
    }

    Player &initialize() { if (!player.initialize()) throw std::runtime_error("Player initialization failed"); return player; }
    ~Suite() { player.shutdown(); if (observer) mpv_destroy(observer); }

    QAction *action(const QString &id) { return window.findChild<QAction *>(id); }
    template<class T> T *widget(const QString &name) { return window.findChild<T *>(name); }

    void check(QString name, bool passed, QJsonObject fields = {})
    {
        if (!passed) {
            const auto identity = [](const QWidget *w) {
                return w ? QString::fromLatin1(w->metaObject()->className()) + "/" + w->objectName() : QString();
            };
            fields["activeWindow"] = identity(QApplication::activeWindow());
            fields["focus"] = identity(QApplication::focusWidget());
            fields["popup"] = identity(QApplication::activePopupWidget());
            fields["modal"] = identity(QApplication::activeModalWidget());
        }
        fields["name"] = name; fields["passed"] = passed; checks.append(fields);
        std::printf("%s %s\n", passed ? "PASS" : "FAIL", name.toUtf8().constData()); std::fflush(stdout);
    }
    void require(QString name, bool passed) { check(name, passed); if (!passed) throw std::runtime_error(name.toStdString()); }

    void focusForKeys(QWidget *target)
    {
        window.raise();
        window.activateWindow();
        require("main window active for keyboard input", QTest::qWaitForWindowActive(&window));
        target->setFocus(Qt::TabFocusReason);
        require("keyboard focus on " + target->objectName(), until([&] { return target->hasFocus(); }));
    }

    double number(const char *name)
    {
        double result = -100;
        mpv_get_property(observer, name, MPV_FORMAT_DOUBLE, &result);
        return result;
    }
    bool paused() { int value = 0; mpv_get_property(observer, "pause", MPV_FORMAT_FLAG, &value); return value != 0; }
    bool command(const QStringList &arguments)
    {
        std::vector<QByteArray> storage;
        for (const auto &argument : arguments) storage.push_back(argument.toUtf8());
        std::vector<const char *> args;
        for (const auto &argument : storage) args.push_back(argument.constData());
        args.push_back(nullptr);
        return mpv_command(observer, args.data()) >= 0;
    }
    void screenshot(const QString &name) { require("screenshot " + name, window.grab().save(output + '/' + name + ".png")); }

    void openFixture(const QString &name, QToolButton *button = nullptr)
    {
        bool dialogSeen = false;
        QTimer choose;
        QObject::connect(&choose, &QTimer::timeout, &window, [&] {
            auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            if (!dialog || !dialog->isVisible()) return;
            choose.stop();
            dialogSeen = true;
            if (auto *edit = dialog->findChild<QLineEdit *>("fileNameEdit")) {
                edit->setText(fixtures + '/' + name);
                QTest::keyClick(edit, Qt::Key_Return);
            }
            if (dialog->isVisible()) dialog->reject();
        });
        choose.start(10);
        if (button) QTest::mouseClick(button, Qt::LeftButton);
        else { video->setFocus(); QTest::keyClick(video, Qt::Key_O, Qt::ControlModifier); }
        choose.stop();
        require(button ? "empty view opens a file" : "Ctrl+O keyboard file selection",
            until([&] { return dialogSeen && state == Player::State::Loaded; }, 15000));
        require("seek capability available", until([this] { return widget<QSlider>("seekSlider")->isEnabled(); }));
    }

    void checkVideoContextMenu()
    {
        require("video ready for the context menu", until([this] { return video->canCapture(); }));
        const bool general = QApplication::isEffectEnabled(Qt::UI_General);
        QApplication::setEffectEnabled(Qt::UI_General, true);
        const bool animated = QApplication::isEffectEnabled(Qt::UI_AnimateMenu);
        const bool faded = QApplication::isEffectEnabled(Qt::UI_FadeMenu);
        QApplication::setEffectEnabled(Qt::UI_FadeMenu, true);
        const auto restoreEffects = qScopeGuard([=] {
            QApplication::setEffectEnabled(Qt::UI_FadeMenu, faded);
            QApplication::setEffectEnabled(Qt::UI_AnimateMenu, animated);
            QApplication::setEffectEnabled(Qt::UI_General, general);
        });

        auto *menu = widget<QMenu>("playerMenu");
        auto *more = widget<QToolButton>("moreButton");
        require("the title button and video share the root menu", more->menu() == menu);
        const QPoint point = video->rect().center();
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, video->mapToGlobal(point));
        QElapsedTimer clock;
        clock.start();
        QApplication::sendEvent(video, &event);
        require("video context menu opens fully visible without fading", QApplication::activePopupWidget() == menu
            && menu->windowOpacity() == 1.0);
        std::printf("video context menu opened in %lld ms\n", clock.elapsed());
        check("opening the video context menu preserves Qt menu effects", QApplication::isEffectEnabled(Qt::UI_AnimateMenu)
            && QApplication::isEffectEnabled(Qt::UI_FadeMenu));

        const double position = player.position();
        QSignalSpy swaps(video, &QOpenGLWidget::frameSwapped);
        check("video keeps repainting and playing with the context menu open", until([&] {
            return swaps.count() >= 3 && player.position() > position + .1;
        }) && menu->isVisible() && !player.paused());
        auto *picture = widget<QMenu>("pictureMenu");
        menu->setActiveAction(picture->menuAction());
        QTest::keyClick(menu, Qt::Key_Right);
        require("Right opens the highlighted submenu", until([&] { return picture->isVisible(); }));
        QTest::keyClick(picture, Qt::Key_Escape);
        require("Escape backs out of just one menu level", !picture->isVisible() && menu->isVisible());
        QTest::keyClick(menu, Qt::Key_Left);
        require("Left closes the root menu and returns focus to the video", !menu->isVisible()
            && QTest::qWaitForWindowActive(&window) && video->hasFocus());

        bool anchored = false;
        more->setFocus();
        QTimer::singleShot(0, menu, [&] {
            anchored = menu->isVisible() && menu->geometry().top() == more->mapToGlobal(QPoint(0, more->height())).y();
            menu->grab().save(output + "/player-menu.png");
            QTest::keyClick(menu, Qt::Key_Escape);
        });
        more->showMenu();
        require("title button opens the root menu below it and regains focus", anchored && more->hasFocus());
        video->setFocus();
    }

    void layoutMatrix(const QString &stateName)
    {
        int previousVolumeWidth = 0;
        for (const auto size : {QSize(1120, 720), QSize(800, 500), QSize(640, 400)}) {
            window.resize(size); QTest::qWait(80);
            auto *bar = widget<QWidget>("controlBar");
            const QString tag = QString("%1-%2x%3").arg(stateName).arg(size.width()).arg(size.height());
            bool contained = true, disjoint = true, named = true, large = true;
            contained &= window.size() == size && bar->height() < 92;
            const auto buttons = bar->findChildren<QToolButton *>();
            QList<QRect> rectangles;
            for (auto *button : buttons) {
                if (!button->isVisibleTo(&window)) continue;
                const QRect rectangle(button->mapTo(bar, QPoint()), button->size());
                contained &= bar->rect().contains(rectangle);
                named &= !button->accessibleName().isEmpty() && !button->toolTip().isEmpty();
                large &= button->width() >= 32 && button->height() >= (button->objectName() == "volumeButton" ? 24 : 32);
                for (const auto &other : rectangles) disjoint &= !other.intersects(rectangle);
                rectangles.append(rectangle);
            }
            auto *seek = widget<QSlider>("seekSlider");
            contained &= bar->rect().contains(QRect(seek->mapTo(bar, QPoint()), seek->size()));
            int lastTimeX = widget<QToolButton>("openButton")->geometry().right();
            const int playbackY = widget<QToolButton>("playPauseButton")->geometry().center().y();
            for (auto *label : {widget<QLabel>("currentTimeLabel"), widget<QLabel>("durationTimeLabel")}) {
                contained &= label->isVisible() && bar->rect().contains(label->geometry())
                    && label->width() >= label->fontMetrics().horizontalAdvance(label->text())
                    && qAbs(label->geometry().center().y() - playbackY) <= 1
                    && label->geometry().left() > lastTimeX;
                lastTimeX = label->geometry().right();
            }
            check(tag + " layout fits", contained && disjoint, {{"barWidth", bar->width()}, {"buttonCount", rectangles.size()}});
            check(tag + " accessible controls", named && large);
            check(tag + " custom window bar", window.windowFlags().testFlag(Qt::FramelessWindowHint)
                && widget<QToolButton>("fullscreenButton")->parentWidget() == widget<QWidget>("playerTopBar"));
            auto *volume = widget<QSlider>("volumeSlider");
            check(tag + " adjustable volume beside the timeline", volume->isVisible() && bar->rect().contains(volume->geometry())
                && qAbs(volume->geometry().center().y() - seek->geometry().center().y()) <= 1
                && volume->geometry().left() > seek->geometry().right()
                && (!previousVolumeWidth || volume->width() < previousVolumeWidth));
            previousVolumeWidth = volume->width();
            int lastX = -1;
            bool ordered = true;
            for (auto name : {"playPauseButton", "stopButton", "backButton", "forwardButton", "openButton"}) {
                auto *control = widget<QWidget>(name);
                const int x = control->mapTo(bar, QPoint()).x();
                ordered &= control->isVisible() && lastX < x;
                lastX = x;
            }
            check(tag + " playback buttons stay in order", ordered);
            screenshot(tag);
            layouts.append(QJsonObject{{"state", stateName}, {"width", size.width()}, {"height", size.height()}, {"buttonsFit", contained && disjoint}});
        }
        window.resize(1120, 720); QTest::qWait(80);
    }

    void wheel(int steps)
    {
        const QPoint point = video->rect().center();
        QWheelEvent event(point, video->mapToGlobal(point), {}, {0, 120 * steps}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(video, &event); QTest::qWait(150);
    }

    void run()
    {
        const auto ids = {"file.open", "file.retry", "play.toggle", "view.reset", "window.fullscreen", "window.escape",
                          "view.mode.feature", "view.mode.standard", "app.quit", "window.about", "window.shortcuts"};
        bool unique = true, repeat = true;
        for (auto id : ids) {
            const auto matches = window.findChildren<QAction *>(id);
            unique &= matches.size() == 1;
            repeat &= matches.size() == 1 && !matches.front()->autoRepeat();
        }
        check("one stable action per command", unique && repeat);
        check("legacy QShortcuts removed", window.findChildren<QShortcut *>().isEmpty());
        check("button uses shared action", widget<QToolButton>("playPauseButton")->defaultAction() == action("play.toggle"));
        QJsonArray changed;
        QSet<QAction *> tested;
        for (auto *button : window.findChildren<QToolButton *>()) {
            auto *command = button->defaultAction();
            if (!command || !qobject_cast<PlayerActions *>(command->parent()) || tested.contains(command)) continue;
            tested.insert(command);
            const auto description = command->statusTip();
            const auto mode = button->popupMode();
            const int observers = ActionProbe::observers(*command);
            command->setStatusTip(description + " (refresh)");
            const bool updated = button->statusTip() == command->statusTip();
            command->setStatusTip(description);
            if (!updated || button->statusTip() != description || button->defaultAction() != command
                || button->popupMode() != mode || ActionProbe::observers(*command) != observers)
                changed.append(command->objectName());
        }
        check("refreshing shared actions keeps button connections stable",
              tested.contains(action("play.toggle")) && changed.isEmpty(),
              {{"actions", tested.size()}, {"changed", changed}});
        check("empty state disables media actions", !action("play.toggle")->isEnabled() && !action("view.reset")->isEnabled() && !widget<QSlider>("seekSlider")->isEnabled());
        auto *emptyOpen = widget<QToolButton>("emptyOpenButton");
        auto *mode = widget<QToolButton>("inputModeButton");
        auto *fitButton = widget<QToolButton>("resetViewButton");
        check("startup exposes Open and keeps the timeline visible", emptyOpen && emptyOpen->isVisible()
            && emptyOpen->defaultAction() == action("file.open") && !widget<QLabel>("playerOsd")->isVisible()
            && widget<QLabel>("currentTimeLabel")->text() == "00:00:00" && !fitButton->isVisible());
        layoutMatrix("idle");
        check("the mode button displays the current mode", mode->text() == action("view.mode.feature")->text());
        QTest::mouseClick(mode, Qt::LeftButton);
        check("the mode button switches to standard playback", action("view.mode.standard")->isChecked()
            && mode->text() == action("view.mode.standard")->text());
        video->setFocus();
        QTest::keyClick(video, Qt::Key_V);
        check("the video shortcut updates the visible mode", action("view.mode.feature")->isChecked()
            && mode->text() == action("view.mode.feature")->text());
        openFixture("grid.mp4", emptyOpen);
        check("opening media dismisses the empty view", !emptyOpen->isVisible());
        checkVideoContextMenu();
        bool opened = false, sought = false;
        for (;;) {
            const auto event = mpv_wait_event(observer, 0)->event_id;
            if (event == MPV_EVENT_NONE) break;
            if (event == MPV_EVENT_FILE_LOADED) opened = true;
            if (event == MPV_EVENT_SEEK) sought = true;
        }
        check("first open starts playing without a synthetic seek to zero", opened && !sought);
        QTest::keyClick(video, Qt::Key_Space);
        require("Space pauses", until([this] { return paused(); }));
        layoutMatrix("paused");
        check("video reset capability enabled", action("view.reset")->isEnabled());
        auto *seek = widget<QSlider>("seekSlider");
        focusForKeys(seek); const double before = number("time-pos");
        QTest::keyClick(seek, Qt::Key_Right);
        check("focused seek slider uses the five-second default", until([&] { return std::abs(number("time-pos") - before - 5) < .1; }));
        check("keyboard navigation marks slider focus", seek->property("keyboardFocus").toBool());
        screenshot("keyboard-focus");
        QTest::mousePress(seek, Qt::LeftButton);
        check("mouse operation clears keyboard-only focus styling", !seek->property("keyboardFocus").toBool());
        QTest::keyClick(seek, Qt::Key_Escape);
        QTest::mouseRelease(seek, Qt::LeftButton);

        QSignalSpy triggered(action("play.toggle"), &QAction::triggered);
        auto *play = widget<QToolButton>("playPauseButton"); focusForKeys(play);
        QTest::keyClick(play, Qt::Key_Space);
        check("focused button Space triggers exactly once", triggered.count() == 1);
        require("button resumes", until([this] { return !player.paused() && !paused(); }));
        focusForKeys(video);
        QTest::keyClick(video, Qt::Key_Space);
        require("playback pauses before checking auto-repeat", until([this] { return player.paused() && paused(); }));
        triggered.clear();
        QKeyEvent repeated(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, " ", true, 1);
        QApplication::sendEvent(video, &repeated); QTest::qWait(40);
        check("play toggle ignores auto-repeat", triggered.isEmpty() && paused());

        auto *edit = new QLineEdit(&window); edit->setGeometry(30, 60, 260, 32); edit->show(); edit->raise(); edit->setFocus();
        QTest::keyClicks(edit, "r R "); QTest::keyClick(edit, Qt::Key_Return);
        QInputMethodEvent preedit(QString::fromUtf8("中"), {}); QApplication::sendEvent(edit, &preedit);
        QTest::keyClick(edit, Qt::Key_Space);
        check("editor and IME preserve native input", triggered.isEmpty() && !window.isFullScreen() && edit->text().startsWith("r R "));
        QInputMethodEvent commit; QApplication::sendEvent(edit, &commit); delete edit;
        // A focused standard list must keep its own Enter and Space handling.
        auto *queue = new QListWidget(&window); queue->addItem("M1 input fixture");
        queue->setGeometry(30, 60, 260, 100); queue->show(); queue->raise(); queue->setCurrentRow(0); queue->setFocus();
        QSignalSpy activated(queue, &QListWidget::itemActivated);
        QTest::keyClick(queue, Qt::Key_Return); QTest::keyClick(queue, Qt::Key_Space);
        check("queue context retains native Enter and Space", activated.count() == 1 && triggered.isEmpty() && !window.isFullScreen() && paused());
        delete queue;
        focusForKeys(video);
        QSet<QString> visited;
        const auto widgetCount = window.findChildren<QWidget *>().size();
        for (qsizetype i = 0; i <= widgetCount; ++i) {
            if (i && QApplication::focusWidget() == video) break;
            auto *focus = QApplication::focusWidget(); if (focus) visited.insert(focus->objectName());
            QTest::keyClick(focus ? focus : video, Qt::Key_Tab);
        }
        bool reachable = true;
        for (auto name : {"videoWidget", "seekSlider", "openButton", "playPauseButton", "inputModeButton", "volumeButton", "fullscreenButton", "moreButton"})
            if (widget<QWidget>(name)->isEnabled()) reachable &= visited.contains(name);
        check("Tab reaches existing playback controls", reachable, {{"visited", QJsonArray::fromStringList(visited.values())}});
        video->setFocus(); const auto fit = video->grabFramebuffer(); wheel(5);
        check("feature zoom shows Restore Fit", video->grabFramebuffer() != fit && fitButton->isVisible());
        QTest::keyClick(video, Qt::Key_R); QTest::qWait(150);
        check("R restores fit view and hides its button", video->grabFramebuffer() == fit && !fitButton->isVisible());
        player.setVolume(50); until([this] { return std::abs(number("volume") - 50) < .1; });
        action("view.mode.standard")->trigger(); wheel(1);
        check("standard wheel on silent video leaves volume and view unchanged", std::abs(number("volume") - 50) < .1 && video->grabFramebuffer() == fit);
        action("view.mode.feature")->trigger(); wheel(1);
        check("feature wheel preserves volume", std::abs(number("volume") - 50) < .1 && video->grabFramebuffer() != fit);
        QTest::mouseClick(fitButton, Qt::LeftButton);
        check("the title button restores fit", video->zoomScale() == 1 && !fitButton->isVisible());

        auto *context = video->context();
        const QRect normalGeometry = window.geometry();
        focusForKeys(video); QTest::keyClick(video, Qt::Key_F11); QTest::qWait(100);
        check("F11 enters fullscreen", window.isFullScreen()); screenshot("fullscreen");
        QMenu menu(&window); menu.addAction(action("play.toggle")); menu.popup(video->mapToGlobal(QPoint(50, 50))); QTest::qWait(30);
        QTest::keyClick(&menu, Qt::Key_Escape); QTest::qWait(30);
        check("menu Escape does not leave fullscreen", !menu.isVisible() && window.isFullScreen());
        QTest::keyClick(video, Qt::Key_Escape); QTest::qWait(100);
        check("Escape exits fullscreen without context rebuild", !window.isFullScreen() && video->context() == context && paused());
        check("fullscreen exit restores normal geometry", !window.isMaximized() && window.geometry() == normalGeometry);
        video->setFocus(); QTest::keyClick(video, Qt::Key_Return); QTest::qWait(60);
        check("watching Enter enters fullscreen", window.isFullScreen()); QTest::keyClick(video, Qt::Key_Escape);

        auto *maximize = widget<QToolButton>("windowMaximizeButton");
        auto *fullscreen = widget<QToolButton>("fullscreenButton");
        auto *top = widget<QWidget>("playerTopBar");
        auto *bar = widget<QWidget>("controlBar");
        QTest::mouseClick(maximize, Qt::LeftButton);
        require("maximize fills the entire screen with both bars visible", until([&] {
            return window.isFullScreen() && window.geometry() == window.screen()->geometry()
                && top->isVisible() && bar->isVisible() && fullscreen->isVisible();
        }));
        QTest::qWait(2700);
        check("maximized bars remain visible after inactivity", top->isVisible() && bar->isVisible());
        const auto maximizedViewport = video->geometry();
        screenshot("maximized");
        QTest::mouseClick(fullscreen, Qt::LeftButton);
        require("fullscreen button hides both bars without resizing the maximized video",
                window.isFullScreen() && !top->isVisible() && !bar->isVisible() && video->geometry() == maximizedViewport);
        QTest::keyClick(video, Qt::Key_Escape);
        check("fullscreen exit restores maximized bars", window.isFullScreen() && top->isVisible() && bar->isVisible());
        QTest::keyClick(video, Qt::Key_Enter, Qt::KeypadModifier);
        require("keypad Enter hides maximized bars", window.isFullScreen() && !top->isVisible() && !bar->isVisible());
        QTest::keyClick(video, Qt::Key_Enter, Qt::KeypadModifier);
        check("second keypad Enter restores maximized bars", window.isFullScreen() && top->isVisible() && bar->isVisible());
        QTest::mouseClick(maximize, Qt::LeftButton);
        check("maximize button restores previous normal geometry", until([&] {
            return !window.isFullScreen() && !window.isMaximized() && window.geometry() == normalGeometry;
        }));

        bool licenseSeen = false, modalSafe = false;
        QTimer::singleShot(100, &window, [&] {
            auto *dialog = QApplication::activeModalWidget();
            if (!dialog) return;
            auto *tabs = dialog->findChild<QTabWidget *>("aboutTabs");
            auto *documents = dialog->findChild<QComboBox *>("thirdPartyDocuments");
            auto *text = dialog->findChild<QPlainTextEdit *>("thirdPartyLicenseText");
            if (tabs && documents && text) {
                tabs->setCurrentIndex(2);
                documents->setCurrentIndex(documents->findData(QStringLiteral(":/licenses/lucide.txt")));
                licenseSeen = text->isVisible() && text->isReadOnly() && text->toPlainText().contains("ISC License")
                    && text->toPlainText().contains("The MIT License");
                text->setFocus();
                QTest::keyClick(text, Qt::Key_Space);
                QTest::keyClick(text, Qt::Key_Return);
                QTest::keyClick(text, Qt::Key_F11);
                modalSafe = !window.isFullScreen() && paused();
            }
            QTest::keyClick(dialog, Qt::Key_Escape);
        });
        action("window.about")->trigger();
        check("complete ISC and MIT available in application", licenseSeen && modalSafe);

        auto *theme = window.findChild<Theme::Controller *>(); theme->apply(true);
        QTest::qWait(40);
        check("high contrast removes custom stylesheet", qApp->styleSheet().isEmpty()); screenshot("system-palette");
        const auto menuBackground = window.grab().toImage().pixelColor(2, 2);
        bool nativeBackground = false;
        for (auto role : {QPalette::Window, QPalette::Button, QPalette::Base}) nativeBackground |= menuBackground == qApp->palette().color(role);
        check("high contrast paints system menu background", nativeBackground, {{"rendered", menuBackground.name()}});
        check("high contrast icons available", !action("play.toggle")->icon().isNull());
        const auto icon = play->icon().pixmap({20, 20}).toImage();
        bool nativeInk = false;
        for (int y = 0; y < icon.height(); ++y) for (int x = 0; x < icon.width(); ++x)
            nativeInk |= icon.pixelColor(x, y).alpha() > 200 && icon.pixelColor(x, y).rgb() == play->palette().color(QPalette::ButtonText).rgb();
        check("high contrast primary icon uses native text color", nativeInk);
        theme->apply(false); QTest::qWait(40);
        check("dark theme restored", !qApp->styleSheet().isEmpty() && window.grab().toImage().pixelColor(2, 2) == QColor(Theme::Surface));

        player.openFile(fixtures + "/audio.m4a");
        require("audio loaded", until([this] { return state == Player::State::Loaded; })); QTest::qWait(100);
        check("audio disables video reset", !action("view.reset")->isEnabled()); screenshot("audio");
        player.openFile(fixtures + "/broken.mkv");
        auto *osd = widget<QLabel>("playerOsd");
        check("loading state shown synchronously", osd->isVisible() && osd->text().contains(QStringLiteral("正在打开")));
        screenshot("loading");
        require("corrupt file errors", until([this] { return state == Player::State::Error; }));
        const auto point = osd->mapTo(&window, QPoint(10, 10));
        const auto errorFrame = window.grab();
        const QPoint physical(qRound(point.x() * errorFrame.devicePixelRatio()), qRound(point.y() * errorFrame.devicePixelRatio()));
        check("error is shown in the upper-left OSD after theme restore", osd->isVisible()
            && osd->text().contains(QStringLiteral("无法打开文件")) && osd->x() == 24 && osd->y() == 24
            && errorFrame.toImage().pixelColor(physical) == QColor(Theme::Surface));
        check("file menu offers retry after an error", widget<QMenu>("fileMenu")->actions().contains(action("file.retry"))
            && action("file.retry")->isVisible());
        check("error clears old capabilities", !action("play.toggle")->isEnabled() && !action("view.reset")->isEnabled() && !seek->isEnabled() && action("file.retry")->isEnabled());
        layoutMatrix("error");
        openFixture("grid.mp4");
        command({"stop", "keep-playlist"}); require("external stop reaches idle", until([this] { return state == Player::State::Idle; }));
        check("stopped state is replayable", osd->isVisible() && osd->text() == QStringLiteral("已停止")
            && action("play.toggle")->isEnabled() && widget<QLabel>("currentTimeLabel")->text() == "00:00:00"); screenshot("stopped");
        action("play.toggle")->trigger(); require("replay from stopped", until([this] { return state == Player::State::Loaded; }));
        command({"set", "speed", "8"}); command({"seek", "15.7", "absolute+exact"}); command({"set", "pause", "no"});
        require("natural EOF reached", until([this] { return state == Player::State::Ended; }));
        check("EOF state is replayable", action("play.toggle")->isEnabled() && osd->isVisible()
            && (osd->text() == QStringLiteral("播放完毕") || osd->text() == QStringLiteral("播放列表已结束"))
            && widget<QLabel>("currentTimeLabel")->isVisible()); screenshot("ended");
    }

    bool save()
    {
        bool passed = true; for (const auto &check : checks) passed &= check.toObject()["passed"].toBool();
        QFile file(output + "/results.json"); if (!file.open(QIODevice::WriteOnly)) return false;
        file.write(QJsonDocument(QJsonObject{{"passed", passed}, {"details", details}, {"checks", checks}, {"layouts", layouts}}).toJson());
        return passed;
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
