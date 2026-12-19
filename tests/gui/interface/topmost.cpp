#include "app/uilanguage.h"
#include "sessionreport.h"
#include "app/sessioncontroller.h"
#include "ui/actions/playeractions.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include "ui/window/topmostcontroller.h"
#include "ui/window/videosurface.h"

#include <QAction>
#include <QApplication>
#include <QLabel>
#include <QSignalSpy>
#include <QToolButton>
#include <windows.h>

namespace {
void exercise(Report &r, MainWindow &window, Player &player, const QString &fixtures)
{
    const auto ui = window.sessionUi();
    auto *top = window.findChild<QWidget *>("playerTopBar");
    auto *button = window.findChild<QToolButton *>("alwaysOnTopButton");
    auto *maximize = window.findChild<QToolButton *>("windowMaximizeButton");
    auto *osd = ui.surface.findChild<QLabel *>("playerOsd");
    auto *action = ui.actions.get(PlayerActions::AlwaysOnTop);
    auto *fullscreen = ui.actions.get(PlayerActions::Fullscreen);
    r.require("pin beside the window controls", top && button && maximize && osd && button->parentWidget() == top && button->isVisible());
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    const auto pinned = [&](bool expected) {
        return IsWindowVisible(hwnd) && button->isChecked() == expected
            && window.windowFlags().testFlag(Qt::WindowStaysOnTopHint) == expected
            && bool(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) == expected;
    };
    const auto click = [button] { QTest::mouseClick(button, Qt::LeftButton); };
    QList<QImage> icons;
    const auto verify = [&](TopmostMode mode, const QString &label, const QString &file) {
        const auto icon = button->icon().pixmap(button->iconSize()).toImage();
        const auto name = QStringLiteral("窗口置顶：") + label;
        r.check("distinct icon and label for " + file, !icon.isNull() && !icons.contains(icon)
            && ui.topmost.mode() == mode && button->accessibleName() == name && button->toolTip().startsWith(name)
            && action->isChecked() == (mode != TopmostMode::Off) && pinned(mode == TopmostMode::Always));
        icons.append(icon);
        top->grab().save(r.output + "/" + file + ".png");
    };
    verify(TopmostMode::Off, "关闭", "off");
    const auto tilted = Theme::icon("pin-tilted", window.palette()).pixmap(button->iconSize()).toImage();
    const auto clear = ui.actions.get(PlayerActions::ClearReferenceFrame)->icon().pixmap(button->iconSize()).toImage();
    r.check("off uses a tilted pin distinct from clear reference frame", icons.last() == tilted && tilted != clear);
    click();
    verify(TopmostMode::Always, "总在最前", "always");
    click();
    verify(TopmostMode::Playing, "播放总在最前", "playing");
    r.check("manual feedback names the mode", osd->isVisible() && osd->text() == button->accessibleName());
    QSignalSpy changes(&ui.topmost, &TopmostController::modeChanged);
    player.setMuted(true);
    player.openFile(QDir(fixtures).filePath("grid.mp4"));
    r.require("playing pins the window", until([&] {
        return player.state() == Player::State::Loaded && !player.paused() && pinned(true);
    }));
    player.setPaused(true);
    r.require("pause releases the window without changing mode", until([&] {
        return player.paused() && pinned(false) && action->isChecked() && button->icon().pixmap(button->iconSize()).toImage() == icons.last();
    }));
    QWidget other;
    other.resize(100, 60);
    other.show();
    other.raise();
    other.activateWindow();
    r.require("second window active", QTest::qWaitForWindowActive(&other));
    player.setPaused(false);
    r.check("resume pins without taking focus", until([&] { return !player.paused() && pinned(true); }) && other.isActiveWindow());
    player.stop();
    r.check("stop releases without taking focus", pinned(false) && other.isActiveWindow() && changes.isEmpty());
    other.close();
    window.activateWindow();
    r.require("player active again", QTest::qWaitForWindowActive(&window));
    player.openFile(QDir(fixtures).filePath("grid.mp4"));
    r.require("replay pins the window", until([&] { return player.canSeek() && pinned(true); }));
    player.seek(player.lastPosition() - .25);
    r.check("end of playback releases the window", until([&] {
        return player.state() == Player::State::Ended && pinned(false);
    }) && changes.isEmpty());
    click();
    verify(TopmostMode::Fullscreen, "全屏总在最前", "fullscreen");
    maximize->click();
    r.require("maximizing with controls leaves the window unpinned", window.isFullScreen() && pinned(false));
    fullscreen->trigger();
    r.require("immersive fullscreen pins in place", window.isFullScreen() && pinned(true));
    fullscreen->trigger();
    r.require("back to maximized releases in place", window.isFullScreen() && pinned(false));
    maximize->click();
    fullscreen->trigger();
    QTest::qWait(100);
    r.require("entering fullscreen from normal pins", window.isFullScreen() && pinned(true));
    fullscreen->trigger();
    QTest::qWait(100);
    r.require("leaving fullscreen releases", !window.isFullScreen() && pinned(false) && changes.size() == 1);
    click();
    r.check("cycle wraps to off", ui.topmost.mode() == TopmostMode::Off && pinned(false) && !action->isChecked());
    action->trigger();
    r.check("quick toggle enables always", ui.topmost.mode() == TopmostMode::Always && pinned(true));
    click();
    action->trigger();
    r.check("quick toggle cancels a conditional mode", ui.topmost.mode() == TopmostMode::Off && pinned(false));
    click();
    click();
    auto *theme = window.findChild<Theme::Controller *>();
    const auto key = button->icon().cacheKey();
    theme->apply(!theme->highContrast());
    r.check("theme changes refresh the selected icon", !button->icon().isNull() && button->icon().cacheKey() != key
        && ui.topmost.mode() == TopmostMode::Playing && pinned(false));
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    if (app.arguments().size() != 3) return 2;
    Report report(app.arguments().at(2));
    SettingsStore settings(report.output + "/config");
    HistoryStore history(report.output + "/data");
    Player player;
    if (!player.initialize()) return 2;
    MainWindow window(player);
    SessionController session(player, window, settings, history, settings.load(), UiLanguage::SimplifiedChinese);
    window.show();
    window.raise();
    window.activateWindow();
    report.dpr = window.devicePixelRatioF();
    try {
        report.require("active window", QTest::qWaitForWindowActive(&window));
        exercise(report, window, player, app.arguments().at(1));
        report.require("normal close", window.close());
        report.check("save the mode while inactive", settings.load().topmostMode == TopmostMode::Playing);
    } catch (const std::exception &error) {
        report.check("aborted", false, {{"reason", error.what()}});
    }
    player.shutdown();
    return report.save() ? 0 : 1;
}
