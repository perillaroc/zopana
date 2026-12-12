#pragma once

class ControlBar;
class PlayerActions;
class PlaylistHost;
class VideoSurface;
class VideoWidget;
class QMainWindow;
class QSlider;
class QWidget;

// Both window controllers use the same widgets, all owned by the main window.
struct WindowWidgets {
    QMainWindow &window;
    QWidget &topBar;
    QSlider &opacity;
    ControlBar &controls;
    VideoSurface &surface;
    VideoWidget &video;
    PlaylistHost &playlist;
    PlayerActions &actions;
};
