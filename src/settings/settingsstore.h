#pragma once
#include "playlistsort.h"
#include "relatedvideomode.h"
#include "repeatmode.h"
#include "windowsizing.h"
#include <QFuture>
#include <QRect>
#include <QString>
#include <QVariantMap>
#include <functional>

enum class SettingsPage { SeekSteps, SkipPlayback, History, RelatedVideos, Framing, WindowSize, Capture, Languages, Shortcuts };

struct Preferences {
    static constexpr int minSeekStepSeconds = 1, maxSeekStepSeconds = 3600;
    static constexpr int maxSkipSeconds = 86400;

    QString captureDirectory, audioLanguages, subtitleLanguages;
    bool recordHistory = false;
    int resumePolicy = 0; // Ask, always resume, start over.
    double subtitleScale = 1, volume = 100;
    bool muted = false, standardMode = false;
    double speed = 1;
    bool pitchCorrection = true, subtitleVisible = true;
    double audioDelay = 0, subtitleDelay = 0;
    int seekSmallSeconds = 5, seekMediumSeconds = 30, seekLargeSeconds = 60;
    bool skipEnabled = false, introEnabled = false, outroEnabled = false;
    int introSeconds = 0, outroSeconds = 0;
    RepeatMode repeatMode = RepeatMode::None;
    bool shuffleEnabled = false;
    RelatedVideoMode relatedVideoMode = RelatedVideoMode::SimilarNames;
    SortField sortField = SortField::FileName;
    SortDirection sortDirection = SortDirection::Ascending;
    int userRotationDeg = 0;
    bool autoRotateLandscape = false;
    bool resetViewOnOpen = false;
    WindowSizePolicy sizePolicy = WindowSizePolicy::LastGeometry;
    double lastVideoScale = 1;
    QRect mainGeometry, playlistGeometry;
    bool maximized = false, alwaysOnTop = false, detached = false, playlistVisible = false;
    int dockWidth = 320;
    SettingsPage settingsPage = SettingsPage::SeekSteps;
    QVariantMap shortcuts;

    bool operator==(const Preferences &) const = default;
};

class SettingsStore
{
public:
    explicit SettingsStore(QString directory = {}, std::function<void()> beforeWrite = {});
    static void setApplicationIdentity();
    static Preferences defaults();
    static QRect visibleGeometry(QRect requested, const QList<QRect> &screens, QSize minimum);
    Preferences load();
    bool save(const Preferences &preferences);
    QFuture<QString> saveInBackground(const Preferences &preferences) const;
    bool finishSave(QString error);
    QString fileName() const { return directory_ + "/settings.ini"; }
    QString error() const { return error_; }
    bool needsWrite() const { return needsWrite_; }
private:
    QString write(const Preferences &preferences) const;
    QString directory_, error_;
    std::function<void()> beforeWrite_;
    bool needsWrite_ = false;
};
