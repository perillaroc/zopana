#pragma once

#include "windowwidgets.h"
#include <QObject>
#include <QRect>
#include <QTimer>

class Player;

class FullscreenController final : public QObject
{
    Q_OBJECT
public:
    FullscreenController(WindowWidgets widgets, const Player &player);
    bool isImmersive() const;
    bool restoreMaximized() const;
    QRect windowedGeometry() const;
    void toggleFullscreen();
    void toggleMaximize();
    void windowStateChanged();
    void activationChanged();
    void handleEvent(QWidget *widget, QEvent *event);
    void revealControls();

signals:
    void modeChanged();

private:
    void enterFullscreen(bool withControls);
    void leaveFullscreen();
    void updateControls();
    bool controlsBusy() const;
    QWidget *barAt(QPoint globalPosition) const;
    void updateHover(QPoint globalPosition, Qt::MouseButtons buttons);
    void hideControls();

    const WindowWidgets ui_;
    const Player &player_;
    QTimer hideTimer_;
    QRect geometryBeforeFullscreen_;
    bool wasMaximized_ = false;
    bool fullscreenWithControls_ = false, restoreFullscreenWithControls_ = false;
};
