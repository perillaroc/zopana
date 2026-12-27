#pragma once
#include <QObject>
struct PlayerMenus;
class Player;
class PlayerActions;
class VideoWidget;
class VideoSurface;
class ControlBar;
class QMainWindow;
class QMenu;
class QActionGroup;
class QDoubleSpinBox;
class CaptureService;

class MediaControls final : public QObject
{
    Q_OBJECT
public:
    MediaControls(Player &player, PlayerActions &actions, VideoWidget &video, VideoSurface &surface,
                  ControlBar &bar, QMainWindow &window, const PlayerMenus &menus);
    void refresh();
    CaptureService &captures() const { return *captures_; }
    void setCaptureDirectory(const QString &directory);
private:
    void updateVideoActions();
    void updateFramingActions();
    void updateComparisonAction();
    void updateSavedViewActions();
    void updateReferenceDisplay();
    void updateFrameActions();
    void updateLoopActions();
    void showAdjustment(const QString &property);
    void showTrack(const QString &type);
    void rebuildChapters();
    void updateSeekNavigation();
    void jumpToChapter(qsizetype chapter, double origin);
    void tracksMenu(QMenu *menu, QActionGroup *group, const QString &type);
    void loadSubtitle();
    QDoubleSpinBox *numberControl(QMenu *menu, const QString &property, const QString &name, double minimum, double maximum, const QString &description);
    Player &player_;
    PlayerActions &actions_;
    VideoWidget &video_;
    VideoSurface &surface_;
    ControlBar &bar_;
    QMainWindow &window_;
    CaptureService *captures_;
    QMenu *audioTracks_, *subtitleTracks_, *rateMenu_, *chaptersMenu_;
    QActionGroup *audioTrackActions_, *subtitleTrackActions_, *chapterEntries_;
    QDoubleSpinBox *audioDelay_, *subDelay_, *subScale_;
    bool refreshPending_ = false, captureReady_ = false;
    qsizetype currentChapter_ = -1;
};
