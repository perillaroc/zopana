#include "preferences.h"

#include <QDir>
#include <QStandardPaths>

Preferences Preferences::defaults()
{
    Preferences preferences;
    preferences.captureDirectory = QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).filePath("zopana");
    return preferences;
}

Preferences SettingsEdits::merge(const Preferences &current, const Preferences &draft) const
{
    // The dialog may have stayed open while playback and window state changed.
    auto result = resetAll ? Preferences::defaults() : current;
    if (resetAll) {
        result.settingsPage = current.settingsPage;
        result.shortcuts = current.shortcuts;
    }
    if (captureDirectory) result.captureDirectory = draft.captureDirectory;
    if (uiLanguage) result.uiLanguage = draft.uiLanguage;
    if (audioLanguages) result.audioLanguages = draft.audioLanguages;
    if (subtitleLanguages) result.subtitleLanguages = draft.subtitleLanguages;
    if (recordHistory) result.recordHistory = draft.recordHistory;
    if (resumePolicy) result.resumePolicy = draft.resumePolicy;
    if (relatedVideoMode) result.relatedVideoMode = draft.relatedVideoMode;
    if (seekSmallSeconds) result.seekSmallSeconds = draft.seekSmallSeconds;
    if (seekMediumSeconds) result.seekMediumSeconds = draft.seekMediumSeconds;
    if (seekLargeSeconds) result.seekLargeSeconds = draft.seekLargeSeconds;
    if (skipEnabled) result.skipEnabled = draft.skipEnabled;
    if (introEnabled) result.introEnabled = draft.introEnabled;
    if (outroEnabled) result.outroEnabled = draft.outroEnabled;
    if (introSeconds) result.introSeconds = draft.introSeconds;
    if (outroSeconds) result.outroSeconds = draft.outroSeconds;
    if (userRotationDeg) result.userRotationDeg = draft.userRotationDeg;
    if (autoRotateLandscape) result.autoRotateLandscape = draft.autoRotateLandscape;
    if (resetViewOnOpen) result.resetViewOnOpen = draft.resetViewOnOpen;
    if (sizePolicy) result.sizePolicy = draft.sizePolicy;
    if (lastVideoScale) result.lastVideoScale = draft.lastVideoScale;
    for (const auto &id : shortcuts) {
        const auto binding = draft.shortcuts.constFind(id);
        if (binding == draft.shortcuts.cend()) result.shortcuts.remove(id);
        else result.shortcuts.insert(id, binding.value());
    }
    return result;
}
