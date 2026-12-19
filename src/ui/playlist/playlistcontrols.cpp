#include "playlistcontrols.h"
#include "playlisthost.h"
#include "playlistpanel.h"
#include "playlist/folderscanner.h"
#include "playlist/mediafiles.h"
#include "playlist/playlistcontroller.h"
#include "ui/actions/playeractions.h"
#include "ui/window/videosurface.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QListView>
#include <QUrl>
#include <algorithm>
#include <utility>

namespace {
QString playlistFileFilter()
{
    return PlaylistControls::tr("Local playlists (*.m3u8)");
}
}

PlaylistControls::PlaylistControls(QWidget &window, PlayerActions &actions, PlaylistController &playlist,
                                   PlaylistPanel &panel, PlaylistHost &host, VideoSurface &surface, VideoWidget &video)
    : QObject(&window), window_(window), actions_(actions), playlist_(playlist), panel_(panel), host_(host),
      surface_(surface), video_(video), scanner_(new FolderScanner(this))
{
    scanner_->setObjectName("folderScanner");
    actions_.attachPlaylist(*host_.window(), *panel_.view());
    bindActions();
    bindScanner();
    updateActions();
}

void PlaylistControls::bindActions()
{
    const auto action = [this](PlayerActions::Id id) { return actions_.get(id); };
    connect(action(PlayerActions::Open), &QAction::triggered, this, [this] { openFiles(false); });
    connect(action(PlayerActions::Add), &QAction::triggered, this, [this] { openFiles(true); });
    connect(action(PlayerActions::OpenPlaylistFile), &QAction::triggered, this, [this] { openPlaylistFile(false); });
    connect(action(PlayerActions::AppendPlaylistFile), &QAction::triggered, this, [this] { openPlaylistFile(true); });
    connect(action(PlayerActions::ExportPlaylistFile), &QAction::triggered, this, &PlaylistControls::exportPlaylistFile);
    connect(action(PlayerActions::AddFolder), &QAction::triggered, this, &PlaylistControls::addFolder);
    connect(action(PlayerActions::CancelScan), &QAction::triggered, scanner_, &FolderScanner::cancel);
    connect(action(PlayerActions::Previous), &QAction::triggered, &playlist_, &PlaylistController::previous);
    connect(action(PlayerActions::Next), &QAction::triggered, &playlist_, &PlaylistController::next);
    connect(action(PlayerActions::Playlist), &QAction::triggered, &host_, &PlaylistHost::toggle);
    connect(action(PlayerActions::PlaylistMode), &QAction::triggered, this,
            [this] { host_.setDetached(!host_.detached()); });
    connect(action(PlayerActions::ClosePlaylist), &QAction::triggered, this, [this] { host_.setVisible(false); });
    connect(action(PlayerActions::QueuePlay), &QAction::triggered, this, [this] { playlist_.play(panel_.selectedId()); });
    connect(action(PlayerActions::QueueRemove), &QAction::triggered, this,
            [this] { playlist_.remove(panel_.selectedIds()); });
    connect(action(PlayerActions::QueueUp), &QAction::triggered, this,
            [this] { playlist_.model().moveSelected(panel_.selectedIds(), -1); });
    connect(action(PlayerActions::QueueDown), &QAction::triggered, this,
            [this] { playlist_.model().moveSelected(panel_.selectedIds(), 1); });
    connect(action(PlayerActions::QueueClear), &QAction::triggered, &playlist_, &PlaylistController::clear);
    const auto repeatText = [this] {
        return tr("Repeat mode: %1").arg(actions_.repeatModeAction(playlist_.repeatMode())->text());
    };
    for (auto mode : {RepeatMode::None, RepeatMode::One, RepeatMode::All}) {
        connect(actions_.repeatModeAction(mode), &QAction::triggered, this, [this, mode, repeatText] {
            playlist_.setPlaybackOrder(mode, playlist_.shuffleEnabled());
            surface_.showOsd("repeat", repeatText());
        });
    }
    connect(action(PlayerActions::RepeatCycle), &QAction::triggered, this, [this, repeatText] {
        playlist_.cycleRepeatMode();
        surface_.showOsd("repeat", repeatText());
    });
    auto *shuffle = action(PlayerActions::ShuffleToggle);
    connect(shuffle, &QAction::triggered, this, [this, shuffle](bool checked) {
        playlist_.setPlaybackOrder(playlist_.repeatMode(), checked);
        surface_.showOsd("shuffle", shuffle->iconText());
    });
    connect(action(PlayerActions::OrderRandom), &QAction::triggered, this, [this, repeatText, shuffle] {
        playlist_.setPlaybackOrder(RepeatMode::All, true);
        surface_.showOsd("repeat", QStringLiteral("%1 · %2").arg(repeatText(), shuffle->iconText()));
    });
    connect(&actions_, &PlayerActions::playlistSortRequested, &playlist_, &PlaylistController::sortItems);
    connect(action(PlayerActions::SortAgain), &QAction::triggered, this,
            [this] { playlist_.sortItems(playlist_.lastSort()); });
    connect(action(PlayerActions::ReverseQueue), &QAction::triggered, &playlist_, &PlaylistController::reverseItems);
    connect(action(PlayerActions::ShuffleQueue), &QAction::triggered, &playlist_, &PlaylistController::shuffleItems);
    connect(action(PlayerActions::CancelSort), &QAction::triggered, &playlist_, &PlaylistController::cancelSort);
    connect(&playlist_, &PlaylistController::sortChanged, this, [this] {
        actions_.setPlaylistSortState(playlist_.lastSort(), playlist_.model().rowCount());
        panel_.setSortOrder(playlist_.appliedSort());
    });
    connect(&playlist_, &PlaylistController::sortProgress, &panel_, &PlaylistPanel::setSortProgress);
    connect(&playlist_, &PlaylistController::sortProgress, this,
            [this](int, int total) { actions_.get(PlayerActions::CancelSort)->setEnabled(total > 0); });
    connect(&playlist_, &PlaylistController::changed, this, &PlaylistControls::updateActions);
    connect(&playlist_, &PlaylistController::selectItem, &panel_, &PlaylistPanel::select);
    connect(&playlist_, &PlaylistController::message, this,
            [this](const QString &text) { surface_.showOsd("queue", text, 3000); });
    connect(&panel_, &PlaylistPanel::selectionChanged, this, &PlaylistControls::updateActions);
    connect(&panel_, &PlaylistPanel::playItem, &playlist_, &PlaylistController::play);
    connect(&panel_, &PlaylistPanel::filesDropped, this,
            [this](const QList<QUrl> &urls, int row) { ingestUrls(urls, false, row); });
    connect(&host_, &PlaylistHost::changed, this, &PlaylistControls::updateActions);
}

void PlaylistControls::bindScanner()
{
    connect(&playlist_.model(), &QAbstractItemModel::modelAboutToBeReset, scanner_, &FolderScanner::cancel);
    connect(scanner_, &FolderScanner::busyChanged, &panel_, &PlaylistPanel::setScanning);
    connect(scanner_, &FolderScanner::busyChanged, this,
            [this](bool busy) { actions_.get(PlayerActions::CancelScan)->setEnabled(busy); });
    connect(scanner_, &FolderScanner::canceled, this, [this] {
        folderDrop_.reset();
        surface_.showOsd("queue", tr("Folder scan canceled"));
    });
    connect(scanner_, &FolderScanner::completed, this, [this](const QStringList &paths, int ignored) {
        if (const auto drop = std::exchange(folderDrop_, std::nullopt)) {
            if (paths.isEmpty()) {
                surface_.showOsd("drop", tr("No videos to import in this folder."), 3000);
                return;
            }
            if (!playlist_.addFiles(paths, drop->replace, playlist_.model().rowOf(drop->beforeId)).isEmpty()) {
                host_.setVisible(true, false);
                if (QApplication::activeWindow() == &window_) video_.setFocus();
            }
            return;
        }
        if (!paths.isEmpty()) {
            playlist_.addFiles(paths, false);
            host_.setVisible(true, false);
        }
        surface_.showOsd("queue",
                         tr("Media files found: %1. Other or unreadable files skipped: %2.").arg(paths.size()).arg(ignored),
                         3000);
    });
    actions_.get(PlayerActions::CancelScan)->setEnabled(false);
}

void PlaylistControls::updateActions()
{
    const auto selected = panel_.selectedIds();
    const auto &model = playlist_.model();
    actions_.get(PlayerActions::Previous)->setEnabled(playlist_.canPrevious());
    actions_.get(PlayerActions::Next)->setEnabled(playlist_.canNext());
    actions_.setPlaybackOrderState(playlist_.repeatMode(), playlist_.shuffleEnabled());
    actions_.setPlaylistSortState(playlist_.lastSort(), model.rowCount());
    actions_.get(PlayerActions::QueuePlay)->setEnabled(!selected.isEmpty());
    actions_.get(PlayerActions::QueueRemove)->setEnabled(!selected.isEmpty());
    actions_.get(PlayerActions::QueueClear)->setEnabled(model.rowCount() > 0);
    actions_.get(PlayerActions::ExportPlaylistFile)->setEnabled(model.rowCount() > 0);
    bool up = false, down = false;
    if (!panel_.filtered()) {
        for (auto id : selected) {
            const int row = model.rowOf(id);
            up |= row > 0 && !selected.contains(model.idAt(row - 1));
            down |= row + 1 < model.rowCount() && !selected.contains(model.idAt(row + 1));
        }
    }
    actions_.get(PlayerActions::QueueUp)->setEnabled(up);
    actions_.get(PlayerActions::QueueDown)->setEnabled(down);
    actions_.get(PlayerActions::Playlist)->setChecked(host_.visible());
    actions_.get(PlayerActions::ClosePlaylist)->setEnabled(host_.visible());
    auto *mode = actions_.get(PlayerActions::PlaylistMode);
    const bool detached = host_.detached();
    mode->setText(detached ? tr("Dock to Main Window") : tr("Detach Playlist"));
    mode->setProperty("iconName", detached ? "panel-right-open" : "panel-right-close");
    actions_.refreshIcons();
}

QWidget *PlaylistControls::dialogOwner() const
{
    if (auto *active = QApplication::activeWindow()) return active;
    return &window_;
}

void PlaylistControls::openFiles(bool append)
{
    auto *owner = dialogOwner();
    const auto filter =
        tr("Media files (*.%1);;All files (*)").arg(MediaFiles::mediaExtensions().join(QStringLiteral(" *.")));
    const QStringList paths = QFileDialog::getOpenFileNames(
        owner, append ? tr("Add Media Files") : tr("Open Local Media"), {}, filter);
    if (paths.isEmpty()) return;
    ingestPaths(paths, !append);
    if (owner == &window_) video_.setFocus();
}

void PlaylistControls::openPlaylistFile(bool append)
{
    auto *owner = dialogOwner();
    const auto path = QFileDialog::getOpenFileName(owner, append ? tr("Append Playlist") : tr("Open Playlist"),
                                                   {}, playlistFileFilter());
    if (!path.isEmpty() && !playlist_.importPlaylist(path, !append).isEmpty()) host_.setVisible(true, false);
}

void PlaylistControls::exportPlaylistFile()
{
    auto *owner = dialogOwner();
    QFileDialog dialog(owner, tr("Export Playlist"), {}, playlistFileFilter());
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("m3u8");
    if (dialog.exec() != QDialog::Accepted) return;
    const auto path = dialog.selectedFiles().value(0);
    if (QFileInfo(path).suffix().compare(QStringLiteral("m3u8"), Qt::CaseInsensitive) != 0) {
        surface_.showOsd("queue", tr("Use the .m3u8 extension for playlists."), 3000);
        return;
    }
    playlist_.exportPlaylist(path);
}

void PlaylistControls::addFolder()
{
    auto *owner = dialogOwner();
    const QString folder = QFileDialog::getExistingDirectory(owner, tr("Add Folder (Excluding Subfolders)"));
    if (!folder.isEmpty()) {
        host_.setVisible(true, false);
        scanner_->start(folder);
    }
}

void PlaylistControls::ingestUrls(const QList<QUrl> &urls, bool replace, int row)
{
    QStringList paths;
    for (const auto &url : urls) {
        if (url.isLocalFile()) paths.append(url.toLocalFile());
    }
    const auto ignored = urls.size() - paths.size();
    if (ignored) surface_.showOsd("drop", tr("Skipped %n non-local path(s).", nullptr, int(ignored)), 3000);
    if (std::ranges::any_of(paths, [](const QString &path) { return QFileInfo(path).isDir(); })) {
        scanner_->startDrop(paths);
        folderDrop_ = FolderDrop{replace, playlist_.model().idAt(row)};
        return;
    }
    ingestPaths(paths, replace, row);
}

void PlaylistControls::ingestPaths(const QStringList &paths, bool replace, int row)
{
    if (paths.isEmpty()) return;
    const auto added = replace ? playlist_.openFiles(paths, relatedVideoMode_) : playlist_.addFiles(paths, false, row);
    if (added.isEmpty()) return;
    if (added.size() > 1 || !replace) host_.setVisible(true, false);
    if (QApplication::activeWindow() == &window_) video_.setFocus();
}

void PlaylistControls::setRelatedVideoMode(RelatedVideoMode mode)
{
    if (relatedVideoMode_ == mode) return;
    relatedVideoMode_ = mode;
    playlist_.cancelRelatedScan();
}

void PlaylistControls::playSelectionOrFirst()
{
    const auto selected = panel_.selectedId();
    playlist_.play(selected ? selected : playlist_.model().idAt(0));
}

void PlaylistControls::shutdown()
{
    scanner_->cancel();
    playlist_.cancelRelatedScan();
    playlist_.cancelSort();
    host_.shutdown();
}
