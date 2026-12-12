#pragma once

#include "playback/player.h"
#include "playlist/relatedvideomode.h"
#include "settings/preferences.h"
#include <QMainWindow>

class ControlBar;
class MediaControls;
class OpacitySlider;
class QMenu;
class FullscreenController;
class PlayerActions;
class PlayerMenu;
class VideoSurface;
class VideoWidget;
class PlaylistController;
class PlaylistControls;
class PlaylistHost;
class QLabel;
class QShowEvent;
class QToolButton;
class TopmostController;
class WindowSizeController;

class MainWindow final : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(Player &player, QWidget *parent = nullptr);
    struct SessionUi {
        PlayerActions &actions;
        PlaylistController &playlist;
        PlaylistHost &host;
        VideoSurface &surface;
        VideoWidget &video;
        ControlBar &controls;
        MediaControls &media;
        TopmostController &topmost;
        QMenu &recent;
    };
    SessionUi sessionUi() const;

    void ingestPaths(const QStringList &paths, bool replace, int row = -1);
    RelatedVideoMode relatedVideoMode() const;
    void setRelatedVideoMode(RelatedVideoMode mode);
    bool videoContextValid() const;
    bool restoreMaximized() const;
    QRect windowedGeometry() const;
    WindowSizePolicy sizePolicy() const;
    double lastVideoScale() const;
    void setWindowSizing(WindowSizePolicy policy, double scale);
    WindowOpacity opacity() const;
    void setOpacity(WindowOpacity opacity);

signals:
    void windowSizingChanged();
    void opacityChanged();

protected:
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    PlayerMenu *setupTopBar();
    void bindActions();
    void bindPlayback();
    void updateTopBarLayout();
    void updateWindowButtons();
    void updateFraming();
    void updateRateLabel();
    void enableResizeFrame();
    void updateMedia(Player::State state, const QString &path, const QString &error);
    void updatePresentation();
    void showShortcuts();
    void gotoTime();
    void updateTimeline();
    void updateVolumeActions();
    void updateRotation();

    Player &player_;
    VideoWidget *video_ = nullptr;
    VideoSurface *surface_ = nullptr;
    ControlBar *controls_ = nullptr;
    QWidget *topBar_ = nullptr;
    QLabel *title_ = nullptr, *zoomLabel_ = nullptr, *rateLabel_ = nullptr;
    QToolButton *menuButton_ = nullptr, *minimize_ = nullptr, *maximize_ = nullptr, *close_ = nullptr;
    QToolButton *modeButton_ = nullptr, *fullscreenButton_ = nullptr, *fitButton_ = nullptr;
    OpacitySlider *opacitySlider_ = nullptr;
    QToolButton *topmostButton_ = nullptr;
    TopmostController *topmost_ = nullptr;
    PlayerActions *actions_ = nullptr;
    QMenu *rotationMenu_ = nullptr;
    QMenu *recentFilesMenu_ = nullptr;
    MediaControls *mediaControls_ = nullptr;
    PlaylistController *playlist_ = nullptr;
    PlaylistControls *playlistControls_ = nullptr;
    PlaylistHost *playlistHost_ = nullptr;
    WindowSizeController *windowSize_ = nullptr;
    FullscreenController *fullscreen_ = nullptr;

    Player::State state_ = Player::State::Idle;
    QString path_;
    double durationSeconds_ = 0, position_ = 0;
    bool paused_ = false;
    bool audioAvailable_ = false;
    bool maximizePressed_ = false;
};
