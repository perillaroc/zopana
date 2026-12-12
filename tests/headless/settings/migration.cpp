#include "checks.h"
#include "settingsini.h"

void runChecks(const QDir &output)
{
    SettingsStore store(output.filePath("legacy"));
    setKeys(store, {{"schemaVersion",1}, {"audio/volume",35}, {"playback/speed",1.5}, {"tracks/audioDelay",.25},
        {"window/alwaysOnTop",true}, {"history/resumePolicy","1.5"}, {"playlist/dockWidth","360.25"},
        {"playlist/order","random"}, {"future/value",QStringList{"one","two"}},
        {"shortcuts/play.toggle",QStringList{"Ctrl+P"}}, {"shortcuts/play.stop",QStringList{}},
        {"shortcuts/future/nested",QRect(1,2,3,4)}});
    auto prefs = store.load();
    check(store.needsWrite() && schema(store) == 1 && prefs.volume == 35 && prefs.speed == 1.5
        && prefs.audioDelay == .25 && prefs.topmostMode == TopmostMode::Always, "schema 1 is read without premature writes");
    check(prefs.seekSmallSeconds == 5 && prefs.seekMediumSeconds == 30 && prefs.seekLargeSeconds == 60
        && prefs.repeatMode == RepeatMode::None && !prefs.shuffleEnabled && prefs.resumePolicy == 0 && prefs.dockWidth == 320
        && prefs.settingsPage == SettingsPage::SeekSteps && prefs.relatedVideoMode == RelatedVideoMode::SimilarNames,
        "missing new fields and fractional integers fall back to defaults");
    check(store.save(prefs) && !store.needsWrite() && schema(store) == 2, "first successful save migrates schema 1 to 2");

    setKeys(store, {{"window/topmostMode", "unrecognized"}});
    check(store.load().topmostMode == TopmostMode::Always, "invalid topmost mode falls back to the legacy flag");
    for (const auto mode : {TopmostMode::Off, TopmostMode::Always, TopmostMode::Playing, TopmostMode::Fullscreen}) {
        prefs.topmostMode = mode;
        check(store.save(prefs) && store.load().topmostMode == mode, "topmost mode round-trips");
        const QSettings ini(store.fileName(), QSettings::IniFormat);
        check(ini.value("window/alwaysOnTop").toBool() == (mode == TopmostMode::Always),
              "older versions only pin unconditional mode");
    }

    prefs.seekSmallSeconds = 7;
    prefs.seekMediumSeconds = 3600;
    prefs.seekLargeSeconds = 1;
    prefs.skipEnabled = prefs.introEnabled = prefs.outroEnabled = true;
    prefs.introSeconds = 10;
    prefs.outroSeconds = 86400;
    prefs.repeatMode = RepeatMode::All;
    prefs.shuffleEnabled = true;
    prefs.sortField = SortField::Duration;
    prefs.sortDirection = SortDirection::Descending;
    prefs.relatedVideoMode = RelatedVideoMode::Off;
    prefs.userRotationDeg = 270;
    prefs.resetViewOnOpen = true;
    prefs.sizePolicy = WindowSizePolicy::VideoScale;
    prefs.lastVideoScale = 1.5;
    prefs.settingsPage = SettingsPage::Framing;
    check(store.save(prefs), "save new fields and valid limits");
    auto reloaded = store.load();
    reloaded.shortcuts.clear();
    prefs.shortcuts.clear();
    check(reloaded == prefs, "new fields round-trip with typed values and valid limits");
    QSettings raw(store.fileName(), QSettings::IniFormat);
    check(raw.value("playlist/order").toString() == "random" && raw.value("future/value").toStringList() == QStringList{"one","two"}
        && raw.value("shortcuts/future/nested").toRect() == QRect(1,2,3,4)
        && raw.value("shortcuts/play.toggle").toStringList() == QStringList{"Ctrl+P"}
        && raw.contains("shortcuts/play.stop") && raw.value("shortcuts/play.stop").toStringList().isEmpty(),
        "rewrite preserves unknown groups, nested shortcut data and an explicit unbound shortcut");

    SettingsStore future(output.filePath("future"));
    setKeys(future, {{"schemaVersion",qlonglong{3000000000}}, {"playback/seekSmallSeconds","NaN"}, {"playback/seekMediumSeconds","3601"},
        {"playback/seekLargeSeconds","2.5"}, {"playback/speed","Inf"}, {"playback/pitchCorrection","maybe"},
        {"skip/enabled","True"}, {"skip/introSeconds",-1}, {"skip/outroSeconds",86401},
        {"playback/repeatMode","other"}, {"playback/shuffleEnabled","enabled"}, {"playlist/sortField","customField"},
        {"playlist/sortDirection","sideways"}, {"playlist/relatedVideoMode","unrecognized"}, {"video/userRotationDeg",45},
        {"window/sizePolicy","unrecognized"}, {"window/lastVideoScale",.75}, {"settings/lastPage","unknown"},
        {"tracks/audioDelay",3601}, {"tracks/subtitleDelay",-3600}, {"future/extra","keep"}});
    auto expected = Preferences::defaults();
    expected.skipEnabled = true;
    expected.subtitleDelay = -3600;
    const auto valid = future.load();
    check(!future.needsWrite() && valid == expected, "future INI uses defaults for invalid enum, flag, range and numeric fields");
    check(future.save(valid) && schema(future) == 3000000000LL
        && QSettings(future.fileName(), QSettings::IniFormat).value("future/extra").toString() == "keep",
        "future schema version and unknown key survive explicit save");
}
