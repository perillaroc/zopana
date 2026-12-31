#include "sessioncontroller.h"
#include "uilanguage.h"
#include "ui/dialogs/settingsdialog.h"
#include "playback/player.h"
#include "ui/mainwindow.h"
#include "ui/controls/mediacontrols.h"
#include "ui/actions/playeractions.h"
#include "playlist/playlistcontroller.h"
#include "ui/playlist/playlisthost.h"
#include "video/videowidget.h"
#include "ui/window/topmostcontroller.h"
#include "ui/window/videosurface.h"
#include "ui/window/windowsizing.h"
#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QFileInfo>
#include <QMenu>
#include <QScreen>
#include <utility>

SessionController::SessionController(Player &player, MainWindow &window, SettingsStore &settings, HistoryStore &history,
                                     Preferences preferences, UiLanguage activeLanguage)
    : QObject(&window), player_(player), window_(window), ui_(window.sessionUi()), settings_(settings), history_(history),
      activeLanguage_(activeLanguage), preferences_(std::move(preferences)), savedPreferences_(preferences_),
      playback_(player_, history_, preferences_, ui_.playlist, ui_.video, ui_.surface, ui_.controls)
{
    setObjectName("sessionController");
    bindActions();
    watchPreferences();
    restoreSession();
}

void SessionController::bindActions()
{
    using Id = PlayerActions::Id;
    ui_.actions.get(Id::Settings)->setEnabled(true);
    ui_.actions.get(Id::ClearHistory)->setEnabled(true);
    connect(ui_.actions.get(Id::Settings), &QAction::triggered, this, &SessionController::showSettings);
    connect(ui_.actions.get(Id::ClearHistory), &QAction::triggered, this, &SessionController::clearHistory);
    for (auto [id, page] : {std::pair{Id::SkipSettings, SettingsPage::SkipPlayback},
                            {Id::CaptureSettings, SettingsPage::Capture},
                            {Id::LanguageSettings, SettingsPage::Languages}}) {
        auto *action = ui_.actions.get(id);
        action->setEnabled(true);
        connect(action, &QAction::triggered, this, [this, page] { showSettingsPage(page); });
    }
    const auto connectSkipToggle = [this](Id id, bool Preferences::*field) {
        auto *action = ui_.actions.get(id);
        action->setEnabled(true);
        connect(action, &QAction::triggered, this, [this, action, field](bool enabled) {
            preferences_.*field = enabled;
            updateSkipSettings();
            settingsTimer_.start();
            const auto label = field == &Preferences::skipEnabled ? tr("Skip Intro and Outro") : action->text();
            ui_.surface.showToggleOsd(label, enabled);
        });
    };
    connectSkipToggle(Id::SkipToggle, &Preferences::skipEnabled);
    connectSkipToggle(Id::SkipIntro, &Preferences::introEnabled);
    connectSkipToggle(Id::SkipOutro, &Preferences::outroEnabled);
}

void SessionController::watchPreferences()
{
    recentTimer_.setSingleShot(true);
    connect(&recentTimer_, &QTimer::timeout, this, &SessionController::rebuildRecent);
    connect(&history_, &HistoryStore::changed, this, [this] { recentTimer_.start(0); });
    connect(&ui_.recent, &QMenu::aboutToShow, this, &SessionController::rebuildRecent);
    connect(&history_, &HistoryStore::error, this,
            [this](const QString &message) { ui_.surface.showOsd("storage", message, 5000); });
    settingsTimer_.setSingleShot(true);
    settingsTimer_.setInterval(700);
    connect(&settingsTimer_, &QTimer::timeout, this, &SessionController::saveDeferredSettings);
    connect(&settingsWriter_, &QFutureWatcher<QString>::finished, this, [this] {
        if (!writingPreferences_ || !settingsWriter_.isFinished()) return;
        const bool changed = preferences_ != *writingPreferences_;
        finishSettingsSave();
        if (changed && !settingsTimer_.isActive()) saveDeferredSettings();
    });
    window_.installEventFilter(this);
    ui_.host.window()->installEventFilter(this);
    connect(&ui_.host, &PlaylistHost::changed, this, &SessionController::scheduleSave);
    connect(&window_, &MainWindow::windowSizingChanged, this, &SessionController::scheduleSave);
    connect(&window_, &MainWindow::opacityChanged, this, &SessionController::scheduleSave);
    connect(&ui_.playlist, &PlaylistController::playbackOrderChanged, this, &SessionController::scheduleSave);
    connect(&ui_.playlist, &PlaylistController::sortPreferenceChanged, this, &SessionController::scheduleSave);
    connect(&ui_.topmost, &TopmostController::modeChanged, this, &SessionController::scheduleSave);
    connect(&player_, &Player::preferenceTargetChanged, this, &SessionController::scheduleSave);
    connect(&player_, &Player::volumeChanged, this, &SessionController::scheduleSave);
    connect(&player_, &Player::mutedChanged, this, &SessionController::scheduleSave);
    connect(ui_.actions.get(PlayerActions::StandardMode), &QAction::toggled, this, &SessionController::scheduleSave);
    connect(qApp, &QGuiApplication::screenRemoved, this,
            [this] { QTimer::singleShot(0, this, &SessionController::ensureVisibleWindows); });
}

void SessionController::restoreSession()
{
    settingsNeedWrite_ = settings_.needsWrite();
    applySettings();
    ui_.topmost.setMode(preferences_.topmostMode);
    window_.setOpacity(preferences_.opacity);
    if (preferences_.mainGeometry.isValid()) window_.setGeometry(preferences_.mainGeometry);
    if (preferences_.playlistGeometry.isValid()) ui_.host.window()->setGeometry(preferences_.playlistGeometry);
    ensureVisibleWindows();
    if (preferences_.maximized) window_.setWindowState(Qt::WindowMaximized);
    ui_.host.restore(preferences_.detached, preferences_.playlistVisible, preferences_.dockWidth);
    applyPlaybackSettings(preferences_);
    window_.setWindowSizing(preferences_.sizePolicy, preferences_.lastVideoScale);
    rebuildRecent();
    restoring_ = false;
    if (settingsNeedWrite_) settingsTimer_.start();
    const auto message = settings_.error().isEmpty() ? history_.loadError() : settings_.error();
    if (!message.isEmpty()) QTimer::singleShot(0, this, [this, message] { ui_.surface.showOsd("storage", message, 5000); });
}

SessionController::~SessionController()
{
    if (writingPreferences_) settingsWriter_.waitForFinished();
}

void SessionController::captureRuntime(Preferences &p) const
{
    if (!window_.isMinimized()) {
        p.maximized = window_.restoreMaximized();
        p.mainGeometry = window_.windowedGeometry();
    }
    auto *list = ui_.host.window();
    const auto normal = list->normalGeometry();
    p.playlistGeometry = list->isMinimized() || list->isMaximized() ? normal : list->geometry();
    p.detached = ui_.host.detached();
    p.playlistVisible = ui_.host.preferredVisible();
    p.dockWidth = ui_.host.dockWidth();
    p.topmostMode = ui_.topmost.mode();
    p.opacity = window_.opacity();
    p.volume = player_.volumeTarget();
    p.muted = player_.muteTarget();
    p.standardMode = ui_.actions.get(PlayerActions::StandardMode)->isChecked();
    p.subtitleScale = player_.propertyTarget("sub-scale").toDouble();
    p.speed = player_.propertyTarget("speed").toDouble();
    p.pitchCorrection = player_.propertyTarget("audio-pitch-correction").toBool();
    p.subtitleVisible = player_.propertyTarget("sub-visibility").toBool();
    p.audioDelay = player_.propertyTarget("audio-delay").toDouble();
    p.subtitleDelay = player_.propertyTarget("sub-delay").toDouble();
    p.userRotationDeg = player_.userVideoRotation();
    p.autoRotateLandscape = player_.autoRotateLandscape();
    p.sizePolicy = window_.sizePolicy();
    p.lastVideoScale = window_.lastVideoScale();
    p.repeatMode = ui_.playlist.repeatMode();
    p.shuffleEnabled = ui_.playlist.shuffleEnabled();
    p.sortField = ui_.playlist.lastSort().field;
    p.sortDirection = ui_.playlist.lastSort().direction;
}

void SessionController::applySettings()
{
    window_.setRelatedVideoMode(preferences_.relatedVideoMode);
    ui_.actions.setSeekSteps(preferences_.seekSmallSeconds, preferences_.seekMediumSeconds, preferences_.seekLargeSeconds);
    updateSkipSettings();
    ui_.media.setCaptureDirectory(preferences_.captureDirectory);
    player_.setTrackLanguages(preferences_.audioLanguages, preferences_.subtitleLanguages);
    ui_.video.setInputMode(preferences_.standardMode ? VideoWidget::InputMode::Standard : VideoWidget::InputMode::Feature);
    ui_.actions.get(preferences_.standardMode ? PlayerActions::StandardMode : PlayerActions::FeatureMode)->setChecked(true);
    const auto ignored = ui_.actions.applyBindings(preferences_.shortcuts);
    if (!ignored.isEmpty())
        QTimer::singleShot(0, this, [this] {
            ui_.surface.showOsd("settings",
                                tr("Valid custom shortcuts were kept. Invalid or conflicting bindings were adjusted. Review them in Settings."),
                                5000);
        });
}

void SessionController::applyPlaybackSettings(const Preferences &p)
{
    ui_.playlist.setPlaybackOrder(p.repeatMode, p.shuffleEnabled);
    ui_.playlist.cancelSort();
    ui_.playlist.setLastSort({p.sortField, p.sortDirection});
    player_.setAudioPreferences(p.volume, p.muted);
    player_.setMediaProperty("speed", p.speed);
    player_.setMediaProperty("audio-pitch-correction", p.pitchCorrection);
    player_.setMediaProperty("sub-visibility", p.subtitleVisible);
    player_.setMediaProperty("audio-delay", p.audioDelay);
    player_.setMediaProperty("sub-delay", p.subtitleDelay);
    player_.setMediaProperty("sub-scale", p.subtitleScale);
    player_.setMediaProperty("video-rotate", p.userRotationDeg);
    player_.setAutoRotateLandscape(p.autoRotateLandscape);
}

bool SessionController::applyPreferences(Preferences p)
{
    captureRuntime(p);
    return commitPreferences(std::move(p), false);
}

bool SessionController::commitPreferences(Preferences p, bool resetAll)
{
    waitForSettingsSave();
    if ((settingsNeedWrite_ || p != savedPreferences_) && !settings_.save(p)) {
        settingsError(settings_.error());
        return false;
    }
    const bool wasRecording = preferences_.recordHistory;
    settingsTimer_.stop();
    preferences_ = std::move(p);
    recordSavedPreferences(preferences_);
    restoring_ = true;
    applySettings();
    window_.setWindowSizing(preferences_.sizePolicy, preferences_.lastVideoScale);
    player_.setMediaProperty("video-rotate", preferences_.userRotationDeg);
    player_.setAutoRotateLandscape(preferences_.autoRotateLandscape);
    if (wasRecording != preferences_.recordHistory) playback_.historyPreferenceChanged();
    if (resetAll) {
        applyPlaybackSettings(preferences_);
        ui_.video.resetView();
        ui_.topmost.setMode(preferences_.topmostMode);
        window_.setOpacity(preferences_.opacity);
        window_.showNormal();
        const auto area = window_.screen()->availableGeometry();
        const auto size = QSize(1120, 720).boundedTo(area.size() * .9).expandedTo(window_.minimumSize());
        window_.setGeometry(QRect(area.center() - QPoint(size.width() / 2, size.height() / 2), size));
        ui_.host.restore(preferences_.detached, preferences_.playlistVisible, preferences_.dockWidth);
        ui_.host.window()->resize(320, 560);
        ui_.host.window()->move(area.center() - QPoint(160, 280));
        ensureVisibleWindows();
    }
    restoring_ = false;
    scheduleSave();
    return true;
}

void SessionController::settingsError(const QString &message, bool runtimeChanged)
{
    if (settingsErrorReported_) return;
    settingsErrorReported_ = true;
    const auto text = runtimeChanged ? message + tr("\nUnsaved preferences will be lost on restart.") : message;
    ui_.surface.showOsd("storage", text, 5000);
}

void SessionController::scheduleSave()
{
    if (restoring_) return;
    auto current = preferences_;
    captureRuntime(current);
    const bool changed = current != preferences_;
    if (changed) preferences_ = std::move(current);
    if (changed || (!settingsTimer_.isActive() && (settingsNeedWrite_ || preferences_ != savedPreferences_)))
        settingsTimer_.start();
}

void SessionController::saveWindows()
{
    if (restoring_) return;
    settingsTimer_.stop();
    waitForSettingsSave();
    captureRuntime(preferences_);
    if (!settingsNeedWrite_ && preferences_ == savedPreferences_) return;
    if (!settings_.save(preferences_)) {
        settingsError(settings_.error(), preferences_ != savedPreferences_);
        return;
    }
    recordSavedPreferences(preferences_);
}

void SessionController::saveDeferredSettings()
{
    if (restoring_ || writingPreferences_) return;
    captureRuntime(preferences_);
    if (!settingsNeedWrite_ && preferences_ == savedPreferences_) return;
    writingPreferences_ = preferences_;
    settingsWriter_.setFuture(settings_.saveInBackground(*writingPreferences_));
}

void SessionController::finishSettingsSave()
{
    const auto written = std::exchange(writingPreferences_, std::nullopt);
    if (settings_.finishSave(settingsWriter_.result()))
        recordSavedPreferences(*written);
    else
        settingsError(settings_.error(), preferences_ != savedPreferences_);
}

void SessionController::waitForSettingsSave()
{
    if (!writingPreferences_) return;
    settingsWriter_.waitForFinished();
    finishSettingsSave();
}

void SessionController::recordSavedPreferences(const Preferences &preferences)
{
    savedPreferences_ = preferences;
    settingsNeedWrite_ = false;
    settingsErrorReported_ = false;
}

void SessionController::ensureVisibleWindows()
{
    QList<QRect> screens;
    for (auto *screen : QGuiApplication::screens())
        screens.append(screen->availableGeometry());
    const auto clamp = [&](QWidget *window, QRect requested) {
        const auto rect = visibleWindowGeometry(requested, screens, window->minimumSize());
        if (!window->isFullScreen() && !window->isMaximized() && !window->isMinimized() && window->geometry() != rect)
            window->setGeometry(rect);
        return rect;
    };
    preferences_.mainGeometry = clamp(&window_, window_.windowedGeometry());
    auto *list = ui_.host.window();
    preferences_.playlistGeometry =
        clamp(list, list->isMaximized() || list->isMinimized() ? list->normalGeometry() : list->geometry());
}
bool SessionController::eventFilter(QObject *object, QEvent *event)
{
    if (object == &window_ && event->type() == QEvent::Close) {
        flushProgress();
        saveWindows();
        history_.waitForSaved();
    }
    if ((object == &window_ || object == ui_.host.window()) &&
        (event->type() == QEvent::Move || event->type() == QEvent::Resize || event->type() == QEvent::WindowStateChange))
        scheduleSave();
    return QObject::eventFilter(object, event);
}

void SessionController::showSettings()
{
    showSettingsPage(settingsDialog_ ? settingsDialog_->page() : preferences_.settingsPage);
}

void SessionController::showSettingsPage(SettingsPage page)
{
    if (settingsDialog_) {
        if (settingsDialog_->page() != page) settingsDialog_->showPage(page);
        settingsDialog_->raise();
        settingsDialog_->activateWindow();
        return;
    }
    scheduleSave();
    SettingsDialog dialog(
        preferences_, activeLanguage_, ui_.actions,
        [this](const auto &draft, const auto &edits) {
            auto current = preferences_;
            if (!edits.resetAll) captureRuntime(current);
            return commitPreferences(edits.merge(current, draft), edits.resetAll);
        },
        [this] { clearHistory(); }, QApplication::activeWindow() ? QApplication::activeWindow() : &window_);
    dialog.showPage(page);
    settingsDialog_ = &dialog;
    const auto previousLanguage = preferences_.uiLanguage;
    dialog.exec();
    settingsDialog_.clear();
    if (previousLanguage != preferences_.uiLanguage && UiTranslations::resolve(preferences_.uiLanguage) != activeLanguage_)
        ui_.surface.showOsd("language", tr("The interface language will change the next time you start zopana."), 4000);
    if (preferences_.settingsPage != dialog.page()) {
        preferences_.settingsPage = dialog.page();
        scheduleSave();
    }
}

void SessionController::rebuildRecent()
{
    if (ui_.recent.isVisible()) return;
    ui_.recent.clear();
    int index = 0;
    for (const auto &entry : history_.entries()) {
        if (index >= 10) break;
        const QFileInfo file(entry.path);
        const auto path = entry.path;
        auto *action = ui_.recent.addAction(QStringLiteral("%1. %2").arg(index + 1).arg(file.fileName().replace('&', "&&")));
        action->setToolTip(path + (file.isFile()
                                       ? entry.matchesFile() ? QString() : tr("\nThe file has changed. The saved position will be ignored.")
                                       : tr("\nFile not found")));
        action->setEnabled(file.isFile());
        connect(action, &QAction::triggered, this, [this, path] { window_.ingestPaths({path}, true); });
        ++index;
    }
    if (!index) {
        auto *action = ui_.recent.addAction(tr("No recent files"));
        action->setEnabled(false);
    }
}

void SessionController::clearHistory()
{
    playback_.clearHistory();
    rebuildRecent();
    ui_.surface.showOsd("history", tr("Recent files and playback positions cleared"), 2500);
}

void SessionController::updateSkipSettings()
{
    ui_.actions.get(PlayerActions::SkipToggle)->setChecked(preferences_.skipEnabled);
    auto *intro = ui_.actions.get(PlayerActions::SkipIntro);
    intro->setChecked(preferences_.introEnabled);
    intro->setText(tr("Skip Intro (%1 s)").arg(preferences_.introSeconds));
    auto *outro = ui_.actions.get(PlayerActions::SkipOutro);
    outro->setChecked(preferences_.outroEnabled);
    outro->setText(tr("Skip Outro (%1 s)").arg(preferences_.outroSeconds));
    if (!preferences_.skipEnabled) playback_.disableSkipping();
}
