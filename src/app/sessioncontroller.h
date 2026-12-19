#pragma once

#include "playbacksession.h"
#include "playback/player.h"
#include "settings/historystore.h"
#include "settings/settingsstore.h"
#include "ui/mainwindow.h"

#include <QFutureWatcher>
#include <QObject>
#include <QPointer>
#include <QTimer>

class SettingsDialog;

class SessionController final : public QObject
{
    Q_OBJECT
public:
    SessionController(Player &player, MainWindow &window, SettingsStore &settings, HistoryStore &history,
                      Preferences preferences, UiLanguage activeLanguage);
    ~SessionController() override;
    const Preferences &preferences() const { return preferences_; }
    bool applyPreferences(Preferences preferences);
    void clearHistory();
    void flushProgress() { playback_.flushProgress(); }
    void saveWindows();
    void showSettings();
    void ensureVisibleWindows();
    bool resumePending() const { return playback_.resumePending(); }
    void chooseResume(bool resume) { playback_.chooseResume(resume); }

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void bindActions();
    void watchPreferences();
    void restoreSession();
    void captureRuntime(Preferences &preferences) const;
    void scheduleSave();
    void saveDeferredSettings();
    void finishSettingsSave();
    void waitForSettingsSave();
    void recordSavedPreferences(const Preferences &preferences);
    void applySettings();
    void applyPlaybackSettings(const Preferences &preferences);
    bool commitPreferences(Preferences preferences, bool resetAll);
    void rebuildRecent();
    void updateSkipSettings();
    void showSettingsPage(SettingsPage page);
    void settingsError(const QString &message, bool runtimeChanged = false);

    Player &player_;
    MainWindow &window_;
    const MainWindow::SessionUi ui_;
    SettingsStore &settings_;
    HistoryStore &history_;
    const UiLanguage activeLanguage_;
    Preferences preferences_;
    Preferences savedPreferences_;
    std::optional<Preferences> writingPreferences_;
    QFutureWatcher<QString> settingsWriter_;
    PlaybackSession playback_;
    QTimer settingsTimer_, recentTimer_;
    bool restoring_ = true, settingsErrorReported_ = false;
    bool settingsNeedWrite_ = false;
    QPointer<SettingsDialog> settingsDialog_;
};
