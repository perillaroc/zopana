#pragma once

#include "playback/player.h"
#include "playback/skippolicy.h"
#include "settings/historystore.h"

#include <QObject>
#include <QSet>
#include <QTimer>
#include <optional>

class ControlBar;
class PlaylistController;
class VideoSurface;
class VideoWidget;
struct Preferences;

// Keeps resume, intro/outro skipping and history updates tied to the active playback.
class PlaybackSession final : public QObject
{
    Q_OBJECT
public:
    PlaybackSession(Player &player, HistoryStore &history, const Preferences &preferences, PlaylistController &playlist,
                    VideoWidget &video, VideoSurface &surface, ControlBar &controls);
    bool resumePending() const { return startState_ == StartState::Deciding && resumeEntry_.has_value(); }
    void chooseResume(bool resume);
    void flushProgress();
    void clearHistory();
    void historyPreferenceChanged();
    void disableSkipping();

private:
    void watchPlayback();
    void watchStartPosition();
    void prepareFile();
    void updateSkipBounds();
    void onPlaybackAdvanced(const Player::PlaybackIdentity &playback, double before, double position);
    void onPlaybackCompleted(const Player::PlaybackIdentity &playback);
    bool recordProgress(bool ended);
    void tryStart();
    void startAt(double seconds, Player::StartPosition reason);
    void discardResume();
    void releaseStart(const QString &message = {});
    void resetStart();
    void armStartTimer(int milliseconds);
    void startTimedOut();

    Player &player_;
    HistoryStore &history_;
    const Preferences &preferences_;
    PlaylistController &playlist_;
    VideoWidget &video_;
    VideoSurface &surface_;
    ControlBar &controls_;

    enum class StartState { Ready, Deciding, Seeking };
    StartState startState_ = StartState::Ready;
    Player::PlaybackIdentity startPlayback_;
    Player::StartPosition startReason_ = Player::StartPosition::Beginning;
    double startTarget_ = 0;
    QTimer progressTimer_, startTimer_;
    std::optional<HistoryEntry> resumeEntry_;
    SkipPolicy skip_;
    bool loopWasActive_ = false;
    QString currentPath_;
    QSet<QString> suppressedPaths_;
    bool recordCurrent_ = false;
};
