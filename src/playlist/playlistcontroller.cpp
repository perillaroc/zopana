#include "playlistcontroller.h"
#include "mediafiles.h"
#include "playlistfile.h"
#include <QFile>
#include <QFileInfo>
#include <QTimer>
#include <algorithm>
#include <utility>

PlaylistController::PlaylistController(Player &player, QObject *parent, std::optional<quint32> shuffleSeed)
    : QObject(parent), model_(this), player_(player),
      random_(shuffleSeed ? QRandomGenerator(*shuffleSeed) : QRandomGenerator::securelySeeded()),
      reorderRandom_(shuffleSeed ? QRandomGenerator(*shuffleSeed) : QRandomGenerator::securelySeeded())
{
    connect(&player_, &Player::sessionChanged, this, &PlaylistController::session);
    connect(&player_, &Player::playbackCompleted, this, [this](const Player::PlaybackIdentity &playback) {
        if (completionHandler_) completionHandler_(playback);
        else advanceAfterCompletion(playback);
    });
    connect(&player_, &Player::pausedChanged, this, [this](bool paused) {
        if (player_.itemId() == model_.currentId()) model_.setStatus(model_.currentId(), paused ? tr("Paused") : tr("Playing"));
    });
    connect(&player_, &Player::durationChanged, this, [this](double seconds) {
        const auto id = player_.itemId();
        if (player_.state() == Player::State::Loaded && id && id == model_.currentId()) model_.setPlaybackDuration(id, seconds);
    });
    connect(&player_, &Player::videoSizeChanged, this, [this](QSize size) {
        const auto id = player_.itemId();
        if (id && id == model_.currentId() && player_.videoTransformReady()) model_.setPlaybackVideoSize(id, size);
    });
    connect(&model_, &QAbstractItemModel::rowsMoved, this, [this] { emit changed(); });
    connect(&model_, &QAbstractItemModel::rowsAboutToBeInserted, this, &PlaylistController::manualOrder);
    connect(&model_, &QAbstractItemModel::rowsAboutToBeRemoved, this, &PlaylistController::manualOrder);
    connect(&model_, &QAbstractItemModel::rowsAboutToBeMoved, this, &PlaylistController::manualOrder);
    connect(&model_, &QAbstractItemModel::modelAboutToBeReset, this, &PlaylistController::manualOrder);
    connect(&relatedScanner_, &FolderScanner::completed, this, [this](const QStringList &paths) {
        insertRelatedVideos(paths);
        resumePendingAdvance();
    });
    connect(&relatedScanner_, &FolderScanner::canceled, this, &PlaylistController::resumePendingAdvance);
    connect(&probe_, &MetadataProbe::finished, this, &PlaylistController::sortItemRead);
    connect(&probe_, &MetadataProbe::versionsChecked, this, &PlaylistController::sortVersionsChecked);
}

QList<quint64> PlaylistController::openFiles(const QStringList &paths, RelatedVideoMode mode)
{
    const auto ids = addFiles(paths, true);
    if (mode == RelatedVideoMode::Off || ids.size() != 1) return ids;
    const auto *item = model_.item(ids.first());
    if (item && MediaFiles::video(item->path)
        && std::count_if(paths.cbegin(), paths.cend(), [](const QString &path) { return !MediaFiles::subtitle(path); }) == 1) {
        relatedScanner_.startRelated(item->path, mode == RelatedVideoMode::AllVideos);
    }
    return ids;
}

void PlaylistController::insertRelatedVideos(const QStringList &paths)
{
    const auto *current = model_.item(model_.currentId());
    if (!current || model_.rowCount() != 1 || paths.size() < 2) return;
    const auto anchor = std::find_if(paths.cbegin(), paths.cend(), [&](const QString &path) {
        return path.compare(current->path, Qt::CaseInsensitive) == 0;
    });
    if (anchor == paths.cend()) return;

    // Keep the playing item and its subtitles in place while the model inserts its neighbors.
    const auto index = std::distance(paths.cbegin(), anchor);
    auto added = model_.insert(paths.first(index), 0);
    added.append(model_.insert(paths.sliced(index + 1)));
    if (added.isEmpty()) return;
    if (shuffleEnabled_) bag_.append(added);
    emit changed();
    emit message(tr("Added %n related video(s) automatically.", nullptr, int(added.size())));
}

void PlaylistController::resumePendingAdvance()
{
    if (const auto ended = std::exchange(pendingRelatedEnd_, std::nullopt)) {
        // A manual queue edit can cancel discovery before the model has inserted its new rows.
        QTimer::singleShot(0, this, [this, playback = *ended] { advanceAfterCompletion(playback); });
    }
}

QList<quint64> PlaylistController::addFiles(const QStringList &paths, bool replace, int row)
{
    return addFiles(paths, replace, row, ImportKind::Media);
}

QList<quint64> PlaylistController::importPlaylist(const QString &fileName, bool replace)
{
    const auto contents = PlaylistFile::read(fileName);
    if (!contents.error.isEmpty()) {
        emit message(contents.error);
        return {};
    }
    QStringList skipped;
    if (contents.networkPaths) skipped.append(tr("%n non-local URL(s)", nullptr, int(contents.networkPaths)));
    if (contents.invalidPaths) skipped.append(tr("%n invalid path(s)", nullptr, int(contents.invalidPaths)));
    return addFiles(contents.paths, replace, -1, ImportKind::Playlist, skipped);
}

bool PlaylistController::exportPlaylist(const QString &fileName)
{
    if (!model_.rowCount()) return false;
    QStringList paths;
    paths.reserve(model_.rowCount());
    for (int row = 0; row < model_.rowCount(); ++row)
        paths.append(model_.index(row).data(PlaylistModel::PathRole).toString());
    const auto error = PlaylistFile::write(fileName, paths);
    if (!error.isEmpty()) {
        emit message(tr("Could not save the playlist. %1").arg(error));
        return false;
    }
    emit message(tr("Exported %n item(s) to the local playlist.", nullptr, int(paths.size())));
    return true;
}

QList<quint64> PlaylistController::addFiles(const QStringList &paths, bool replace, int row, ImportKind kind, QStringList skipped)
{
    QStringList media, subtitles;
    QSet<QString> subtitleKeys;
    int folders = 0, unreadable = 0, unsupported = 0, duplicates = 0;
    bool onlySubtitles = true;
    for (const auto &path : paths) {
        const QFileInfo file(path);
        const auto absolutePath = file.absoluteFilePath();
        const bool subtitle = kind == ImportKind::Media && MediaFiles::subtitle(path);
        onlySubtitles &= subtitle;
        if (file.isDir()) {
            ++folders;
        } else if (!file.isFile() || !QFile(absolutePath).open(QIODevice::ReadOnly)) {
            ++unreadable;
        } else if (subtitle) {
            const auto key = MediaFiles::key(absolutePath);
            if (subtitleKeys.contains(key)) ++duplicates;
            else {
                subtitleKeys.insert(key);
                subtitles.append(absolutePath);
            }
        } else if (MediaFiles::media(path)) {
            media.append(absolutePath);
        } else {
            ++unsupported;
        }
    }
    if (replace && !media.isEmpty()) {
        resetAdvance();
        history_.clear();
        historyPosition_ = -1;
        bag_.clear();
        model_.clear();
    }
    const bool wasEmpty = model_.rowCount() == 0;
    const auto ids = media.isEmpty() ? QList<quint64>{} : model_.insert(media, row);
    duplicates += int(media.size() - ids.size());

    QStringList notices;
    int unmatched = 0;
    if (onlySubtitles && !subtitles.isEmpty()) {
        if (player_.state() == Player::State::Loaded) {
            for (const auto &path : subtitles) player_.addSubtitle(path);
        } else {
            notices.append(tr("Open a media file before adding subtitles."));
        }
    } else if (!subtitles.isEmpty()) {
        QStringList matching;
        if (!ids.isEmpty()) {
            const auto stem = QFileInfo(model_.item(ids.first())->path).completeBaseName();
            for (const auto &path : subtitles) {
                if (QFileInfo(path).completeBaseName().compare(stem, Qt::CaseInsensitive) == 0)
                    matching.append(path);
            }
            if (!matching.isEmpty()) model_.setSubtitles(ids.first(), matching);
        }
        unmatched = int(subtitles.size() - matching.size());
    }

    if (folders) skipped.append(tr("%n folder(s)", nullptr, int(folders)));
    if (unreadable) skipped.append(tr("%n missing or unreadable file(s)", nullptr, int(unreadable)));
    if (unsupported) skipped.append(tr("%n unsupported file(s)", nullptr, int(unsupported)));
    if (duplicates) skipped.append(tr("%n duplicate path(s)", nullptr, int(duplicates)));
    if (unmatched) skipped.append(tr("%n unmatched subtitle file(s)", nullptr, int(unmatched)));
    if (!skipped.isEmpty()) notices.append(tr("Skipped %1.").arg(skipped.join(tr(", "))));
    else if (kind == ImportKind::Playlist && ids.isEmpty()) notices.append(tr("No local media to import from this playlist."));
    if (folders) notices.append(tr("Use Add Folder to import media from folders."));
    if (!notices.isEmpty()) emit message(notices.join(' '));

    if (!ids.isEmpty()) {
        if (shuffleEnabled_) bag_.append(ids);
        if (replace || wasEmpty) start(ids.first(), false);
        emit changed();
    }
    return ids;
}
void PlaylistController::setPlaybackOrder(RepeatMode repeatMode, bool shuffleEnabled)
{
    if (repeatMode_ == repeatMode && shuffleEnabled_ == shuffleEnabled) return;
    repeatMode_ = repeatMode;
    if (shuffleEnabled_ != shuffleEnabled) {
        shuffleEnabled_ = shuffleEnabled;
        resetShuffle();
    }
    emit playbackOrderChanged();
    emit changed();
}

void PlaylistController::cycleRepeatMode()
{
    switch (repeatMode_) {
    case RepeatMode::None: setPlaybackOrder(RepeatMode::One, shuffleEnabled_); break;
    case RepeatMode::One: setPlaybackOrder(RepeatMode::All, shuffleEnabled_); break;
    case RepeatMode::All: setPlaybackOrder(RepeatMode::None, shuffleEnabled_); break;
    }
}

void PlaylistController::setLastSort(PlaylistSort sort)
{
    if (lastSort_ == sort) return;
    lastSort_ = sort;
    emit sortPreferenceChanged();
    emit sortChanged();
}

void PlaylistController::sortItems(PlaylistSort sort)
{
    if (!model_.rowCount()) return;
    cancelRelatedScan();
    cancelSort();
    setLastSort(sort);
    if (!sort.needsFileInfo()) {
        applySort(sort);
        return;
    }
    sortJob_.emplace().sort = sort;
    auto &ids = sortJob_->ids;
    ids.reserve(model_.rowCount());
    for (int row = 0; row < model_.rowCount(); ++row) ids.append(model_.idAt(row));
    if (!verifySortVersions(true)) readSortItem();
}

void PlaylistController::readSortItem()
{
    auto &job = *sortJob_;
    const int count = int(job.ids.size());
    while (!job.needsRefresh.isEmpty() && job.done < count && !job.needsRefresh.contains(job.ids[job.done])) ++job.done;
    if (job.done == count) {
        verifySortVersions();
        return;
    }
    const bool readMedia = job.sort.needsMedia();
    const auto *item = model_.item(job.ids[job.done]);
    Q_ASSERT(item);
    const auto cached = item->metadata.state == PlaylistMetadata::State::Unrequested
        ? std::nullopt : item->file;
    const auto request = probe_.read(item->path, readMedia, cached);
    sortJob_->probeRequest = request;
    model_.setReadingMetadata(readMedia ? item->id : 0);
    if (sortJob_ && sortJob_->probeRequest == request) emit sortProgress(sortJob_->done, count, false);
}

void PlaylistController::sortItemRead(quint64 request, const QString &path, const MetadataProbe::Result &result)
{
    if (!sortJob_ || sortJob_->probeRequest != request) return;
    if (result.failedToStart) {
        cancelSort();
        emit message(tr("Could not start reading sort information. Kept the current order."));
        return;
    }
    const auto &job = *sortJob_;
    const int count = int(job.ids.size());
    const auto id = job.ids[job.done];
    const auto *item = model_.item(id);
    if (!item || item->path != path) {
        cancelSort();
        return;
    }
    const auto sort = job.sort;
    auto media = result.media;
    if (sort.needsMedia() && !result.file) {
        media.emplace().state = PlaylistMetadata::State::Unknown;
    }
    model_.setMetadata(id, result.file.value_or(PlaylistFileInfo{}), media);
    if (!sortJob_ || sortJob_->probeRequest != request) return;
    ++sortJob_->done;
    readSortItem();
}

bool PlaylistController::verifySortVersions(bool cached)
{
    const bool needsMedia = sortJob_->sort.needsMedia();
    QVector<MetadataProbe::Check> files;
    files.reserve(sortJob_->ids.size());
    for (const auto id : sortJob_->ids) {
        const auto *item = model_.item(id);
        if (cached && (!item->file || !item->file->versioned()
            || (needsMedia && item->metadata.state == PlaylistMetadata::State::Unrequested))) return false;
        files.append({item->path, item->file});
    }
    // Batch the filesystem checks before comparing values collected across a long read pass.
    const auto request = probe_.checkVersions(files);
    sortJob_->probeRequest = request;
    sortJob_->checkingCache = cached;
    model_.setReadingMetadata(0);
    if (sortJob_ && sortJob_->probeRequest == request) emit sortProgress(cached ? 0 : int(files.size()), int(files.size()), true);
    return true;
}

void PlaylistController::sortVersionsChecked(quint64 request, const QVector<int> &changed, bool verified)
{
    if (!sortJob_ || sortJob_->probeRequest != request) return;
    if (!verified) {
        cancelSort();
        emit message(tr("Could not verify sort information. Kept the current order."));
        return;
    }
    if (sortJob_->checkingCache && !changed.isEmpty()) {
        sortJob_->checkingCache = false;
        for (const int index : changed) sortJob_->needsRefresh.insert(sortJob_->ids[index]);
        readSortItem();
        return;
    }
    const auto sort = sortJob_->sort;
    for (const int index : changed) {
        const auto id = sortJob_->ids[index];
        // A read that already timed out keeps its Unknown state and can be retried next time.
        if (model_.item(id)->file.value_or(PlaylistFileInfo{}).bytes >= 0) model_.setMetadata(id, {});
        if (!sortJob_ || sortJob_->probeRequest != request) return;
    }
    cancelSort();
    applySort(sort);
}

void PlaylistController::cancelSort()
{
    if (!sortJob_) return;
    sortJob_.reset();
    probe_.cancel();
    model_.setReadingMetadata(0);
    emit sortProgress(0, 0, false);
}

void PlaylistController::applySort(PlaylistSort sort)
{
    model_.sortItems(sort);
    appliedSort_ = sort;
    emit sortChanged();
    emit changed();
}

void PlaylistController::manualOrder()
{
    cancelRelatedScan();
    cancelSort();
    if (appliedSort_) {
        appliedSort_.reset();
        emit sortChanged();
    }
}

void PlaylistController::reverseItems()
{
    manualOrder();
    model_.reverseItems();
    emit changed();
}

void PlaylistController::shuffleItems()
{
    manualOrder();
    model_.shuffleItems(reorderRandom_);
    emit changed();
}

void PlaylistController::setCompletionHandler(CompletionHandler handler)
{
    completionHandler_ = std::move(handler);
}

void PlaylistController::resetShuffle()
{
    history_.clear();
    historyPosition_ = -1;
    pendingHistoryEntry_ = false;
    bag_.clear();
    if (!shuffleEnabled_) return;
    refillBag();
    if (const auto current = model_.currentId()) {
        if (player_.itemId() == current && player_.state() == Player::State::Error) bag_.removeAll(current);
        else pendingHistoryEntry_ = rememberRandomItem(current) && player_.state() == Player::State::Loading;
    }
}

void PlaylistController::refillBag(const QSet<quint64> *excluded)
{
    bag_.clear();
    for (int row = 0; row < model_.rowCount(); ++row) {
        const auto id = model_.idAt(row);
        if (!excluded || !excluded->contains(id)) bag_.append(id);
    }
}

quint64 PlaylistController::nextId(const QSet<quint64> *excluded)
{
    const auto current = model_.currentId();
    if (excluded && repeatMode_ == RepeatMode::One && current)
        return excluded->contains(current) ? 0 : current;

    if (shuffleEnabled_) {
        if (excluded) bag_.removeIf([&](quint64 id) { return excluded->contains(id); });
        for (auto index = historyPosition_ + 1; index < history_.size(); ++index) {
            const auto id = history_[index];
            if (excluded && excluded->contains(id)) continue;
            historyPosition_ = index;
            bag_.removeAll(id);
            return id;
        }
        int currentIndex = -1;
        if (bag_.isEmpty()) {
            if (repeatMode_ != RepeatMode::All) return 0;
            refillBag(excluded);
            if (bag_.isEmpty()) return 0;
            if (bag_.size() > 1) currentIndex = int(bag_.indexOf(current));
        }
        const int choices = int(bag_.size()) - (currentIndex >= 0 ? 1 : 0);
        int selected = random_.bounded(choices);
        if (currentIndex >= 0 && selected >= currentIndex) ++selected;
        return bag_.takeAt(selected);
    }

    const int count = model_.rowCount();
    int row = model_.rowOf(current) + 1;
    for (int checked = 0; checked < count; ++checked, ++row) {
        if (row == count) {
            if (repeatMode_ != RepeatMode::All) break;
            row = 0;
        }
        const auto id = model_.idAt(row);
        if (!excluded || !excluded->contains(id)) return id;
    }
    return 0;
}

bool PlaylistController::canPrevious() const
{
    if (shuffleEnabled_) return previousRandomPosition() >= 0;
    return model_.rowCount() > 0 && (model_.rowOf(model_.currentId()) > 0 || repeatMode_ == RepeatMode::All);
}

int PlaylistController::previousRandomPosition() const
{
    if (historyPosition_ < 0) return -1;
    const auto current = model_.currentId();
    // A failed new selection leaves the cursor at the last opened item.
    return current && current != history_[historyPosition_] ? historyPosition_ : historyPosition_ - 1;
}

bool PlaylistController::canNext() const
{
    if (model_.rowCount() == 0) return false;
    if (repeatMode_ == RepeatMode::All) return true;
    if (shuffleEnabled_) return historyPosition_ + 1 < history_.size() || !bag_.isEmpty();
    return model_.rowOf(model_.currentId()) + 1 < model_.rowCount();
}

bool PlaylistController::rememberRandomItem(quint64 id)
{
    while (history_.size() > historyPosition_ + 1) history_.removeLast();
    bag_.removeAll(id);
    if (history_.value(historyPosition_) == id) return false;
    history_.append(id);
    if (history_.size() > shuffleHistoryLimit) history_.removeFirst();
    historyPosition_ = history_.size() - 1;
    return true;
}

void PlaylistController::resetAdvance()
{
    attemptsRemaining_ = 0;
    failed_.clear();
    skippedFailure_ = false;
}

void PlaylistController::start(quint64 id, bool automatic, bool record)
{
    const auto *item = model_.item(id); if (!item) return;
    const QString path = item->path;
    const auto subtitles = item->subtitles;
    const auto previousSize = item->playbackVideoSize;
    if (!automatic) resetAdvance();
    pendingHistoryEntry_ = shuffleEnabled_ && record && rememberRandomItem(id);
    const auto before = model_.currentId();
    if (before != id) model_.setStatus(before, {});
    model_.setCurrent(id); emit selectItem(id);
    player_.openFile(path, id, subtitles, automatic, previousSize); emit changed();
}
void PlaylistController::play(quint64 id) { start(id, false); }
void PlaylistController::replay()
{
    const auto current = model_.currentId();
    if (current) start(current, false, current != history_.value(historyPosition_));
    else play(model_.idAt(0));
}
void PlaylistController::next()
{
    if (const auto target = nextId()) start(target, false, target != history_.value(historyPosition_));
}

void PlaylistController::advanceAutomatically()
{
    const auto target = attemptsRemaining_ > 0 && model_.rowCount() > failed_.size() ? nextId(&failed_) : 0;
    if (!target) {
        const bool hadFailure = skippedFailure_;
        resetAdvance();
        emit message(hadFailure ? tr("No playable items left. Automatic playback stopped.") : tr("End of playlist"));
        emit changed();
        return;
    }
    --attemptsRemaining_;
    start(target, true, target != history_.value(historyPosition_));
}

void PlaylistController::previous()
{
    quint64 id = 0;
    if (shuffleEnabled_) {
        if (const int previous = previousRandomPosition(); previous >= 0) {
            historyPosition_ = previous;
            id = history_[previous];
            bag_.removeAll(id);
        }
    } else {
        int row = model_.rowOf(model_.currentId()) - 1;
        if (row < 0 && repeatMode_ == RepeatMode::All) row = model_.rowCount() - 1;
        id = model_.idAt(row);
    }
    if (id) start(id, false, false);
}

void PlaylistController::advanceAfterCompletion(const Player::PlaybackIdentity &playback)
{
    if (!player_.ownsCompletion(playback) || !playback.itemId || playback.itemId != model_.currentId() || player_.loopActive()) return;
    if (relatedScanner_.busy()) {
        pendingRelatedEnd_ = playback;
        return;
    }
    resetAdvance();
    attemptsRemaining_ = model_.rowCount();
    scheduleAdvance(playback, Player::State::Ended);
}

void PlaylistController::scheduleAdvance(Player::PlaybackIdentity playback, Player::State state)
{
    // A stop or replacement can invalidate the item before the queued advance runs.
    QTimer::singleShot(0, this, [this, playback, state] {
        if (playback.itemId != model_.currentId() || player_.state() != state) return;
        if (state == Player::State::Ended ? !player_.ownsCompletion(playback) : playback != player_.playbackIdentity()) return;
        if (state == Player::State::Error && repeatMode_ == RepeatMode::One) {
            resetAdvance();
            emit message(tr("Could not play the current item. Repeat One stopped."));
            return;
        }
        advanceAutomatically();
    });
}

void PlaylistController::session(quint64 generation, quint64 id, Player::State state, const QString &error)
{
    if (!id || id != model_.currentId() || generation != player_.generation()) return;
    const auto playback = player_.playbackIdentity();
    QString status;
    switch (state) {
    case Player::State::Loading: status = tr("Opening"); break;
    case Player::State::Loaded:
        status = tr("Playing");
        pendingHistoryEntry_ = false;
        if (!player_.lastLoadWasRecovery() && skippedFailure_) emit message(tr("Skipped an unplayable file"));
        resetAdvance();
        break;
    case Player::State::Idle:
        status = tr("Stopped");
        pendingHistoryEntry_ = false;
        resetAdvance();
        break;
    case Player::State::Ended:
        status = tr("Finished");
        pendingHistoryEntry_ = false;
        break;
    case Player::State::Error:
        status = tr("Failed to open");
        if (std::exchange(pendingHistoryEntry_, false) && history_.value(historyPosition_) == id) {
            history_.removeAt(historyPosition_);
            --historyPosition_;
        }
        break;
    }
    if (state == Player::State::Error && !player_.lastLoadWasRecovery() && player_.automaticOpen()
        && !failed_.contains(id) && player_.state() == state) {
        failed_.insert(id);
        skippedFailure_ = true;
        scheduleAdvance(playback, state);
    }
    model_.setStatus(id, status, error);
    emit changed();
}
void PlaylistController::remove(const QList<quint64> &ids)
{
    const int currentRow = model_.rowOf(model_.currentId()); const bool current = ids.contains(model_.currentId());
    if (current) { resetAdvance(); player_.stop(true); }
    const QSet<quint64> removed(ids.cbegin(), ids.cend());
    bag_.removeIf([&](quint64 id) { return removed.contains(id); });
    for (int index = int(history_.size()) - 1; index >= 0; --index) {
        if (!removed.contains(history_[index])) continue;
        history_.removeAt(index);
        if (index <= historyPosition_) --historyPosition_;
    }
    failed_.subtract(removed);
    model_.remove(ids);
    if (current) emit selectItem(model_.idAt(qMin(currentRow, model_.rowCount() - 1)));
    emit changed();
}
void PlaylistController::clear()
{
    resetAdvance();
    player_.stop(true);
    model_.clear();
    resetShuffle();
    emit changed();
}
