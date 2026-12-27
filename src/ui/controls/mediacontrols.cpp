#include "mediacontrols.h"
#include "playback/player.h"
#include "ui/actions/menubuilder.h"
#include "ui/actions/playeractions.h"
#include "video/videowidget.h"
#include "ui/window/videosurface.h"
#include "ui/window/referenceoverlay.h"
#include "controlbar.h"
#include "capture/captureservice.h"
#include "ui/dialogs/playbackdialogs.h"
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QSignalBlocker>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <cmath>
#include <tuple>

namespace {
QWidget *owner(QMainWindow &window) { return QApplication::activeWindow() ? QApplication::activeWindow() : &window; }
struct ViewCommands {
    VideoWidget::ViewSlot slot;
    int number;
    PlayerActions::Id save, recall;
};
constexpr ViewCommands viewCommands[] = {
    {VideoWidget::ViewSlot::First, 1, PlayerActions::SaveView1, PlayerActions::RecallView1},
    {VideoWidget::ViewSlot::Second, 2, PlayerActions::SaveView2, PlayerActions::RecallView2}
};

const std::pair<PlayerActions::Id,double> rates[] = {{PlayerActions::RateHalf,.5},{PlayerActions::RateThreeQuarter,.75},{PlayerActions::RateReset,1},
    {PlayerActions::Rate125,1.25},{PlayerActions::Rate150,1.5},{PlayerActions::Rate200,2},{PlayerActions::Rate300,3}};
}

MediaControls::MediaControls(Player &player, PlayerActions &actions, VideoWidget &video, VideoSurface &surface,
                             ControlBar &bar, QMainWindow &window, const PlayerMenus &menus)
    : QObject(&window), player_(player), actions_(actions), video_(video), surface_(surface), bar_(bar), window_(window)
{
    setObjectName("mediaControls"); captures_ = new CaptureService(player,video,this);
    const auto action = [&actions](PlayerActions::Id id) { return actions.get(id); };
    const auto step = [this, action](PlayerActions::Id id, const QString &property, double delta) {
        connect(action(id), &QAction::triggered, this, [this, property, delta] {
            player_.adjustMediaProperty(property, delta);
            showAdjustment(property);
        });
    };
    step(PlayerActions::AudioDelayLess,"audio-delay",-.1); step(PlayerActions::AudioDelayMore,"audio-delay",.1);
    step(PlayerActions::SubDelayLess,"sub-delay",-.1); step(PlayerActions::SubDelayMore,"sub-delay",.1);
    step(PlayerActions::SubScaleUp,"sub-scale",.1); step(PlayerActions::SubScaleDown,"sub-scale",-.1);
    step(PlayerActions::RateLess,"speed",-.25); step(PlayerActions::RateMore,"speed",.25);
    const auto preset = [this, action](PlayerActions::Id id, const QString &property, double value) {
        connect(action(id), &QAction::triggered, this, [this, property, value] {
            player_.setMediaProperty(property, value);
            showAdjustment(property);
            if (property == "speed") refresh();
        });
    };
    for (auto [id, rate] : rates) preset(id, "speed", rate);
    preset(PlayerActions::AudioDelayReset, "audio-delay", 0);
    preset(PlayerActions::SubDelayReset, "sub-delay", 0);
    preset(PlayerActions::SubScaleReset, "sub-scale", 1);
    const auto nextTrack = [this, action](PlayerActions::Id id, const QString &type) {
        connect(action(id), &QAction::triggered, this, [this, type] {
            player_.nextTrack(type);
            showTrack(type);
        });
    };
    nextTrack(PlayerActions::AudioNext, "audio");
    nextTrack(PlayerActions::SubNext, "sub");
    const auto toggle = [this, action](PlayerActions::Id id, const QString &property) {
        auto *item = action(id);
        connect(item, &QAction::triggered, this, [this, item, property] {
            player_.setMediaProperty(property, !player_.propertyTarget(property).toBool());
            surface_.showToggleOsd(item->text(), player_.propertyTarget(property).toBool());
            refresh();
        });
    };
    toggle(PlayerActions::SubToggle, "sub-visibility");
    toggle(PlayerActions::Pitch, "audio-pitch-correction");
    connect(action(PlayerActions::SubLoad), &QAction::triggered, this, &MediaControls::loadSubtitle);
    connect(action(PlayerActions::FrameForward), &QAction::triggered, this, [this] {
        captures_->showLiveViewport();
        player_.frameStep();
    });
    connect(action(PlayerActions::FrameBackward), &QAction::triggered, this, [this] {
        captures_->showLiveViewport();
        player_.frameBackStep();
    });
    connect(action(PlayerActions::LoopA), &QAction::triggered, &player_, &Player::setLoopA);
    connect(action(PlayerActions::LoopB), &QAction::triggered, &player_, &Player::setLoopB);
    connect(action(PlayerActions::LoopClear), &QAction::triggered, this, [this] {
        player_.clearLoop();
        surface_.showOsd("media", tr("A–B loop cleared"));
    });
    connect(action(PlayerActions::CaptureSource), &QAction::triggered, captures_, &CaptureService::source);
    connect(action(PlayerActions::ActualPixels), &QAction::triggered, this, [this] {
        const auto target = video_.showActualPixels();
        if (!target) return;
        const auto view = video_.framing();
        if (!target->reduced && !target->limited && view.picture.size() == view.displaySize) {
            surface_.showOsd("pixels", tr("Actual pixels · 1:1"));
            return;
        }
        const auto reason = target->reduced && target->limited ? tr("Reduced texture and zoom limit")
                          : target->reduced ? tr("Reduced texture") : tr("Zoom limit");
        const auto percent = [](int length, int original) {
            return QString::number(100.0 * length / original, 'f', 2);
        };
        const auto x = percent(view.picture.width(), view.displaySize.width());
        const auto y = percent(view.picture.height(), view.displaySize.height());
        surface_.showOsd("pixels", x == y ? tr("%1 · %2%").arg(reason, x)
                                         : tr("%1 · %2% × %3%").arg(reason, x, y), 3000);
    });
    connect(&video_, &VideoWidget::viewChanged, this, [this] { surface_.dismissOsd("pixels"); });
    connect(action(PlayerActions::UndoSelection), &QAction::triggered, &video_, &VideoWidget::undoSelection);
    for (const auto commands : viewCommands) {
        auto *save = action(commands.save);
        auto *recall = action(commands.recall);
        connect(save, &QAction::triggered, this, [this, commands] {
            const bool replacing = video_.hasSavedView(commands.slot);
            if (video_.saveView(commands.slot))
                surface_.showOsd("view", (replacing ? tr("View %1 replaced") : tr("View %1 saved")).arg(commands.number));
        });
        connect(recall, &QAction::triggered, this, [this, commands] { video_.recallView(commands.slot); });
        const auto labels = [this, commands, save, recall] {
            const bool filled = video_.hasSavedView(commands.slot);
            save->setIconText((filled ? tr("Replace %1") : tr("Save %1")).arg(commands.number));
            recall->setIconText((filled ? tr("Go to %1") : tr("%1 empty")).arg(commands.number));
            save->setStatusTip((filled ? tr("Replace view %1 with the current zoom and position")
                                       : tr("Save the current zoom and position to view %1")).arg(commands.number));
            recall->setStatusTip((filled ? tr("Go to view %1 without seeking") : tr("View %1 is empty")).arg(commands.number));
        };
        labels();
        connect(&video_, &VideoWidget::savedViewsChanged, this, labels);
    }
    connect(&video_, &VideoWidget::savedViewsChanged, this, [this] {
        actions_.refreshIcons();
        updateSavedViewActions();
    });
    connect(&video_, &VideoWidget::viewInteractionChanged, this, &MediaControls::updateSavedViewActions);
    connect(&video_, &VideoWidget::zoomSelectionChanged, this, &MediaControls::updateSavedViewActions);
    auto *select = action(PlayerActions::ZoomToSelection);
    connect(select, &QAction::triggered, this, [this, select](bool checked) {
        if (checked) {
            window_.activateWindow();
            video_.setFocus(Qt::ShortcutFocusReason);
            if (!video_.hasFocus()) return;
        }
        video_.setSelectingZoom(checked);
        select->setChecked(video_.selectingZoom());
    });
    // When invoked from F7, arm only after the native window activation has settled.
    connect(qApp, &QApplication::focusChanged, this, [this, select](QWidget *, QWidget *now) {
        if (now != &video_ || !video_.hasFocus() || !select->isChecked() || video_.selectingZoom()) return;
        video_.setSelectingZoom(select->isEnabled());
        select->setChecked(video_.selectingZoom());
    }, Qt::QueuedConnection);
    connect(&video_, &VideoWidget::zoomSelectionChanged, this, [this, select] {
        select->setChecked(video_.selectingZoom());
    });
    connect(action(PlayerActions::CaptureViewport), &QAction::triggered, captures_, &CaptureService::viewport);
    connect(action(PlayerActions::CopyViewport), &QAction::triggered, this, [this] {
        const auto image = captures_->viewportImage();
        if (image.isNull()) return;
        auto *clipboard = QApplication::clipboard();
        clipboard->setImage(image);
        if (clipboard->ownsClipboard()) surface_.showOsd("capture", tr("Current view copied"));
        else surface_.showOsd("error", tr("Could not write to the clipboard"), 3000);
    });
    connect(action(PlayerActions::PinReferenceFrame), &QAction::triggered, this, [this] {
        if (captures_->pinReference()) surface_.showOsd("reference", tr("Reference frame pinned"));
        else surface_.showOsd("error", tr("Could not pin the current frame"), 3000);
    });
    connect(action(PlayerActions::CompareFrames), &QAction::triggered, this, [this] {
        captures_->toggleComparison();
        updateComparisonAction();
    });
    auto &overlay = surface_.referenceOverlay();
    connect(&overlay, &ReferenceOverlay::columnRequested, captures_, &CaptureService::setComparisonColumn);
    connect(captures_, &CaptureService::comparisonColumnChanged, &overlay, &ReferenceOverlay::setColumn);
    connect(action(PlayerActions::ToggleReferenceFrame), &QAction::triggered, captures_, &CaptureService::toggleReference);
    connect(action(PlayerActions::ClearReferenceFrame), &QAction::triggered, captures_, &CaptureService::clearReference);
    connect(captures_, &CaptureService::referenceChanged, this, &MediaControls::updateReferenceDisplay);
    connect(captures_, &CaptureService::referenceInvalidated, this, [this] {
        surface_.showOsd("reference", tr("The view changed. Pin a new reference frame"), 3000);
    });
    connect(action(PlayerActions::CaptureFolder), &QAction::triggered, this, [this] {
        const auto directory = captures_->directory();
        if (!QDir().mkpath(directory) || !QDesktopServices::openUrl(QUrl::fromLocalFile(directory)))
            surface_.showOsd("error", tr("Could not open the screenshot folder: %1").arg(directory), 4000);
    });
    connect(action(PlayerActions::FileLocation), &QAction::triggered, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(player_.path()).absolutePath())); });
    connect(action(PlayerActions::MediaInfo), &QAction::triggered, this, [this] {
        PlaybackDialogs::mediaInformation(owner(window_), player_);
    });
    connect(captures_, &CaptureService::saved, this, [this](const QString &path) { surface_.showCaptureSaved(path,actions_.get(PlayerActions::CaptureFolder)); });
    connect(captures_, &CaptureService::failed, this, [this](const QString &message) { surface_.showOsd("error",message,4000); });
    connect(&player_, &Player::notice, this, [this](const QString &message) { surface_.showOsd("media",message,2500); });
    const auto queueRefresh = [this] {
        if (refreshPending_) return; refreshPending_ = true;
        QTimer::singleShot(0,this,[this] { refreshPending_ = false; refresh(); });
    };
    connect(&player_, &Player::detailsChanged, this, queueRefresh);
    connect(&player_, &Player::mediaChanged, this, queueRefresh);
    connect(&player_, &Player::videoSizeChanged, this, queueRefresh);
    connect(&player_, &Player::videoTransformChanged, this, queueRefresh);
    connect(&player_, &Player::seekableChanged, this, queueRefresh);
    connect(&player_, &Player::seekActivityChanged, this, &MediaControls::updateFrameActions);
    connect(&player_, &Player::seekActivityChanged, this, &MediaControls::updateFramingActions);
    connect(&player_, &Player::pausedChanged, this, &MediaControls::updateFrameActions);
    connect(&player_, &Player::pausedChanged, this, &MediaControls::updateComparisonAction);
    connect(&player_, &Player::frameStepSubmitted, this, &MediaControls::updateComparisonAction);
    connect(&player_, &Player::requestSubmitted, this, [this] {
        if (player_.frameStepInProgress() || (captures_->hasReference() && !player_.pauseTarget()))
            updateComparisonAction();
    });
    connect(&player_, &Player::positionChanged, this, [this] {
        if (player_.paused()) updateComparisonAction();
    });
    connect(&player_, &Player::requestFinished, this, [this] {
        if (player_.frameStepInProgress())
            QMetaObject::invokeMethod(this, &MediaControls::updateComparisonAction, Qt::QueuedConnection);
    });
    connect(&video_, &VideoWidget::zoomSelectionChanged, this, &MediaControls::updateComparisonAction);
    connect(&player_, &Player::seekActivityChanged, this, &MediaControls::updateLoopActions);
    connect(&player_, &Player::durationChanged, this, &MediaControls::updateLoopActions);
    connect(&player_, &Player::audioAvailableChanged, this, &MediaControls::updateLoopActions);
    connect(&player_, &Player::mediaChanged, this, &MediaControls::updateVideoActions);
    connect(&player_, &Player::videoTransformChanged, this, &MediaControls::updateVideoActions);
    connect(&video_, &VideoWidget::viewChanged, this, &MediaControls::updateFramingActions);
    connect(&video_, &QOpenGLWidget::frameSwapped, this, [this] {
        if (captures_->canCaptureViewport() != captureReady_) updateVideoActions();
        else if ((captures_->hasReference() && player_.paused())
                 || (captureReady_ && !actions_.get(PlayerActions::PinReferenceFrame)->isEnabled()))
            updateComparisonAction();
    });
    using Id = PlayerActions::Id;
    audioTracks_ = &menus.audioTracks;
    subtitleTracks_ = &menus.subtitleTracks;
    audioTrackActions_ = new QActionGroup(audioTracks_);
    subtitleTrackActions_ = new QActionGroup(subtitleTracks_);
    auto *audioDelay = &menus.audioDelay;
    audioDelay_ = numberControl(audioDelay, "audio-delay", "audioDelaySpin", -3600, 3600,
        tr("Seconds, positive values delay audio"));
    actions_.addMenuActions(*audioDelay, {Id::AudioDelayLess, Id::AudioDelayMore, Id::AudioDelayReset});
    auto *subtitleDelay = &menus.subtitleDelay;
    subDelay_ = numberControl(subtitleDelay, "sub-delay", "subDelaySpin", -3600, 3600,
        tr("Seconds, positive values delay subtitles"));
    actions_.addMenuActions(*subtitleDelay, {Id::SubDelayLess, Id::SubDelayMore, Id::SubDelayReset});
    auto *subtitleScale = &menus.subtitleScale;
    subScale_ = numberControl(subtitleScale, "sub-scale", "subScaleSpin", .5, 2,
        tr("Font scale, ASS retains its own styles"));
    actions_.addMenuActions(*subtitleScale, {Id::SubScaleUp, Id::SubScaleDown, Id::SubScaleReset});
    for (auto *menu : {audioDelay, subtitleDelay, subtitleScale}) {
        auto *availability = menu->actions().last();
        const auto sync = [menu, availability] { menu->menuAction()->setEnabled(availability->isEnabled()); };
        connect(availability, &QAction::changed, menu, sync);
        sync();
    }
    rateMenu_ = &menus.rate;
    chaptersMenu_ = &menus.chapters;
    chapterEntries_ = new QActionGroup(chaptersMenu_);
    auto *previousChapter = action(PlayerActions::PreviousChapter);
    auto *nextChapter = action(PlayerActions::NextChapter);
    auto *undoSeek = action(PlayerActions::UndoSeek);
    connect(previousChapter, &QAction::triggered, this, [this] { jumpToChapter(currentChapter_ - 1, player_.position()); });
    connect(nextChapter, &QAction::triggered, this, [this] { jumpToChapter(currentChapter_ + 1, player_.position()); });
    connect(undoSeek, &QAction::triggered, &player_, &Player::undoSeek);
    connect(&bar_, &ControlBar::chapterRequested, this, &MediaControls::jumpToChapter);
    connect(&player_, &Player::chaptersChanged, this, &MediaControls::rebuildChapters);
    connect(&player_, &Player::mediaChanged, this, &MediaControls::updateSeekNavigation);
    connect(&player_, &Player::seekActivityChanged, this, &MediaControls::updateSeekNavigation);
    connect(&player_, &Player::positionChanged, this, [this] {
        if (!player_.seekInProgress() && player_.currentChapter() != currentChapter_) updateSeekNavigation();
    });
    bar_.setRateMenu(rateMenu_);
    auto *ratePresets = new QActionGroup(rateMenu_);
    for (auto [id, rate] : rates) {
        ratePresets->addAction(action(id));
        rateMenu_->addAction(action(id));
    }
    rateMenu_->addSeparator();
    actions_.addMenuActions(*rateMenu_, {Id::RateLess, Id::RateMore, Id::Pitch});
    refresh();
}

void MediaControls::showAdjustment(const QString &property)
{
    // Rapid clicks can update the clamped target before mpv reports the previous step.
    const double value = player_.propertyTarget(property).toDouble();
    if (property == "speed") {
        surface_.showOsd("rate", tr("Speed: %1×").arg(value, 0, 'f', 2));
    } else if (property == "sub-scale") {
        surface_.showOsd("subtitle", tr("Subtitle scale: %1×").arg(value, 0, 'f', 1));
    } else {
        const auto label = property == "audio-delay" ? tr("Audio Delay") : tr("Subtitle Delay");
        surface_.showOsd("delay", tr("%1: %2 s").arg(label).arg(qRound(value * 1000) / 1000.0, 0, 'g', 7));
    }
}

void MediaControls::showTrack(const QString &type)
{
    const bool audio = type == "audio";
    const auto selected = player_.propertyTarget(audio ? "aid" : "sid").toLongLong();
    for (const auto &track : player_.tracks()) {
        if (track.type != type || track.id != selected) continue;
        const auto label = audio ? tr("Audio Tracks") : tr("Subtitle Tracks");
        surface_.showOsd("track", tr("%1: %2").arg(label, track.label()));
        return;
    }
}

QDoubleSpinBox *MediaControls::numberControl(QMenu *menu, const QString &property, const QString &name, double minimum, double maximum, const QString &description)
{
    auto *action = new QWidgetAction(menu); auto *widget = new QWidget; auto *layout = new QVBoxLayout(widget);
    auto *title = new QLabel(description); title->setWordWrap(true); title->setMaximumWidth(300); layout->addWidget(title);
    auto *spin = new QDoubleSpinBox; spin->setObjectName(name); spin->setAccessibleName(description); spin->setRange(minimum,maximum);
    spin->setDecimals(property == "sub-scale" ? 1 : 3); spin->setSingleStep(.1); spin->setKeyboardTracking(false); layout->addWidget(spin);
    connect(spin, &QDoubleSpinBox::valueChanged, this, [this, property](double value) {
        player_.setMediaProperty(property, value);
        showAdjustment(property);
    });
    action->setDefaultWidget(widget); menu->addAction(action); return spin;
}
void MediaControls::tracksMenu(QMenu *menu, QActionGroup *group, const QString &type)
{
    const auto selected = player_.mediaProperty(type == "audio" ? "aid" : "sid").toLongLong();
    if (menu->isVisible()) {
        for (auto *action : group->actions()) action->setChecked(action->property("trackId").toLongLong() == selected);
        return;
    }
    menu->clear(); const auto generation = player_.generation();
    for (const auto &track : player_.tracks()) if (track.type == type) {
        auto *action = menu->addAction(track.label().replace('&', "&&"));
        action->setObjectName(QStringLiteral("%1.track.%2.%3").arg(type).arg(generation).arg(track.id));
        action->setProperty("trackId",track.id); action->setCheckable(true); action->setAutoRepeat(false);
        group->addAction(action);
        action->setChecked(track.id == selected);
        action->setToolTip(track.externalPath.isEmpty() ? track.label() : track.externalPath);
        action->setEnabled(player_.state() == Player::State::Loaded);
        connect(action, &QAction::triggered, this, [this, type, id = track.id, generation] {
            player_.selectTrack(type, id, generation);
            if (generation == player_.generation()) showTrack(type);
            refresh();
        });
    }
    if (menu->actions().isEmpty()) { auto *empty = menu->addAction(type == "audio" ? tr("No audio tracks available") : tr("No subtitles available")); empty->setEnabled(false); }
}
void MediaControls::refresh()
{
    const bool loaded = player_.state() == Player::State::Loaded;
    int audio = 0, subs = 0; for (const auto &track : player_.tracks()) { audio += track.type == "audio"; subs += track.type == "sub"; }
    const bool audioPreferencesEnabled = !loaded || audio > 0;
    const bool subtitlePreferencesEnabled = !loaded || subs > 0;
    audioTracks_->menuAction()->setEnabled(loaded && audio > 0);
    subtitleTracks_->menuAction()->setEnabled(loaded && subs > 0);
    for (auto id : {PlayerActions::AudioDelayLess,PlayerActions::AudioDelayMore,PlayerActions::AudioDelayReset}) actions_.get(id)->setEnabled(audioPreferencesEnabled);
    actions_.get(PlayerActions::AudioNext)->setEnabled(loaded && audio > 1);
    actions_.get(PlayerActions::SubLoad)->setEnabled(loaded);
    actions_.get(PlayerActions::SubNext)->setEnabled(loaded && subs > 1);
    for (auto id : {PlayerActions::SubToggle,PlayerActions::SubDelayLess,PlayerActions::SubDelayMore,PlayerActions::SubDelayReset,PlayerActions::SubScaleUp,PlayerActions::SubScaleDown,PlayerActions::SubScaleReset}) actions_.get(id)->setEnabled(subtitlePreferencesEnabled);
    actions_.get(PlayerActions::SubToggle)->setChecked(player_.mediaProperty("sub-visibility").toBool());
    const double speed = player_.mediaProperty("speed").toDouble();
    for (auto [id,rate] : rates) actions_.get(id)->setChecked(std::abs(rate-speed) < .0001);
    actions_.get(PlayerActions::Pitch)->setChecked(player_.mediaProperty("audio-pitch-correction").toBool());
    rateMenu_->setTitle(tr("Speed · %1×").arg(speed,0,'f',2));
    bar_.setPlaybackRate(speed);
    updateVideoActions();
    updateLoopActions();
    actions_.get(PlayerActions::MediaInfo)->setEnabled(!player_.path().isEmpty()); actions_.get(PlayerActions::FileLocation)->setEnabled(QFileInfo::exists(player_.path()));
    for (auto [spin,name,enabled] : {std::tuple{audioDelay_,QString("audio-delay"),audioPreferencesEnabled}, {subDelay_,QString("sub-delay"),subtitlePreferencesEnabled}, {subScale_,QString("sub-scale"),subtitlePreferencesEnabled}}) {
        const QSignalBlocker blocker(spin); spin->setValue(player_.mediaProperty(name).toDouble()); spin->setEnabled(enabled);
    }
    bar_.setLoop(player_.mediaProperty("ab-loop-a"),player_.mediaProperty("ab-loop-b"));
    updateSeekNavigation();
    tracksMenu(audioTracks_, audioTrackActions_, "audio");
    tracksMenu(subtitleTracks_, subtitleTrackActions_, "sub");
    actions_.refreshIcons();
}

void MediaControls::updateVideoActions()
{
    captureReady_ = captures_->canCaptureViewport();
    if (!captureReady_) actions_.get(PlayerActions::ZoomToSelection)->setChecked(false);
    actions_.get(PlayerActions::CaptureSource)->setEnabled(captureReady_);
    for (auto id : {PlayerActions::CaptureViewport, PlayerActions::CopyViewport})
        actions_.get(id)->setEnabled(captureReady_ || captures_->shownReference());
    updateFrameActions();
    updateFramingActions();
}

void MediaControls::updateSavedViewActions()
{
    const bool ready = captureReady_ && video_.canUseSavedViews();
    actions_.get(PlayerActions::ActualPixels)->setEnabled(ready);
    for (const auto &commands : viewCommands) {
        actions_.get(commands.save)->setEnabled(ready);
        actions_.get(commands.recall)->setEnabled(ready && video_.hasSavedView(commands.slot));
    }
}

void MediaControls::updateFramingActions()
{
    updateSavedViewActions();
    const bool canFrame = captureReady_ && !video_.fitOnly();
    actions_.get(PlayerActions::ZoomToSelection)->setEnabled(canFrame);
    actions_.get(PlayerActions::UndoSelection)->setEnabled(canFrame && video_.canUndoSelection());
    auto *toggle = actions_.get(PlayerActions::ToggleReferenceFrame);
    const bool showing = captures_->display() == CaptureService::Display::Reference;
    toggle->setEnabled(captures_->hasReference() && !video_.fullViewPreviewActive());
    toggle->setChecked(showing);
    toggle->setText(showing ? tr("Return to Current View") : tr("Show Reference Frame"));
    actions_.get(PlayerActions::ClearReferenceFrame)->setEnabled(captures_->hasReference());
    updateComparisonAction();
}

void MediaControls::updateComparisonAction()
{
    actions_.get(PlayerActions::PinReferenceFrame)->setEnabled(captures_->canPinReference());
    auto *compare = actions_.get(PlayerActions::CompareFrames);
    compare->setEnabled(captures_->comparing() || captures_->canCompare());
    compare->setChecked(captures_->comparing());
}

void MediaControls::updateReferenceDisplay()
{
    if (const auto *reference = captures_->shownReference()) {
        surface_.dismissOsd("reference");
        const auto time = PlaybackDialogs::timestamp(reference->position);
        if (captures_->comparing()) {
            const auto current = PlaybackDialogs::timestamp(player_.position());
            surface_.setReferenceFrame(reference->image,
                tr("Left · Reference %1     Right · Current %2").arg(time, current),
                captures_->comparisonColumn(), tr("L %1   R %2").arg(time, current));
        } else {
            surface_.setReferenceFrame(reference->image, tr("Viewing reference frame · %1").arg(time), -1,
                                       tr("Reference %1").arg(time));
        }
    } else {
        surface_.setReferenceFrame({}, {});
    }
    updateVideoActions();
}

void MediaControls::updateFrameActions()
{
    actions_.get(PlayerActions::FrameForward)->setEnabled(player_.state() == Player::State::Loaded
        && video_.canCapture() && !player_.frameBackStepInProgress());
    actions_.get(PlayerActions::FrameBackward)->setEnabled(captureReady_ && player_.canFrameBackStep());
}

void MediaControls::updateLoopActions()
{
    const bool settable = player_.canSetLoopPoint();
    actions_.get(PlayerActions::LoopA)->setEnabled(settable);
    actions_.get(PlayerActions::LoopB)->setEnabled(settable);
    actions_.get(PlayerActions::LoopClear)->setEnabled(player_.canSeek());
}

void MediaControls::rebuildChapters()
{
    currentChapter_ = -1;
    qDeleteAll(chapterEntries_->actions());
    const auto &chapters = player_.chapters();
    for (qsizetype i = 0; i < chapters.size(); ++i) {
        const auto &chapter = chapters[i];
        QString title = chapter.title;
        title.replace('&', "&&");
        auto *entry = chaptersMenu_->addAction(QStringLiteral("%1  %2").arg(PlaybackDialogs::timestamp(chapter.start), title));
        entry->setCheckable(true);
        chapterEntries_->addAction(entry);
        connect(entry, &QAction::triggered, this, [this, i] {
            jumpToChapter(i, player_.position());
            updateSeekNavigation();
        });
    }
    bar_.setChapters(chapters);
    updateSeekNavigation();
}

void MediaControls::updateSeekNavigation()
{
    if (!player_.seekInProgress()) currentChapter_ = player_.currentChapter();
    const bool seekable = player_.canSeek();
    const auto &chapters = player_.chapters();
    const double last = player_.lastPosition();
    const auto available = [&](qsizetype i) { return seekable && i >= 0 && i < chapters.size() && chapters[i].start <= last; };
    actions_.get(PlayerActions::PreviousChapter)->setEnabled(available(currentChapter_ - 1));
    actions_.get(PlayerActions::NextChapter)->setEnabled(available(currentChapter_ + 1));
    actions_.get(PlayerActions::UndoSeek)->setEnabled(player_.canUndoSeek());
    chaptersMenu_->menuAction()->setEnabled(seekable && !chapters.isEmpty());
    const auto entries = chapterEntries_->actions();
    for (qsizetype i = 0; i < entries.size(); ++i) {
        entries[i]->setEnabled(available(i));
        entries[i]->setChecked(i == currentChapter_);
    }
    bar_.setCurrentChapter(currentChapter_);
}

void MediaControls::jumpToChapter(qsizetype chapter, double origin)
{
    const auto &chapters = player_.chapters();
    if (chapter >= 0 && chapter < chapters.size() && chapters[chapter].start <= player_.lastPosition())
        player_.seekFrom(chapters[chapter].start, origin);
}
void MediaControls::loadSubtitle()
{
    const auto path = QFileDialog::getOpenFileName(owner(window_),tr("Load External Subtitles"),{},tr("Subtitles (*.srt *.ass *.ssa *.vtt);;All files (*)"));
    if (!path.isEmpty()) player_.addSubtitle(path);
}
void MediaControls::setCaptureDirectory(const QString &directory)
{
    captures_->setDirectory(directory);
}
