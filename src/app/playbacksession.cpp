#include "playbacksession.h"
#include "playlist/playlistcontroller.h"
#include "settings/preferences.h"
#include "ui/controls/controlbar.h"
#include "ui/window/videosurface.h"
#include "video/videowidget.h"

#include <QFileInfo>
#include <QPointer>

PlaybackSession::PlaybackSession(Player &player, HistoryStore &history, const Preferences &preferences,
                                 PlaylistController &playlist, VideoWidget &video, VideoSurface &surface, ControlBar &controls)
    : player_(player), history_(history), preferences_(preferences), playlist_(playlist), video_(video), surface_(surface),
      controls_(controls)
{
    watchPlayback();
    watchStartPosition();
}

void PlaybackSession::watchPlayback()
{
    progressTimer_.setInterval(5000);
    connect(&progressTimer_, &QTimer::timeout, this, &PlaybackSession::flushProgress);
    progressTimer_.start();
    connect(&player_, &Player::detailsChanged, this, [this] {
        if (player_.state() == Player::State::Loaded && !player_.recovering()) {
            const bool loop = player_.loopActive();
            if (loopWasActive_ && !loop && skip_.inOutro(player_.position())) skip_.watchingOutro = true;
            loopWasActive_ = loop;
        }
        tryStart();
    });
    connect(&player_, &Player::fileOpening, this, [this] {
        flushProgress();
        resetStart();
        if (preferences_.resetViewOnOpen) video_.resetView();
    });
    connect(&player_, &Player::stopping, this, [this] {
        flushProgress();
        resetStart();
        recordCurrent_ = false;
    });
    connect(&player_, &Player::mediaChanged, this, [this](Player::State state, const QString &path, const QString &) {
        if (state == Player::State::Loading && !player_.lastLoadWasRecovery()) {
            currentPath_ = path;
            prepareFile();
        }
        if (state == Player::State::Loaded && !player_.lastLoadWasRecovery()) {
            if (startState_ != StartState::Ready) armStartTimer(2000);
            tryStart();
            flushProgress();
        }
        if (state == Player::State::Error || state == Player::State::Idle) {
            resetStart();
            recordCurrent_ = false;
        }
        if (state == Player::State::Idle && path.isEmpty()) currentPath_.clear();
    });
    // A window can continue playing after its session has been detached.
    playlist_.setCompletionHandler(
        [session = QPointer(this), playlist = QPointer(&playlist_)](const Player::PlaybackIdentity &playback) {
            if (session)
                session->onPlaybackCompleted(playback);
            else if (playlist)
                playlist->advanceAfterCompletion(playback);
        });
    const auto mediaBoundsChanged = [this] {
        updateSkipBounds();
        tryStart();
    };
    connect(&player_, &Player::durationChanged, this, mediaBoundsChanged);
    connect(&player_, &Player::seekableChanged, this, mediaBoundsChanged);
    connect(&player_, &Player::audioAvailableChanged, this, &PlaybackSession::tryStart);
    connect(&video_, &QOpenGLWidget::frameSwapped, this, &PlaybackSession::tryStart);
    connect(&player_, &Player::pausedChanged, this, [this](bool paused) {
        if (paused) flushProgress();
    });
    connect(&player_, &Player::playbackAdvanced, this, &PlaybackSession::onPlaybackAdvanced);
}

void PlaybackSession::watchStartPosition()
{
    startTimer_.setSingleShot(true);
    connect(&startTimer_, &QTimer::timeout, this, &PlaybackSession::startTimedOut);
    connect(&surface_, &VideoSurface::resumeChosen, this, &PlaybackSession::chooseResume);
    connect(&player_, &Player::startPlaybackRequested, this, [this] {
        if (startState_ == StartState::Deciding) chooseResume(false);
    });
    connect(&player_, &Player::startPositionResolved, this, [this](const auto &playback, auto reason, bool succeeded) {
        if (startState_ != StartState::Seeking || playback != startPlayback_ || reason != startReason_) return;
        if (!succeeded)
            startTimedOut();
        else {
            if (skip_.inOutro(player_.position())) {
                skip_.watchingOutro = true;
                if (reason == Player::StartPosition::Resume)
                    surface_.showOsd("skip", tr("Your saved position is in the outro. You can keep watching it."), 3500);
            }
            releaseStart();
        }
    });
    connect(&player_, &Player::seekRequested, this, [this](double target) {
        skip_.watchingOutro = skip_.inOutro(target);
        if (startState_ == StartState::Ready) return;
        surface_.hideResumePrompt();
        startState_ = StartState::Seeking;
        startReason_ = Player::StartPosition::User;
        startTarget_ = target;
        armStartTimer(5000);
    });
    connect(&player_, &Player::seekSettled, this,
            [this](double position) { skip_.watchingOutro = skip_.inOutro(position); });
    connect(&player_, &Player::restored, this, [this] {
        updateSkipBounds();
        if (startState_ == StartState::Seeking) {
            if ((startReason_ == Player::StartPosition::SkipIntro && skip_.introSeconds == 0) ||
                (startReason_ == Player::StartPosition::Resume && !preferences_.recordHistory))
                chooseResume(false);
            else
                startAt(startTarget_, startReason_);
        } else if (startState_ == StartState::Deciding) {
            armStartTimer(surface_.resumePromptVisible() ? 8000 : 2000);
            tryStart();
        }
    });
}

void PlaybackSession::historyPreferenceChanged()
{
    if (!preferences_.recordHistory) {
        recordCurrent_ = false;
        discardResume();
    } else if (!currentPath_.isEmpty() && !suppressedPaths_.contains(mediaPathKey(currentPath_))) {
        recordCurrent_ = true;
    }
}

void PlaybackSession::clearHistory()
{
    recordCurrent_ = false;
    if (!currentPath_.isEmpty()) suppressedPaths_.insert(mediaPathKey(currentPath_));
    discardResume();
    history_.clear();
}

void PlaybackSession::flushProgress()
{
    if (player_.state() == Player::State::Loaded) recordProgress(false);
}

void PlaybackSession::onPlaybackCompleted(const Player::PlaybackIdentity &playback)
{
    if (!player_.ownsCompletion(playback)) return;
    resetStart();
    const bool recorded = recordProgress(true);
    recordCurrent_ = false;
    if (!recorded) {
        playlist_.advanceAfterCompletion(playback);
        return;
    }
    // Finish writing the old file before advancing to a new playback identity.
    history_.afterPendingWrite([playlist = QPointer(&playlist_), playback] {
        if (playlist) playlist->advanceAfterCompletion(playback);
    });
}

bool PlaybackSession::recordProgress(bool ended)
{
    if (!preferences_.recordHistory || !recordCurrent_ || startState_ != StartState::Ready || currentPath_.isEmpty() ||
        currentPath_ != player_.path())
        return false;
    return history_.remember(currentPath_, player_.position(), player_.duration(), ended);
}

void PlaybackSession::prepareFile()
{
    const auto key = mediaPathKey(currentPath_);
    if (!player_.automaticOpen()) suppressedPaths_.remove(key);
    recordCurrent_ = preferences_.recordHistory && !suppressedPaths_.contains(key);
    if (player_.resumeAllowed() && preferences_.recordHistory && preferences_.resumePolicy != 2) {
        resumeEntry_ = history_.find(currentPath_);
        if (resumeEntry_ && !resumeEntry_->resumable()) resumeEntry_.reset();
    }
    if (preferences_.skipEnabled && QFileInfo(currentPath_).isAbsolute()) {
        if (preferences_.introEnabled) skip_.introSeconds = preferences_.introSeconds;
        if (preferences_.outroEnabled) skip_.outroSeconds = preferences_.outroSeconds;
    }
    if (resumeEntry_ || skip_.introSeconds > 0) {
        startState_ = StartState::Deciding;
        player_.holdStart(true);
    }
}

void PlaybackSession::disableSkipping()
{
    skip_ = {};
    controls_.setSkipRanges(0, 0);
    if (startState_ == StartState::Seeking && startReason_ == Player::StartPosition::SkipIntro)
        chooseResume(false);
    else if (startState_ == StartState::Deciding && !resumeEntry_ && !player_.recovering()) {
        if (player_.state() == Player::State::Loaded)
            releaseStart();
        else
            player_.setInitialPaused(false);
    }
}

void PlaybackSession::updateSkipBounds()
{
    if (player_.state() != Player::State::Loaded || player_.recovering()) return;
    const auto bounds = skip_.updateBounds(player_.duration(), player_.seekable(), player_.position());
    if (bounds == SkipPolicy::Bounds::Ready)
        controls_.setSkipRanges(skip_.introSeconds, skip_.outroStart);
    else
        controls_.setSkipRanges(0, 0);
    if (bounds == SkipPolicy::Bounds::Invalid)
        surface_.showOsd("skip", tr("Skip durations exceed this file’s usable length. Playing the entire file."), 4000);
}

void PlaybackSession::onPlaybackAdvanced(const Player::PlaybackIdentity &playback, double before, double position)
{
    if (startState_ != StartState::Ready || controls_.seekPreviewActive() || !skip_.crossedOutro(before, position))
        return;
    if (!player_.completeOutro(playback)) skip_.watchingOutro = true;
}

void PlaybackSession::tryStart()
{
    if (startState_ != StartState::Deciding || player_.state() != Player::State::Loaded || player_.recovering() ||
        player_.playbackIdentity() != startPlayback_)
        return;
    if (!resumeEntry_ && skip_.introSeconds == 0) {
        releaseStart();
        return;
    }
    if (!player_.canSeek()) return;
    if (!resumeEntry_ || resumeEntry_->position >= player_.duration() - 30) {
        chooseResume(false);
        return;
    }
    if (preferences_.resumePolicy == 1) {
        chooseResume(true);
        return;
    }
    if (surface_.resumePromptVisible() || player_.tracks().isEmpty()) return;
    for (const auto &track : player_.tracks())
        if (track.type == "video" && !video_.canCapture()) return;
    surface_.showResumePrompt(int(resumeEntry_->position));
    armStartTimer(8000);
}

void PlaybackSession::armStartTimer(int milliseconds)
{
    startPlayback_ = player_.playbackIdentity();
    startTimer_.start(milliseconds);
}

void PlaybackSession::startTimedOut()
{
    if (startState_ == StartState::Ready || player_.playbackIdentity() != startPlayback_ ||
        player_.state() != Player::State::Loaded || player_.recovering())
        return;
    if (startState_ == StartState::Deciding && surface_.resumePromptVisible()) {
        chooseResume(false);
        return;
    }
    if (startState_ == StartState::Deciding) {
        releaseStart(tr("Could not verify the start time. Using the original start position."));
    } else if (startReason_ == Player::StartPosition::SkipIntro || startReason_ == Player::StartPosition::Resume) {
        surface_.showOsd("skip", tr("Could not finish seeking. Tried playing from the beginning."), 4000);
        startAt(0, Player::StartPosition::Beginning);
    } else {
        releaseStart(tr("Could not finish seeking. Playback resumed."));
    }
}

void PlaybackSession::startAt(double seconds, Player::StartPosition reason)
{
    resumeEntry_.reset();
    surface_.hideResumePrompt();
    startState_ = StartState::Seeking;
    startReason_ = reason;
    startTarget_ = seconds;
    armStartTimer(5000);
    if (!player_.seekToStart(seconds, reason)) startTimedOut();
}

void PlaybackSession::resetStart()
{
    startTimer_.stop();
    surface_.hideResumePrompt();
    startState_ = StartState::Ready;
    resumeEntry_.reset();
    player_.holdStart(false);
    skip_ = {};
    controls_.setSkipRanges(0, 0);
    loopWasActive_ = false;
}

void PlaybackSession::releaseStart(const QString &message)
{
    startTimer_.stop();
    surface_.hideResumePrompt();
    startState_ = StartState::Ready;
    resumeEntry_.reset();
    player_.cancelStartSeek();
    player_.holdStart(false);
    if (!message.isEmpty()) surface_.showOsd("skip", message, 4000);
    player_.setPaused(false);
}

void PlaybackSession::discardResume()
{
    resumeEntry_.reset();
    if (startState_ == StartState::Seeking && startReason_ == Player::StartPosition::Resume)
        chooseResume(false);
    else if (startState_ == StartState::Deciding)
        tryStart();
}

void PlaybackSession::chooseResume(bool resume)
{
    if (startState_ == StartState::Ready || player_.state() != Player::State::Loaded || player_.recovering()) return;
    if (resume && resumeEntry_ && resumeEntry_->resumable() && resumeEntry_->position < player_.duration() - 30) {
        startAt(resumeEntry_->position, Player::StartPosition::Resume);
    } else if (skip_.introSeconds > 0 && player_.canSeek() && !player_.loopActive()) {
        startAt(skip_.introSeconds, Player::StartPosition::SkipIntro);
    } else if (startState_ == StartState::Seeking) {
        startAt(0, Player::StartPosition::Beginning);
    } else {
        releaseStart();
    }
}
