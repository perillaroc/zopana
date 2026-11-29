#include "mediacontrols.h"
#include "player.h"
#include "playeractions.h"
#include "videowidget.h"
#include "videosurface.h"
#include "controlbar.h"
#include "captureservice.h"
#include "playbackdialogs.h"
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QPointer>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <cmath>
#include <tuple>

namespace {
QWidget *owner(QMainWindow &window) { return QApplication::activeWindow() ? QApplication::activeWindow() : &window; }
const std::pair<PlayerActions::Id,double> rates[] = {{PlayerActions::RateHalf,.5},{PlayerActions::RateThreeQuarter,.75},{PlayerActions::RateReset,1},
    {PlayerActions::Rate125,1.25},{PlayerActions::Rate150,1.5},{PlayerActions::Rate200,2},{PlayerActions::Rate300,3}};
QString known(const QVariant &value) { return !value.isValid() || value.toString().isEmpty() ? QStringLiteral("未知") : value.toString(); }
}

MediaControls::MediaControls(Player &player, PlayerActions &actions, VideoWidget &video, VideoSurface &surface, ControlBar &bar, QMainWindow &window)
    : QObject(&window), player_(player), actions_(actions), video_(video), surface_(surface), bar_(bar), window_(window)
{
    setObjectName("mediaControls"); captures_ = new CaptureService(player,video,this);
    const auto action = [&actions](PlayerActions::Id id) { return actions.get(id); };
    const auto step = [this,action](PlayerActions::Id id, const QString &property, double delta) {
        connect(action(id), &QAction::triggered, this, [this,property,delta] { player_.adjustMediaProperty(property,delta); });
    };
    step(PlayerActions::AudioDelayLess,"audio-delay",-.1); step(PlayerActions::AudioDelayMore,"audio-delay",.1);
    step(PlayerActions::SubDelayLess,"sub-delay",-.1); step(PlayerActions::SubDelayMore,"sub-delay",.1);
    step(PlayerActions::SubScaleUp,"sub-scale",.1); step(PlayerActions::SubScaleDown,"sub-scale",-.1);
    step(PlayerActions::RateLess,"speed",-.25); step(PlayerActions::RateMore,"speed",.25);
    for (auto [id,rate] : rates) connect(action(id), &QAction::triggered, this, [this,rate] { player_.setMediaProperty("speed",rate); refresh(); });
    for (auto [id,property] : {std::pair{PlayerActions::AudioDelayReset,QString("audio-delay")},{PlayerActions::SubDelayReset,QString("sub-delay")},{PlayerActions::SubScaleReset,QString("sub-scale")}})
        connect(action(id), &QAction::triggered, this, [this,property] { player_.setMediaProperty(property,property == "sub-scale" ? 1.0 : 0.0); });
    connect(action(PlayerActions::AudioNext), &QAction::triggered, this, [this] { player_.nextTrack("audio"); });
    connect(action(PlayerActions::SubNext), &QAction::triggered, this, [this] { player_.nextTrack("sub"); });
    connect(action(PlayerActions::SubToggle), &QAction::triggered, this, [this] { player_.setMediaProperty("sub-visibility",!player_.propertyTarget("sub-visibility").toBool()); refresh(); });
    connect(action(PlayerActions::Pitch), &QAction::triggered, this, [this] { player_.setMediaProperty("audio-pitch-correction",!player_.propertyTarget("audio-pitch-correction").toBool()); refresh(); });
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
    connect(action(PlayerActions::LoopClear), &QAction::triggered, &player_, &Player::clearLoop);
    connect(action(PlayerActions::CaptureSource), &QAction::triggered, captures_, &CaptureService::source);
    connect(action(PlayerActions::CaptureViewport), &QAction::triggered, captures_, &CaptureService::viewport);
    connect(action(PlayerActions::CopyViewport), &QAction::triggered, this, [this] {
        const auto image = captures_->viewportImage();
        if (image.isNull()) return;
        auto *clipboard = QApplication::clipboard();
        clipboard->setImage(image);
        if (clipboard->ownsClipboard()) surface_.showOsd("capture", QStringLiteral("已复制当前取景"));
        else surface_.showOsd("error", QStringLiteral("无法写入剪贴板"), 3000);
    });
    connect(action(PlayerActions::PinReferenceFrame), &QAction::triggered, this, [this] {
        if (captures_->pinReference()) surface_.showOsd("reference", QStringLiteral("已固定参考帧"));
    });
    connect(action(PlayerActions::ToggleReferenceFrame), &QAction::triggered, captures_, &CaptureService::toggleReference);
    connect(action(PlayerActions::ClearReferenceFrame), &QAction::triggered, captures_, &CaptureService::clearReference);
    connect(captures_, &CaptureService::referenceChanged, this, &MediaControls::updateReferenceDisplay);
    connect(captures_, &CaptureService::referenceInvalidated, this, [this] {
        surface_.showOsd("reference", QStringLiteral("取景已改变，请重新固定参考帧"), 3000);
    });
    connect(action(PlayerActions::CaptureFolder), &QAction::triggered, this, [this] {
        const auto directory = captures_->directory();
        if (!QDir().mkpath(directory) || !QDesktopServices::openUrl(QUrl::fromLocalFile(directory)))
            surface_.showOsd("error", QStringLiteral("无法打开截图文件夹：%1").arg(directory), 4000);
    });
    connect(action(PlayerActions::FileLocation), &QAction::triggered, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(player_.path()).absolutePath())); });
    connect(action(PlayerActions::MediaInfo), &QAction::triggered, this, &MediaControls::showInformation);
    connect(action(PlayerActions::AlwaysOnTop), &QAction::triggered, this, &MediaControls::setAlwaysOnTop);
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
    connect(&player_, &Player::seekActivityChanged, this, &MediaControls::updateReferenceActions);
    connect(&player_, &Player::pausedChanged, this, &MediaControls::updateFrameActions);
    connect(&player_, &Player::seekActivityChanged, this, &MediaControls::updateLoopActions);
    connect(&player_, &Player::durationChanged, this, &MediaControls::updateLoopActions);
    connect(&player_, &Player::audioAvailableChanged, this, &MediaControls::updateLoopActions);
    connect(&player_, &Player::mediaChanged, this, &MediaControls::updateVideoActions);
    connect(&player_, &Player::videoTransformChanged, this, &MediaControls::updateVideoActions);
    connect(&video_, &VideoWidget::viewChanged, this, &MediaControls::updateReferenceActions);
    connect(&video_, &QOpenGLWidget::frameSwapped, this, [this] {
        if (captures_->canCaptureViewport() != captureReady_) updateVideoActions();
    });
    using Id = PlayerActions::Id;
    audioTracks_ = window.findChild<QMenu *>("audioTracksMenu");
    subtitleTracks_ = window.findChild<QMenu *>("subtitleTracksMenu");
    audioTrackActions_ = new QActionGroup(audioTracks_);
    subtitleTrackActions_ = new QActionGroup(subtitleTracks_);
    auto *audioDelay = window.findChild<QMenu *>("audioDelayMenu");
    audioDelay_ = numberControl(audioDelay, "audio-delay", "audioDelaySpin", -3600, 3600,
        QStringLiteral("秒数，正值表示音频较晚"));
    actions_.addMenuActions(*audioDelay, {Id::AudioDelayLess, Id::AudioDelayMore, Id::AudioDelayReset});
    auto *subtitleDelay = window.findChild<QMenu *>("subtitleDelayMenu");
    subDelay_ = numberControl(subtitleDelay, "sub-delay", "subDelaySpin", -3600, 3600,
        QStringLiteral("秒数，正值表示字幕较晚"));
    actions_.addMenuActions(*subtitleDelay, {Id::SubDelayLess, Id::SubDelayMore, Id::SubDelayReset});
    auto *subtitleScale = window.findChild<QMenu *>("subtitleScaleMenu");
    subScale_ = numberControl(subtitleScale, "sub-scale", "subScaleSpin", .5, 2,
        QStringLiteral("字体比例，ASS 保留自带样式"));
    actions_.addMenuActions(*subtitleScale, {Id::SubScaleUp, Id::SubScaleDown, Id::SubScaleReset});
    for (auto *menu : {audioDelay, subtitleDelay, subtitleScale}) {
        auto *availability = menu->actions().last();
        const auto sync = [menu, availability] { menu->menuAction()->setEnabled(availability->isEnabled()); };
        connect(availability, &QAction::changed, menu, sync);
        sync();
    }
    rateMenu_ = window.findChild<QMenu *>("rateMenu");
    chaptersMenu_ = window.findChild<QMenu *>("chaptersMenu");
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

QDoubleSpinBox *MediaControls::numberControl(QMenu *menu, const QString &property, const QString &name, double minimum, double maximum, const QString &description)
{
    auto *action = new QWidgetAction(menu); auto *widget = new QWidget; auto *layout = new QVBoxLayout(widget);
    auto *title = new QLabel(description); title->setWordWrap(true); title->setMaximumWidth(300); layout->addWidget(title);
    auto *spin = new QDoubleSpinBox; spin->setObjectName(name); spin->setAccessibleName(description); spin->setRange(minimum,maximum);
    spin->setDecimals(property == "sub-scale" ? 1 : 3); spin->setSingleStep(.1); spin->setKeyboardTracking(false); layout->addWidget(spin);
    connect(spin,&QDoubleSpinBox::valueChanged,this,[this,property](double value) { player_.setMediaProperty(property,value); });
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
        connect(action,&QAction::triggered,this,[this,type,id=track.id,generation] { player_.selectTrack(type,id,generation); refresh(); });
    }
    if (menu->actions().isEmpty()) { auto *empty = menu->addAction(type == "audio" ? QStringLiteral("没有可用音轨") : QStringLiteral("没有可用字幕")); empty->setEnabled(false); }
}
void MediaControls::refresh()
{
    const bool loaded = player_.state() == Player::State::Loaded;
    int audio = 0, subs = 0; for (const auto &track : player_.tracks()) { audio += track.type == "audio"; subs += track.type == "sub"; }
    audioTracks_->menuAction()->setEnabled(loaded && audio > 0);
    subtitleTracks_->menuAction()->setEnabled(loaded && subs > 0);
    for (auto id : {PlayerActions::AudioDelayLess,PlayerActions::AudioDelayMore,PlayerActions::AudioDelayReset}) actions_.get(id)->setEnabled(loaded && audio > 0);
    actions_.get(PlayerActions::AudioNext)->setEnabled(loaded && audio > 1);
    actions_.get(PlayerActions::SubLoad)->setEnabled(loaded);
    actions_.get(PlayerActions::SubNext)->setEnabled(loaded && subs > 1);
    for (auto id : {PlayerActions::SubToggle,PlayerActions::SubDelayLess,PlayerActions::SubDelayMore,PlayerActions::SubDelayReset,PlayerActions::SubScaleUp,PlayerActions::SubScaleDown,PlayerActions::SubScaleReset}) actions_.get(id)->setEnabled(loaded && subs > 0);
    actions_.get(PlayerActions::SubToggle)->setChecked(player_.mediaProperty("sub-visibility").toBool());
    const double speed = player_.mediaProperty("speed").toDouble();
    for (auto [id,rate] : rates) { actions_.get(id)->setEnabled(loaded || player_.recovering()); actions_.get(id)->setChecked(std::abs(rate-speed) < .0001); }
    for (auto id : {PlayerActions::RateLess,PlayerActions::RateMore,PlayerActions::Pitch}) actions_.get(id)->setEnabled(loaded || player_.recovering());
    actions_.get(PlayerActions::Pitch)->setChecked(player_.mediaProperty("audio-pitch-correction").toBool());
    rateMenu_->setTitle(QStringLiteral("倍速 · %1×").arg(speed,0,'f',2));
    rateMenu_->menuAction()->setEnabled(loaded || player_.recovering());
    bar_.setPlaybackRate(speed, loaded || player_.recovering());
    updateVideoActions();
    updateLoopActions();
    actions_.get(PlayerActions::MediaInfo)->setEnabled(!player_.path().isEmpty()); actions_.get(PlayerActions::FileLocation)->setEnabled(QFileInfo::exists(player_.path()));
    actions_.get(PlayerActions::AlwaysOnTop)->setChecked(window_.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    for (auto [spin,name,enabled] : {std::tuple{audioDelay_,QString("audio-delay"),loaded && audio > 0}, {subDelay_,QString("sub-delay"),loaded && subs > 0}, {subScale_,QString("sub-scale"),loaded && subs > 0}}) {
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
    actions_.get(PlayerActions::CaptureSource)->setEnabled(captureReady_);
    for (auto id : {PlayerActions::CaptureViewport, PlayerActions::CopyViewport})
        actions_.get(id)->setEnabled(captureReady_ || captures_->shownReference());
    updateFrameActions();
    updateReferenceActions();
}

void MediaControls::updateReferenceActions()
{
    auto *toggle = actions_.get(PlayerActions::ToggleReferenceFrame);
    const bool showing = captures_->shownReference() != nullptr;
    toggle->setEnabled(captures_->hasReference() && !video_.fullViewPreviewActive());
    toggle->setChecked(showing);
    toggle->setText(showing ? QStringLiteral("返回当前画面") : QStringLiteral("查看参考帧"));
    actions_.get(PlayerActions::PinReferenceFrame)->setEnabled(captures_->canPinReference());
    actions_.get(PlayerActions::ClearReferenceFrame)->setEnabled(captures_->hasReference());
}

void MediaControls::updateReferenceDisplay()
{
    if (const auto *reference = captures_->shownReference()) {
        surface_.setReferenceFrame(reference->image,
            QStringLiteral("正在查看参考帧 · %1").arg(PlaybackDialogs::timestamp(reference->position)));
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
    const auto path = QFileDialog::getOpenFileName(owner(window_),QStringLiteral("加载外挂字幕"),{},QStringLiteral("字幕 (*.srt *.ass *.ssa *.vtt);;所有文件 (*)"));
    if (!path.isEmpty()) player_.addSubtitle(path);
}
void MediaControls::setAlwaysOnTop(bool enabled)
{
    actions_.get(PlayerActions::AlwaysOnTop)->setChecked(enabled);
    if (window_.windowFlags().testFlag(Qt::WindowStaysOnTopHint) == enabled) return;
    if (!window_.isVisible()) {
        window_.setWindowFlag(Qt::WindowStaysOnTopHint, enabled);
        emit alwaysOnTopChanged();
        return;
    }
    const auto state = window_.windowState(); const auto normal = window_.normalGeometry(); QPointer<QWidget> focus = QApplication::focusWidget();
    // On Windows changing the native flags exits fullscreen. Leave it explicitly
    // first so showFullScreen() performs a real transition after the flags change.
    if (state.testFlag(Qt::WindowFullScreen)) window_.setWindowState(state & ~Qt::WindowFullScreen);
    window_.setWindowFlag(Qt::WindowStaysOnTopHint, enabled);
    if (state.testFlag(Qt::WindowFullScreen)) window_.showFullScreen();
    else if (state.testFlag(Qt::WindowMaximized)) window_.showMaximized();
    else { window_.setGeometry(normal); window_.showNormal(); }
    if (focus) focus->setFocus(); refresh();
    emit alwaysOnTopChanged();
}
QVariantMap MediaControls::information() const
{
    const QFileInfo file(player_.path()); const auto video = player_.mediaProperty("video-params").toMap(), audio = player_.mediaProperty("audio-params").toMap();
    QVariantMap values{{QStringLiteral("文件"),player_.path()},{QStringLiteral("大小（字节）"),file.exists() ? QVariant(file.size()) : QVariant()},
        {QStringLiteral("容器"),player_.mediaProperty("file-format")},{QStringLiteral("视频编码/解码器"),player_.mediaProperty("video-codec")},
        {QStringLiteral("音频编码"),player_.mediaProperty("audio-codec-name")},{QStringLiteral("容器帧率"),player_.mediaProperty("container-fps")},
        {QStringLiteral("视频宽度"),video.value("w")},{QStringLiteral("视频高度"),video.value("h")},{QStringLiteral("像素格式"),video.value("pixelformat")},
        {QStringLiteral("色彩基色"),video.value("primaries")},{QStringLiteral("传递函数"),video.value("gamma")},{QStringLiteral("色彩矩阵"),video.value("colormatrix")},
        {QStringLiteral("采样率"),audio.value("samplerate")},{QStringLiteral("声道"),audio.value("hr-channels")},{QStringLiteral("倍速"),player_.mediaProperty("speed")},
        {QStringLiteral("音频延迟"),player_.mediaProperty("audio-delay")},{QStringLiteral("字幕延迟"),player_.mediaProperty("sub-delay")}};
    return values;
}
void MediaControls::showInformation()
{
    QDialog dialog(owner(window_)); dialog.setObjectName("mediaInfoDialog"); dialog.setWindowTitle(QStringLiteral("媒体信息"));
    auto *layout = new QVBoxLayout(&dialog); auto *table = new QTableWidget(0,2); table->setObjectName("mediaInfoTable");
    table->setHorizontalHeaderLabels({QStringLiteral("属性"),QStringLiteral("实际值")}); table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAccessibleName(QStringLiteral("当前媒体实际信息")); table->verticalHeader()->hide(); table->horizontalHeader()->setStretchLastSection(true); layout->addWidget(table);
    const auto update = [this,table] { const auto values = information(); table->setRowCount(values.size()); int row = 0;
        for (auto it = values.begin(); it != values.end(); ++it,++row) { table->setItem(row,0,new QTableWidgetItem(it.key())); table->setItem(row,1,new QTableWidgetItem(known(it.value()))); } table->resizeColumnToContents(0); };
    connect(&player_,&Player::detailsChanged,&dialog,update); update();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close); layout->addWidget(buttons); connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    dialog.resize(720,560); dialog.exec();
}
