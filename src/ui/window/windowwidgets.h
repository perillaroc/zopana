#pragma once

class ControlBar;
class PlayerActions;
class PlaylistHost;
class VideoSurface;
class VideoWidget;
class QMainWindow;
class QSlider;
class QWidget;

// Shared by the window controllers, all owned by the main window.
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
