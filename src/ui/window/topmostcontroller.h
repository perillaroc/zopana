#pragma once

#include "windowwidgets.h"
#include "settings/preferences.h"
#include <QObject>

class FullscreenController;
class Player;
class QToolButton;

class TopmostController final : public QObject
{
    Q_OBJECT
public:
    TopmostController(WindowWidgets widgets, QToolButton &button, const Player &player, const FullscreenController &fullscreen);
    TopmostMode mode() const { return mode_; }
    void setMode(TopmostMode mode);
    void refreshIcon();
    void syncWindow();

signals:
    void modeChanged();

private:
    void updateButton();
    const WindowWidgets ui_;
    QToolButton &button_;
    const Player &player_;
    const FullscreenController &fullscreen_;
    TopmostMode mode_ = TopmostMode::Off;
};
