#include "topmostcontroller.h"
#include "fullscreencontroller.h"
#include "videosurface.h"
#include "playback/player.h"
#include "ui/actions/playeractions.h"
#include "ui/theme.h"

#include <QCoreApplication>
#include <QAction>
#include <QMainWindow>
#include <QToolButton>
#include <windows.h>

namespace {
struct ModeInfo {
    QString label;
    QString icon;
    TopmostMode next;
};

ModeInfo info(TopmostMode mode)
{
    switch (mode) {
    case TopmostMode::Off: return {QCoreApplication::translate("TopmostController", "Off"), "pin-tilted", TopmostMode::Always};
    case TopmostMode::Always: return {QCoreApplication::translate("TopmostController", "Always"), "pin", TopmostMode::Playing};
    case TopmostMode::Playing: return {QCoreApplication::translate("TopmostController", "While playing"), "pin-play", TopmostMode::Fullscreen};
    case TopmostMode::Fullscreen: return {QCoreApplication::translate("TopmostController", "In full screen"), "pin-fullscreen", TopmostMode::Off};
    }
    Q_UNREACHABLE();
}
}

TopmostController::TopmostController(WindowWidgets widgets, QToolButton &button, const Player &player,
                                     const FullscreenController &fullscreen)
    : QObject(&widgets.window), ui_(widgets), button_(button), player_(player), fullscreen_(fullscreen)
{
    button_.setCheckable(true);
    connect(&button_, &QToolButton::clicked, this, [this] {
        setMode(info(mode_).next);
        ui_.surface.showOsd("topmost", button_.accessibleName());
    });
    auto *action = ui_.actions.get(PlayerActions::AlwaysOnTop);
    connect(action, &QAction::triggered, this, [this, action](bool enabled) {
        setMode(enabled ? TopmostMode::Always : TopmostMode::Off);
        ui_.surface.showToggleOsd(action->text(), enabled);
    });
    connect(&player_, &Player::mediaChanged, this, &TopmostController::syncWindow);
    connect(&player_, &Player::pausedChanged, this, &TopmostController::syncWindow);
    connect(&fullscreen_, &FullscreenController::modeChanged, this, &TopmostController::syncWindow);
    updateButton();
}

void TopmostController::setMode(TopmostMode mode)
{
    if (mode_ == mode) return;
    mode_ = mode;
    updateButton();
    syncWindow();
    emit modeChanged();
}

void TopmostController::refreshIcon()
{
    button_.setIcon(Theme::icon(info(mode_).icon, ui_.window.palette()));
}

void TopmostController::updateButton()
{
    const auto current = info(mode_);
    const auto name = tr("Always on top: %1").arg(current.label);
    const auto next = tr("Click to switch to “%1”").arg(info(current.next).label);
    button_.setAccessibleName(name);
    button_.setAccessibleDescription(next);
    button_.setToolTip(name + '\n' + next);
    refreshIcon();
    ui_.actions.get(PlayerActions::AlwaysOnTop)->setChecked(mode_ != TopmostMode::Off);
}

void TopmostController::syncWindow()
{
    const bool pinned = mode_ == TopmostMode::Always
        || (mode_ == TopmostMode::Playing && player_.state() == Player::State::Loaded && !player_.paused())
        || (mode_ == TopmostMode::Fullscreen && fullscreen_.isImmersive());
    auto &window = ui_.window;
    const auto hwnd = reinterpret_cast<HWND>(window.internalWinId());
    if (!hwnd) {
        window.setWindowFlag(Qt::WindowStaysOnTopHint, pinned);
    } else {
        // QWidget::setWindowFlag hides a visible window and can exit fullscreen.
        // Only change the native Z order, then mirror it in the widget flags.
        const auto onTop = [hwnd] { return (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
        constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        if (onTop() != pinned && !SetWindowPos(hwnd, pinned ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, flags)) {
            ui_.surface.showOsd("error", tr("Could not change the always-on-top setting"));
        }
        window.overrideWindowFlags(window.windowFlags().setFlag(Qt::WindowStaysOnTopHint, onTop()));
    }
    button_.setChecked(window.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
}
