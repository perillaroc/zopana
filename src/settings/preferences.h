#pragma once
#include "playlist/playlistsort.h"
#include "playlist/relatedvideomode.h"
#include "playlist/repeatmode.h"
#include <QSet>
#include <QRect>
#include <QString>
#include <QVariantMap>

enum class WindowSizePolicy { LastGeometry, VideoScale, FitWorkArea };
enum class TopmostMode { Off, Always, Playing, Fullscreen };
enum class UiLanguage { System, English, SimplifiedChinese };
enum class SettingsPage { SeekSteps, SkipPlayback, History, RelatedVideos, Framing, WindowSize, Capture, Languages, Shortcuts, InterfaceLanguage, Count };

struct WindowOpacity {
    static constexpr int minimum = 30;
    int percent = 100;
    int lastTranslucent = 70;

    WindowOpacity withPercent(int value) const
    {
        const int bounded = qBound(minimum, value, 100);
        return {bounded, bounded < 100 ? bounded : lastTranslucent};
    }
    WindowOpacity toggled() const { return withPercent(percent == 100 ? lastTranslucent : 100); }
    bool operator==(const WindowOpacity &) const = default;
};

struct Preferences {
    static Preferences defaults();
    static constexpr int minSeekStepSeconds = 1, maxSeekStepSeconds = 3600;
    static constexpr int maxSkipSeconds = 86400;

    UiLanguage uiLanguage = UiLanguage::System;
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
    WindowOpacity opacity;
    TopmostMode topmostMode = TopmostMode::Off;
    bool maximized = false, detached = false, playlistVisible = false;
    int dockWidth = 320;
    SettingsPage settingsPage = SettingsPage::SeekSteps;
    QVariantMap shortcuts;

    bool operator==(const Preferences &) const = default;
};

struct SettingsEdits {
    Preferences merge(const Preferences &current, const Preferences &draft) const;

    QSet<QString> shortcuts;
    bool uiLanguage = false;
    bool captureDirectory = false, audioLanguages = false, subtitleLanguages = false;
    bool recordHistory = false, resumePolicy = false;
    bool relatedVideoMode = false;
    bool seekSmallSeconds = false, seekMediumSeconds = false, seekLargeSeconds = false;
    bool skipEnabled = false, introEnabled = false, outroEnabled = false;
    bool introSeconds = false, outroSeconds = false;
    bool userRotationDeg = false, autoRotateLandscape = false, resetViewOnOpen = false;
    bool sizePolicy = false, lastVideoScale = false;
    bool resetAll = false;
};
