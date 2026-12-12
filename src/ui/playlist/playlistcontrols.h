#pragma once

#include "playlist/relatedvideomode.h"

#include <QObject>
#include <QStringList>
#include <optional>

class FolderScanner;
class PlayerActions;
class PlaylistController;
class PlaylistHost;
class PlaylistPanel;
class VideoSurface;
class VideoWidget;
class QUrl;
class QWidget;

class PlaylistControls final : public QObject
{
    Q_OBJECT
public:
    PlaylistControls(QWidget &window, PlayerActions &actions, PlaylistController &playlist, PlaylistPanel &panel,
                     PlaylistHost &host, VideoSurface &surface, VideoWidget &video);
    void ingestPaths(const QStringList &paths, bool replace, int row = -1);
    void ingestUrls(const QList<QUrl> &urls, bool replace, int row = -1);
    void playSelectionOrFirst();
    RelatedVideoMode relatedVideoMode() const { return relatedVideoMode_; }
    void setRelatedVideoMode(RelatedVideoMode mode);
    void shutdown();

private:
    void bindActions();
    void bindScanner();
    void updateActions();
    QWidget *dialogOwner() const;
    void openFiles(bool append);
    void openPlaylistFile(bool append);
    void exportPlaylistFile();
    void addFolder();

    QWidget &window_;
    PlayerActions &actions_;
    PlaylistController &playlist_;
    PlaylistPanel &panel_;
    PlaylistHost &host_;
    VideoSurface &surface_;
    VideoWidget &video_;
    FolderScanner *scanner_;
    struct FolderDrop { bool replace; quint64 beforeId; };
    std::optional<FolderDrop> folderDrop_;
    RelatedVideoMode relatedVideoMode_ = RelatedVideoMode::SimilarNames;
};
