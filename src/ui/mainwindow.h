#pragma once

#include "player.h"
#include "relatedvideomode.h"
#include "windowsizing.h"
#include <QMainWindow>
#include <QPointer>
#include <QTimer>
#include <optional>

class ControlBar;
class PlayerActions;
class PlayerMenu;
class VideoSurface;
class VideoWidget;
class PlaylistController;
class PlaylistPanel;
class PlaylistHost;
class FolderScanner;
class QSplitter;
class QLabel;
class QShowEvent;
class QScreen;
class QToolButton;
class QUrl;
class QWindow;

class MainWindow final : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(Player &player, QWidget *parent = nullptr);
    void ingestPaths(const QStringList &paths, bool replace, int row = -1);
    RelatedVideoMode relatedVideoMode() const { return relatedVideoMode_; }
    void setRelatedVideoMode(RelatedVideoMode mode);
    bool videoContextValid() const;
    bool restoreMaximized() const { return isFullScreen()?wasMaximized_:isMaximized(); }
    QRect windowedGeometry() const;
    WindowSizePolicy sizePolicy() const { return sizePolicy_; }
    double lastVideoScale() const { return lastVideoScale_; }
    void setWindowSizing(WindowSizePolicy policy, double scale);

signals:
    void windowSizingChanged();

protected:
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    void openFile();
    void openFiles(bool append);
    void openPlaylistFile(bool append);
    void exportPlaylistFile();
    void addFolder();
    PlayerMenu *setupTopBar();
    void setupMenus(PlayerMenu &menu);
    void updateTopBarLayout();
    void updateWindowButtons();
    void updateFraming();
    void updateRateLabel();
    void enableResizeFrame();
    void setupPlaylist();
    void updatePlaylistActions();
    void ingestUrls(const QList<QUrl> &urls, bool replace, int row = -1);
    bool isImmersiveFullscreen() const { return isFullScreen() && !fullscreenWithControls_; }
    void toggleFullscreen();
    void toggleMaximize();
    void enterFullscreen(bool withControls);
    void leaveFullscreen();
    void updateFullscreenControls();
    void updateMedia(Player::State state, const QString &path, const QString &error);
    void updatePresentation();
    void showShortcuts();
    void gotoTime();
    bool fullscreenControlsBusy() const;
    QWidget *fullscreenBarAt(QPoint globalPosition) const;
    void updateFullscreenHover(QPoint globalPosition, Qt::MouseButtons buttons);
    void revealControls();
    void hideControls();
    void updateTimeline();
    void updateVolumeActions();
    void updateRotation();
    void watchWindowScreen();
    void scheduleVideoResize(std::optional<double> requestedScale = std::nullopt);
    void cancelVideoResize();
    void resizeForVideo();

    Player &player_;
    VideoWidget *video_ = nullptr;
    VideoSurface *surface_ = nullptr;
    ControlBar *controls_ = nullptr;
    QWidget *topBar_ = nullptr;
    QLabel *title_ = nullptr, *zoomLabel_ = nullptr, *rateLabel_ = nullptr;
    QToolButton *menuButton_ = nullptr, *minimize_ = nullptr, *maximize_ = nullptr, *close_ = nullptr;
    QToolButton *modeButton_ = nullptr, *fullscreenButton_ = nullptr, *fitButton_ = nullptr;
    PlayerActions *actions_ = nullptr;
    QSplitter *splitter_ = nullptr;
    PlayerMenu *rotationMenu_ = nullptr;
    PlaylistController *playlist_ = nullptr;
    PlaylistPanel *panel_ = nullptr;
    PlaylistHost *playlistHost_ = nullptr;
    FolderScanner *scanner_ = nullptr;
    struct FolderDrop { bool replace; quint64 beforeId; };
    std::optional<FolderDrop> folderDrop_;
    RelatedVideoMode relatedVideoMode_ = RelatedVideoMode::SimilarNames;
    Player::State state_ = Player::State::Idle;
    QString path_;
    QSize videoSize_;
    WindowSizePolicy sizePolicy_ = WindowSizePolicy::LastGeometry;
    double lastVideoScale_ = 1;
    QPointer<QWindow> watchedWindow_;
    QMetaObject::Connection screenChanged_, workAreaChanged_;
    QPointer<QScreen> sizingScreen_;
    std::optional<double> requestedVideoScale_;
    bool applyingVideoResize_ = false;
    bool videoResizeDeferred_ = false, movingWindow_ = false;
    int playlistDockExtent_ = 0;
    QRect geometryBeforeFullscreen_;
    double durationSeconds_ = 0, position_ = 0;
    bool paused_ = false, wasMaximized_ = false;
    bool fullscreenWithControls_ = false, restoreFullscreenWithControls_ = false;
    bool audioAvailable_ = false;
    bool maximizePressed_ = false;
    QTimer hideTimer_, videoResizeTimer_;
};
