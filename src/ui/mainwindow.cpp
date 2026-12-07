#include "mainwindow.h"
#include "buildinfo.h"
#include "controlbar.h"
#include "controlwindow.h"
#include "playeractions.h"
#include "playermenu.h"
#include "playbackdialogs.h"
#include "theme.h"
#include "videosurface.h"
#include "videowidget.h"
#include "playlistcontroller.h"
#include "playlistpanel.h"
#include "playlisthost.h"
#include "folderscanner.h"
#include "mediacontrols.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QCursor>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QSplitter>
#include <QListView>
#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QUrl>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QToolButton>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QWindow>
#include <QScopedValueRollback>
#include <QtMath>
#include <windows.h>
#include <windowsx.h>

#include <cmath>
#include <utility>

namespace {
const auto playlistFileFilter = QStringLiteral("本地片单 (*.m3u8)");

class WindowTitle final : public QLabel
{
public:
    WindowTitle() { setContentsMargins(iconSize + 6, 0, 0, 0); }

    void setTitle(const QString &title)
    {
        setToolTip(title);
        setAccessibleName(title);
        updateText();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QLabel::paintEvent(event);
        if (width() < iconSize) return;
        QPainter painter(this);
        windowIcon().paint(&painter, 0, (height() - iconSize) / 2, iconSize, iconSize);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        updateText();
    }

private:
    static constexpr int iconSize = 20;
    void updateText() { setText(fontMetrics().elidedText(toolTip(), Qt::ElideMiddle, contentsRect().width())); }
};

void showMultiplier(QLabel *label, const QString &caption, double value, bool room)
{
    label->setText(QStringLiteral("%1 %2×").arg(caption).arg(value, 0, 'f', 2));
    label->setVisible(room && value > 0 && std::abs(value - 1) >= .005);
}

constexpr int topBarDetailsWidth = 540;
constexpr int topBarActionsWidth = 272;
}

MainWindow::MainWindow(Player &player, QWidget *parent) : QMainWindow(parent), player_(player)
{
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowMinMaxButtonsHint | Qt::WindowSystemMenuHint);
    auto uiFont = font();
    if (uiFont.pointSizeF() < 10) { uiFont.setPointSizeF(10); setFont(uiFont); }
    auto *theme = new Theme::Controller(*qApp, this);
    auto *central = new QWidget; setCentralWidget(central);
    auto *layout = new QVBoxLayout(central); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(0);
    video_ = new VideoWidget(player.handle()); video_->setObjectName("videoWidget");
    video_->setAccessibleName(QStringLiteral("视频画面"));
    splitter_ = new QSplitter(Qt::Horizontal, central); splitter_->setObjectName("playerSplitter"); layout->addWidget(splitter_);
    splitter_->setChildrenCollapsible(false);
    surface_ = new VideoSurface(video_, splitter_); splitter_->addWidget(surface_);
    actions_ = new PlayerActions(*this, *video_, *surface_);
    surface_->setOpenAction(actions_->get(PlayerActions::Open));
    controls_ = new ControlBar(*actions_, surface_); surface_->setControls(controls_);
    auto *menu = setupTopBar();
    setupPlaylist();
    setAcceptDrops(true); surface_->setMouseTracking(true);
    hideTimer_.setSingleShot(true); hideTimer_.setInterval(2500);
    connect(&hideTimer_, &QTimer::timeout, this, &MainWindow::hideControls);
    qApp->installEventFilter(this);
    connect(actions_, &PlayerActions::invoked, this, &MainWindow::revealControls);
    connect(theme, &Theme::Controller::applied, this, [this] {
        actions_->refreshIcons(); controls_->refreshIcons(); menuButton_->setIcon(Theme::icon("ellipsis", palette()));
    });

    const auto action = [this](PlayerActions::Id id) { return actions_->get(id); };
    connect(action(PlayerActions::Open), &QAction::triggered, this, &MainWindow::openFile);
    connect(action(PlayerActions::Retry), &QAction::triggered, this, [this] { if (playlist_->model().currentId()) playlist_->replay(); else if (!path_.isEmpty()) player_.openFile(path_); });
    connect(action(PlayerActions::PlayPause), &QAction::triggered, this, [this] {
        if (state_ == Player::State::Idle && !path_.isEmpty()) player_.skipNextResume();
        if (state_ == Player::State::Loaded) player_.togglePaused();
        else if (playlist_->model().currentId()) playlist_->replay();
        else if (playlist_->model().rowCount()) playlist_->play(panel_->selectedId() ? panel_->selectedId() : playlist_->model().idAt(0));
        else if (!path_.isEmpty()) player_.openFile(path_);
    });
    connect(action(PlayerActions::ResetView), &QAction::triggered, video_, &VideoWidget::resetView);
    connect(action(PlayerActions::Stop), &QAction::triggered, &player_, &Player::stop);
    connect(actions_, &PlayerActions::seekRelativeRequested, &player_, &Player::seekRelative);
    connect(action(PlayerActions::SeekStart), &QAction::triggered, this, [this] { player_.seek(0); });
    connect(action(PlayerActions::SeekEnd), &QAction::triggered, this, [this] { player_.seek(player_.lastPosition()); });
    connect(action(PlayerActions::SeekGoto), &QAction::triggered, this, &MainWindow::gotoTime);
    connect(action(PlayerActions::VolumeUp), &QAction::triggered, this, [this] { player_.setVolume(player_.volumeTarget() + 5); });
    connect(action(PlayerActions::VolumeDown), &QAction::triggered, this, [this] { player_.setVolume(player_.volumeTarget() - 5); });
    connect(action(PlayerActions::Mute), &QAction::triggered, &player_, &Player::toggleMuted);
    connect(action(PlayerActions::InputMode), &QAction::triggered, this, [this] {
        actions_->get(actions_->get(PlayerActions::FeatureMode)->isChecked() ? PlayerActions::StandardMode : PlayerActions::FeatureMode)->trigger();
    });
    connect(action(PlayerActions::ZoomIn), &QAction::triggered, this, [this] { video_->zoomSteps(1); });
    connect(action(PlayerActions::ZoomOut), &QAction::triggered, this, [this] { video_->zoomSteps(-1); });
    connect(action(PlayerActions::Shortcuts), &QAction::triggered, this, &MainWindow::showShortcuts);
    connect(action(PlayerActions::Fullscreen), &QAction::triggered, this, &MainWindow::toggleFullscreen);
    connect(action(PlayerActions::Escape), &QAction::triggered, this, [this] {
        if (QApplication::activeWindow() == playlistHost_->window()) return;
        if (controls_->cancelSeekPreview() || video_->cancelInput()) { revealControls(); return; }
        if (playlistHost_->dismissOverlay()) return;
        if (isImmersiveFullscreen()) toggleFullscreen();
    });
    connect(action(PlayerActions::FeatureMode), &QAction::triggered, video_, [this] {
        video_->setInputMode(VideoWidget::InputMode::Feature);
        video_->setFocus();
        surface_->showOsd("mode", QStringLiteral("缩放拖动：滚轮放大，左键拖动"), 2000);
    });
    connect(action(PlayerActions::StandardMode), &QAction::triggered, video_, [this] {
        video_->setInputMode(VideoWidget::InputMode::Standard);
        video_->setFocus();
        surface_->showOsd("mode", QStringLiteral("常规播放：滚轮调音量，双击播放或暂停，拖动窗口"), 2000);
    });
    connect(action(PlayerActions::Quit), &QAction::triggered, this, &QWidget::close);
    connect(action(PlayerActions::About), &QAction::triggered, this, [this] {
        QWidget *owner = QApplication::activeWindow() ? QApplication::activeWindow() : this;
        QString gitCommit = QString::fromLatin1(buildInfo.gitCommit);
        if (gitCommit.isEmpty())
            gitCommit = QStringLiteral("未知");
        else if (buildInfo.gitDirty)
            gitCommit += QStringLiteral("（有未提交改动）");
        const QString mpvVersion = player_.runtimeVersion().isEmpty()
            ? QStringLiteral("libmpv（版本未知）") : player_.runtimeVersion();
        const auto text = QStringLiteral("zopana %1\n本地视频播放与画面细节观察\n\n"
                                         "Git 提交：%2\n构建时间：%3\n"
                                         "Qt Widgets %4 · %5\n图标：Lucide（ISC / Feather MIT）")
            .arg(QString::fromLatin1(buildInfo.version), gitCommit, QString::fromLatin1(buildInfo.buildTime),
                 QString::fromLatin1(qVersion()), mpvVersion);
        const auto aboutText = text.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>"))
            + QStringLiteral("<br><br>Copyright © 2026 perillaroc<br>"
                             "项目主页 <a href=\"https://github.com/perillaroc/zopana\">github.com/perillaroc/zopana</a>");
        QMessageBox dialog(QMessageBox::NoIcon, QStringLiteral("关于 zopana"), aboutText, QMessageBox::Close, owner);
        dialog.setTextFormat(Qt::RichText);
        dialog.setTextInteractionFlags(Qt::TextBrowserInteraction | Qt::TextSelectableByKeyboard);
        dialog.setIconPixmap(windowIcon().pixmap(QSize(48, 48), owner->devicePixelRatioF()));
        auto *licenses = dialog.addButton(actions_->get(PlayerActions::Licenses)->text(), QMessageBox::ActionRole);
        licenses->setObjectName("aboutLicenses");
        dialog.exec();
        if (dialog.clickedButton() == licenses) showLicenses();
    });
    connect(action(PlayerActions::Licenses), &QAction::triggered, this, &MainWindow::showLicenses);

    setupMenus(*menu);
    const auto rotate = [this](int step) {
        player_.setMediaProperty("video-rotate", player_.userVideoRotation() + step);
    };
    connect(action(PlayerActions::RotateNext), &QAction::triggered, this, [rotate] { rotate(90); });
    connect(action(PlayerActions::RotatePrevious), &QAction::triggered, this, [rotate] { rotate(-90); });
    connect(action(PlayerActions::RotateReset), &QAction::triggered, this, [this] { player_.setMediaProperty("video-rotate", 0); });
    connect(action(PlayerActions::Scale100), &QAction::triggered, video_, &VideoWidget::resetView);
    for (int i = 0; i < 5; ++i) {
        connect(action(PlayerActions::Id(PlayerActions::Scale50 + i)), &QAction::triggered, this, [this, i] {
            scheduleVideoResize(i == 4 ? 0.0 : .5 * (i + 1));
        });
    }
    videoResizeTimer_.setSingleShot(true);
    connect(&videoResizeTimer_, &QTimer::timeout, this, &MainWindow::resizeForVideo);
    playlistDockExtent_ = playlistHost_->dockExtent();
    connect(playlistHost_, &PlaylistHost::changed, this, [this] {
        const int extent = playlistHost_->dockExtent();
        if (std::exchange(playlistDockExtent_, extent) == extent) return;
        if (sizePolicy_ == WindowSizePolicy::LastGeometry) playlistHost_->clearVideoSizing();
        else scheduleVideoResize();
    });
    connect(video_, &VideoWidget::windowMoveRequested, this, [this] {
        if (auto *handle = windowHandle(); handle && !isFullScreen()) handle->startSystemMove();
    });
    connect(video_, &VideoWidget::viewChanged, this, &MainWindow::updateFraming);
    connect(video_, &VideoWidget::zoomChanged, this, [this](double scale) {
        surface_->showOsd("zoom", QStringLiteral("画面 %1×").arg(scale, 0, 'f', 2));
    });
    connect(video_, &VideoWidget::rendererReadyChanged, &player_, &Player::setRendererReady);
    connect(video_, &VideoWidget::playbackToggleRequested, this, [this] {
        if (actions_->get(PlayerActions::PlayPause)->isEnabled()) actions_->get(PlayerActions::PlayPause)->trigger();
    });
    connect(video_, &VideoWidget::volumeStepsRequested, this, [this](double steps) { if (audioAvailable_) player_.setVolume(player_.volumeTarget() + 5 * steps); });
    connect(controls_, &ControlBar::seekRequested, &player_, &Player::seekFrom);
    connect(controls_, &ControlBar::volumeRequested, &player_, &Player::setVolume);
    connect(&player_, &Player::mediaChanged, this, &MainWindow::updateMedia);
    connect(&player_, &Player::fileOpening, this, [this] {
        controls_->cancelSeekPreview(); video_->cancelInput(); surface_->dismissOsd(); zoomLabel_->hide(); fitButton_->hide();
    });
    connect(&player_, &Player::detailsChanged, this, [this] {
        updateRateLabel();
        if (actions_->get(PlayerActions::SeekGoto)->isEnabled() != player_.canSeek()) updateTimeline();
    });
    connect(&player_, &Player::durationChanged, this, [this](double seconds) {
        if (state_ == Player::State::Loaded) { durationSeconds_ = seconds; updateTimeline(); }
    });
    connect(&player_, &Player::positionChanged, this, [this](double seconds) {
        if (state_ == Player::State::Loaded) { position_ = seconds; controls_->setTimeline(position_, durationSeconds_, player_.canSeek()); }
    });
    connect(&player_, &Player::seekableChanged, this, &MainWindow::updateTimeline);
    connect(&player_, &Player::pausedChanged, this, [this](bool paused) { paused_ = paused; updatePresentation(); });
    connect(&player_, &Player::volumeChanged, this, [this](double volume) {
        controls_->setVolume(volume);
        if (audioAvailable_) surface_->showOsd("audio", QStringLiteral("%1 · 音量 %2%").arg(player_.muted() ? QStringLiteral("静音") : QStringLiteral("有声")).arg(qRound(volume)));
    });
    connect(&player_, &Player::mutedChanged, this, [this](bool muted) {
        actions_->setMuted(muted); controls_->setMuted(muted);
        if (audioAvailable_) surface_->showOsd("audio", muted ? QStringLiteral("已静音") : QStringLiteral("已取消静音"));
    });
    connect(&player_, &Player::audioAvailableChanged, this, [this](bool available) {
        audioAvailable_ = available; actions_->setAudioAvailable(available); controls_->setAudioAvailable(available);
        if (actions_->get(PlayerActions::SeekGoto)->isEnabled() != player_.canSeek()) updateTimeline();
    });
    connect(&player_, &Player::seekRequested, this, [this](double target) { surface_->showOsd("seek", QStringLiteral("定位 %1").arg(PlaybackDialogs::timestamp(target))); });
    connect(&player_, &Player::subtitleLoaded, this, [this](const QString &path) { surface_->showOsd("subtitle", QStringLiteral("已加载字幕：%1").arg(QFileInfo(path).fileName()), 2000); });
    connect(&player_, &Player::videoSizeChanged, this, [this](QSize size) {
        if (state_ != Player::State::Loaded) return;
        const bool resized = videoSize_ != size;
        videoSize_ = size;
        video_->setVideoSize(size, player_.videoRotation());
        updatePresentation();
        if (resized) scheduleVideoResize();
    });
    connect(&player_, &Player::videoTransformChanged, this, &MainWindow::updateRotation);
    connect(&player_, &Player::commandError, this, [this](const QString &message) {
        surface_->showOsd("error", QStringLiteral("操作失败：%1").arg(message), 3000);
    });
    setMinimumSize(208, 128);
    auto *mediaControls = new MediaControls(player_,*actions_,*video_,*surface_,*controls_,*this);
    new ControlWindow(*this, player_, *actions_, *video_, mediaControls->chapterMenu());
    const QSize available = QGuiApplication::primaryScreen()->availableGeometry().size();
    resize(QSize(1120, 720).boundedTo(available * .9).expandedTo(minimumSize()));
    actions_->setAudioAvailable(false); controls_->setAudioAvailable(false);
    updateMedia(Player::State::Idle, {}, {});
    updateRotation();
    video_->setFocus();
}

bool MainWindow::videoContextValid() const { return video_->isValid(); }

PlayerMenu *MainWindow::setupTopBar()
{
    topBar_ = new QWidget(centralWidget());
    topBar_->setObjectName("playerTopBar");
    topBar_->setAttribute(Qt::WA_StyledBackground);
    topBar_->setBackgroundRole(QPalette::Button);
    topBar_->setAutoFillBackground(true);
    topBar_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    topBar_->setFixedHeight(38);
    auto *row = new QHBoxLayout(topBar_);
    row->setContentsMargins(8, 3, 8, 3);
    row->setSpacing(4);
    auto makeButton = [row](const QString &name) {
        auto *button = new QToolButton;
        button->setObjectName(name);
        button->setMinimumSize(32, 32);
        button->setIconSize({16, 16});
        button->setFocusPolicy(Qt::StrongFocus);
        row->addWidget(button);
        return button;
    };
    auto actionButton = [this, makeButton](const QString &name, PlayerActions::Id id, Qt::ToolButtonStyle style) {
        auto *button = makeButton(name);
        auto *action = actions_->get(id);
        button->setDefaultAction(action);
        button->setToolButtonStyle(style);
        const auto sync = [button, action] { button->setAccessibleName(action->text()); };
        connect(action, &QAction::changed, button, sync);
        sync();
        return button;
    };

    menuButton_ = makeButton("moreButton");
    menuButton_->setAccessibleName(QStringLiteral("主菜单"));
    menuButton_->setToolTip(menuButton_->accessibleName());
    menuButton_->setIcon(Theme::icon("ellipsis", palette()));
    auto *menu = new PlayerMenu(menuButton_);
    menu->setObjectName("playerMenu");
    menu->setAccessibleName(QStringLiteral("主菜单"));
    menuButton_->setMenu(menu);
    menuButton_->setPopupMode(QToolButton::InstantPopup);

    title_ = new WindowTitle;
    title_->setObjectName("windowTitleLabel");
    title_->setTextFormat(Qt::PlainText);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(title_, 1);
    modeButton_ = makeButton("inputModeButton");
    modeButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto *toggle = actions_->get(PlayerActions::InputMode);
    auto *feature = actions_->get(PlayerActions::FeatureMode);
    auto *standard = actions_->get(PlayerActions::StandardMode);
    const auto updateMode = [modeButton = modeButton_, toggle, feature, standard] {
        const auto *current = feature->isChecked() ? feature : standard;
        modeButton->setText(current->text());
        modeButton->setIcon(current->icon());
        modeButton->setToolTip(toggle->toolTip() + '\n' + current->statusTip());
        modeButton->setAccessibleName(current->text());
        modeButton->setAccessibleDescription(modeButton->toolTip());
    };
    connect(modeButton_, &QToolButton::clicked, toggle, &QAction::trigger);
    for (auto *action : {toggle, feature, standard}) connect(action, &QAction::changed, modeButton_, updateMode);
    updateMode();

    fitButton_ = actionButton("resetViewButton", PlayerActions::ResetView, Qt::ToolButtonIconOnly);
    fitButton_->setFixedWidth(32);
    fitButton_->hide();
    zoomLabel_ = new QLabel;
    zoomLabel_->setObjectName("zoomLabel");
    rateLabel_ = new QLabel;
    rateLabel_->setObjectName("rateLabel");
    for (auto *label : {zoomLabel_, rateLabel_}) { row->addWidget(label); label->hide(); }

    fullscreenButton_ = actionButton("fullscreenButton", PlayerActions::Fullscreen, Qt::ToolButtonIconOnly);
    fullscreenButton_->setFixedWidth(32);
    minimize_ = makeButton("windowMinimizeButton");
    maximize_ = makeButton("windowMaximizeButton");
    close_ = makeButton("windowCloseButton");
    QFont glyphFont(QStringLiteral("Segoe MDL2 Assets"));
    glyphFont.setPixelSize(12);
    for (auto *button : {minimize_, maximize_, close_}) {
        button->setFont(glyphFont);
        button->setFixedWidth(36);
    }
    minimize_->setText(QStringLiteral("\uE921"));
    minimize_->setAccessibleName(QStringLiteral("最小化"));
    minimize_->setToolTip(minimize_->accessibleName());
    close_->setText(QStringLiteral("\uE8BB"));
    close_->setAccessibleName(QStringLiteral("关闭"));
    close_->setToolTip(close_->accessibleName());
    connect(minimize_, &QToolButton::clicked, this, &QWidget::showMinimized);
    connect(maximize_, &QToolButton::clicked, this, &MainWindow::toggleMaximize);
    connect(close_, &QToolButton::clicked, this, &QWidget::close);
    updateWindowButtons();
    static_cast<QVBoxLayout *>(centralWidget()->layout())->insertWidget(0, topBar_);
    return menu;
}

void MainWindow::setupMenus(PlayerMenu &menu)
{
    using Id = PlayerActions::Id;
    menu.addAction(actions_->get(Id::Open));
    auto *file = menu.submenu(QStringLiteral("文件"), "fileMenu", "file-text");
    file->submenu(QStringLiteral("最近文件"), "recentFilesMenu");
    file->addAction(actions_->get(Id::Retry));
    file->addSeparator();
    actions_->addMenuActions(*file, {Id::FileLocation, Id::MediaInfo});

    menu.addSeparator();
    auto *play = menu.submenu(QStringLiteral("播放"), "playMenu", "play");
    actions_->addMenuActions(*play, {Id::PlayPause, Id::Stop, Id::Previous, Id::Next});
    play->addSeparator();
    auto *seek = play->submenu(QStringLiteral("定位"), "seekMenu");
    actions_->addMenuActions(*seek, {Id::BackSmall, Id::ForwardSmall, Id::BackMedium, Id::ForwardMedium, Id::BackLarge, Id::ForwardLarge});
    seek->addSeparator();
    actions_->addMenuActions(*seek, {Id::SeekStart, Id::SeekEnd, Id::SeekGoto, Id::UndoSeek});
    seek->followActionAvailability();
    auto *chapters = play->submenu(QStringLiteral("章节"), "chaptersMenu");
    actions_->addMenuActions(*chapters, {Id::PreviousChapter, Id::NextChapter});
    chapters->addSeparator();
    play->submenu(QStringLiteral("倍速"), "rateMenu");
    auto *frames = play->submenu(QStringLiteral("逐帧"), "frameMenu");
    actions_->addMenuActions(*frames, {Id::FrameForward, Id::FrameBackward});
    frames->followActionAvailability();
    auto *loop = play->submenu(QStringLiteral("A–B 循环"), "abLoopMenu");
    actions_->addMenuActions(*loop, {Id::LoopA, Id::LoopB, Id::LoopClear});
    loop->followActionAvailability();
    auto *skip = play->submenu(QStringLiteral("跳略播放"), "skipPlaybackMenu");
    actions_->addMenuActions(*skip, {Id::SkipToggle, Id::SkipIntro, Id::SkipOutro});
    skip->addSeparator();
    skip->addAction(actions_->get(Id::SkipSettings));
    play->addSeparator();
    auto *repeat = play->submenu(QStringLiteral("循环模式"), "repeatModeMenu");
    actions_->addRepeatModeActions(*repeat);
    auto *cycle = actions_->get(Id::RepeatCycle);
    const auto updateRepeatTitle = [repeat, cycle] {
        repeat->setTitle(QStringLiteral("循环模式（%1）").arg(cycle->iconText()));
    };
    connect(cycle, &QAction::changed, repeat, updateRepeatTitle);
    updateRepeatTitle();
    play->addAction(actions_->get(Id::ShuffleToggle));

    auto *picture = menu.submenu(QStringLiteral("画面"), "pictureMenu", "scan");
    actions_->addMenuActions(*picture, {Id::ZoomIn, Id::ZoomOut, Id::ResetView});
    picture->addSeparator();
    auto *mode = picture->submenu(QStringLiteral("鼠标模式"), "inputModeMenu");
    actions_->addMenuActions(*mode, {Id::FeatureMode, Id::StandardMode, Id::InputMode});
    rotationMenu_ = picture->submenu(QStringLiteral("额外旋转（0°）"), "videoRotationMenu");
    actions_->addMenuActions(*rotationMenu_, {Id::RotateNext, Id::RotatePrevious, Id::RotateReset});
    rotationMenu_->followActionAvailability();
    auto *reference = picture->submenu(QStringLiteral("参考帧"), "referenceFrameMenu");
    actions_->addMenuActions(*reference, {Id::PinReferenceFrame, Id::ToggleReferenceFrame, Id::ClearReferenceFrame});
    reference->followActionAvailability();
    picture->addSeparator();
    auto *capture = picture->submenu(QStringLiteral("截图与复制"), "captureMenu");
    actions_->addMenuActions(*capture, {Id::CaptureSource, Id::CaptureViewport, Id::CopyViewport});
    capture->addSeparator();
    actions_->addMenuActions(*capture, {Id::CaptureFolder, Id::CaptureSettings});

    auto *audio = menu.submenu(QStringLiteral("音频"), "audioMenu", "volume-2");
    actions_->addMenuActions(*audio, {Id::Mute, Id::VolumeUp, Id::VolumeDown});
    audio->addSeparator();
    audio->submenu(QStringLiteral("音轨"), "audioTracksMenu");
    audio->addAction(actions_->get(Id::AudioNext));
    audio->submenu(QStringLiteral("音频延迟"), "audioDelayMenu");
    audio->addSeparator();
    audio->addAction(actions_->get(Id::LanguageSettings));
    auto *sub = menu.submenu(QStringLiteral("字幕"), "subtitleMenu", "captions");
    actions_->addMenuActions(*sub, {Id::SubToggle, Id::SubLoad});
    sub->addSeparator();
    sub->submenu(QStringLiteral("字幕轨道"), "subtitleTracksMenu");
    sub->addAction(actions_->get(Id::SubNext));
    sub->submenu(QStringLiteral("字幕延迟"), "subtitleDelayMenu");
    sub->submenu(QStringLiteral("字体缩放"), "subtitleScaleMenu");
    sub->addSeparator();
    sub->addAction(actions_->get(Id::LanguageSettings));

    menu.addSeparator();
    auto *queue = menu.submenu(QStringLiteral("播放列表"), "playlistMenu", "list-ordered");
    actions_->addMenuActions(*queue, {Id::QueuePlay, Id::QueueUp, Id::QueueDown, Id::QueueRemove});
    queue->addSeparator();
    actions_->addMenuActions(*queue, {Id::Add, Id::AddFolder, Id::CancelScan});
    queue->addSeparator();
    auto *sort = actions_->playlistSortMenu(queue);
    queue->addMenu(sort);
    sort->followActionAvailability();
    actions_->addPlaylistFileMenu(*queue);
    queue->addSeparator();
    queue->addAction(actions_->get(Id::QueueClear));
    auto *window = menu.submenu(QStringLiteral("窗口"), "windowMenu", "maximize");
    actions_->addMenuActions(*window, {Id::Fullscreen, Id::AlwaysOnTop});
    auto *sizing = window->submenu(QStringLiteral("窗口大小"), "videoWindowSizeMenu");
    actions_->addMenuActions(*sizing, {Id::Scale50, Id::Scale100, Id::Scale150, Id::Scale200, Id::ScaleFit});
    sizing->followActionAvailability();
    window->addSeparator();
    actions_->addMenuActions(*window, {Id::Playlist, Id::PlaylistMode, Id::ControlWindowToggle});

    menu.addSeparator();
    menu.addAction(actions_->get(Id::Settings));
    auto *help = menu.submenu(QStringLiteral("帮助"), "helpMenu", "info");
    actions_->addMenuActions(*help, {Id::Shortcuts, Id::About, Id::Licenses});
    menu.addSeparator();
    menu.addAction(actions_->get(Id::Quit));
}

void MainWindow::updateTopBarLayout()
{
    modeButton_->setToolButtonStyle(topBar_->width() >= 424 ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    fullscreenButton_->setVisible(topBar_->width() >= topBarActionsWidth);
    updateFraming();
    updateRateLabel();
}

void MainWindow::updateWindowButtons()
{
    const bool maximized = isMaximized() || (isFullScreen() && fullscreenWithControls_);
    maximize_->setText(maximized ? QStringLiteral("\uE923") : QStringLiteral("\uE922"));
    maximize_->setAccessibleName(maximized ? QStringLiteral("还原窗口") : QStringLiteral("最大化"));
    maximize_->setToolTip(maximize_->accessibleName());
    minimize_->setVisible(!isImmersiveFullscreen());
}

void MainWindow::updateFraming()
{
    const bool hasVideo = state_ == Player::State::Loaded && !videoSize_.isEmpty();
    const bool showFit = topBar_->width() >= topBarActionsWidth && hasVideo
        && (video_->zoomScale() != 1 || video_->viewFocus() != QPointF(.5, .5));
    showMultiplier(zoomLabel_, QStringLiteral("缩放"), hasVideo ? video_->zoomScale() : 1,
                   topBar_->width() >= topBarDetailsWidth);
    if (!showFit && fitButton_->hasFocus()) video_->setFocus();
    fitButton_->setVisible(showFit);
}

void MainWindow::updateRateLabel()
{
    showMultiplier(rateLabel_, QStringLiteral("倍速"), state_ == Player::State::Loaded ? player_.mediaProperty("speed").toDouble() : 1,
                   topBar_->width() >= topBarDetailsWidth);
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (!isFullScreen()) enableResizeFrame();
    watchWindowScreen();
}

void MainWindow::enableResizeFrame()
{
    // Keep native sizing and Snap support while the client paints the entire frame.
    const auto hwnd = reinterpret_cast<HWND>(winId());
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (!(style & WS_THICKFRAME)) {
        SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_THICKFRAME);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
    if (eventType == "windows_generic_MSG") {
        const auto &msg = *static_cast<MSG *>(message);
        if (msg.message == WM_ENTERSIZEMOVE) movingWindow_ = true;
        if (msg.message == WM_EXITSIZEMOVE) {
            movingWindow_ = false;
            if (videoResizeDeferred_) scheduleVideoResize();
        }
        if (msg.message == WM_SIZING && !applyingVideoResize_) {
            if (sizePolicy_ == WindowSizePolicy::LastGeometry) {
                cancelVideoResize();
                playlistHost_->clearVideoSizing();
            } else setWindowSizing(WindowSizePolicy::LastGeometry, lastVideoScale_);
        }
        if (msg.message == WM_NCLBUTTONDBLCLK && msg.wParam == HTCAPTION && !isFullScreen()) {
            toggleMaximize();
            *result = 0;
            return true;
        }
        if (msg.message == WM_NCLBUTTONDOWN && msg.wParam == HTMAXBUTTON && maximize_ && maximize_->isVisible()) {
            maximizePressed_ = true;
            maximize_->setDown(true);
            SetCapture(msg.hwnd);
            *result = 0;
            return true;
        }
        if (maximizePressed_ && (msg.message == WM_LBUTTONUP || msg.message == WM_CAPTURECHANGED)) {
            const bool clicked = msg.message == WM_LBUTTONUP && maximize_->rect().contains(maximize_->mapFromGlobal(QCursor::pos()));
            maximizePressed_ = false;
            maximize_->setDown(false);
            if (msg.message == WM_LBUTTONUP) {
                ReleaseCapture();
                if (clicked) maximize_->click();
                *result = 0;
                return true;
            }
        }
        if (msg.message == WM_NCCALCSIZE && msg.wParam && IsZoomed(msg.hwnd)
            && (GetWindowLongPtrW(msg.hwnd, GWL_STYLE) & WS_THICKFRAME)) {
            MONITORINFO monitor{sizeof(MONITORINFO)};
            if (GetMonitorInfoW(MonitorFromWindow(msg.hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
                auto &rect = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg.lParam)->rgrc[0];
                IntersectRect(&rect, &rect, &monitor.rcWork);
                *result = 0;
                return true;
            }
        }
        if (msg.message == WM_NCHITTEST && topBar_ && !isFullScreen()) {
            POINT point{GET_X_LPARAM(msg.lParam), GET_Y_LPARAM(msg.lParam)};
            ScreenToClient(msg.hwnd, &point);
            if (!isMaximized()) {
                RECT client;
                GetClientRect(msg.hwnd, &client);
                const UINT dpi = GetDpiForWindow(msg.hwnd);
                const int border = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                const bool left = point.x < border, right = point.x >= client.right - border;
                const bool top = point.y < border, bottom = point.y >= client.bottom - border;
                if (left || right || top || bottom) {
                    if (left) *result = top ? HTTOPLEFT : bottom ? HTBOTTOMLEFT : HTLEFT;
                    else if (right) *result = top ? HTTOPRIGHT : bottom ? HTBOTTOMRIGHT : HTRIGHT;
                    else *result = top ? HTTOP : HTBOTTOM;
                    return true;
                }
            }
            const QPoint local(qFloor(point.x / devicePixelRatioF()), qFloor(point.y / devicePixelRatioF()));
            const QPoint barPoint = topBar_->mapFrom(this, local);
            if (topBar_->rect().contains(barPoint)) {
                auto *target = topBar_->childAt(barPoint);
                if (target == maximize_) { *result = HTMAXBUTTON; return true; }
                if (!qobject_cast<QToolButton *>(target)) { *result = HTCAPTION; return true; }
            }
        }
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::openFile()
{
    openFiles(false);
}
void MainWindow::openFiles(bool append)
{
    auto *owner = QApplication::activeWindow(); if (!owner) owner = this;
    const auto filter = QStringLiteral("媒体文件 (*.%1);;所有文件 (*)")
        .arg(MediaFiles::mediaExtensions().join(QStringLiteral(" *.")));
    const QStringList paths = QFileDialog::getOpenFileNames(owner, append ? QStringLiteral("添加媒体文件") : QStringLiteral("打开本地媒体"), {},
        filter);
    if (paths.isEmpty()) return;
    ingestPaths(paths, !append);
    if (owner == this) video_->setFocus();
}

QRect MainWindow::windowedGeometry() const
{
    if (isFullScreen() && geometryBeforeFullscreen_.isValid()) return geometryBeforeFullscreen_;
    return isMaximized() || isFullScreen() || isMinimized() ? normalGeometry() : geometry();
}

void MainWindow::updateRotation()
{
    const bool ready = player_.videoTransformReady();
    video_->setVideoTransform(ready ? std::optional{player_.videoTransformVersion()} : std::nullopt);
    if (!ready) return;
    const int degrees = player_.mediaProperty("video-rotate").toInt();
    const auto title = QStringLiteral("额外旋转（%1°）").arg(degrees);
    if (rotationMenu_->title() == title) return;
    surface_->showOsd("rotation", title);
    rotationMenu_->setTitle(title);
}

void MainWindow::setWindowSizing(WindowSizePolicy policy, double scale)
{
    if (sizePolicy_ == policy && lastVideoScale_ == scale) return;
    sizePolicy_ = policy;
    lastVideoScale_ = scale;
    if (policy == WindowSizePolicy::LastGeometry) {
        cancelVideoResize();
        playlistHost_->clearVideoSizing();
    } else {
        scheduleVideoResize();
    }
    emit windowSizingChanged();
}

void MainWindow::watchWindowScreen()
{
    auto *handle = windowHandle();
    if (!handle) return;
    if (watchedWindow_ != handle) {
        disconnect(screenChanged_);
        watchedWindow_ = handle;
        handle->installEventFilter(this);
        screenChanged_ = connect(handle, &QWindow::screenChanged, this, [this] {
            watchWindowScreen();
            scheduleVideoResize();
        });
    }
    if (sizingScreen_ != handle->screen()) {
        disconnect(workAreaChanged_);
        sizingScreen_ = handle->screen();
        if (sizingScreen_) workAreaChanged_ = connect(sizingScreen_, &QScreen::availableGeometryChanged, this, [this] { scheduleVideoResize(); });
    }
}

void MainWindow::scheduleVideoResize(std::optional<double> requestedScale)
{
    if (applyingVideoResize_ || videoSize_.isEmpty()) return;
    if (requestedScale) requestedVideoScale_ = requestedScale;
    if (!requestedVideoScale_ && sizePolicy_ == WindowSizePolicy::LastGeometry) return;
    if (movingWindow_ && !requestedVideoScale_) { videoResizeDeferred_ = true; return; }
    videoResizeTimer_.start(requestedVideoScale_ ? 0 : 40);
}

void MainWindow::cancelVideoResize()
{
    videoResizeTimer_.stop();
    requestedVideoScale_.reset();
    videoResizeDeferred_ = false;
}

void MainWindow::resizeForVideo()
{
    const auto requested = std::exchange(requestedVideoScale_, std::nullopt);
    if (videoSize_.isEmpty() || !isVisible() || (!requested && sizePolicy_ == WindowSizePolicy::LastGeometry)) return;
    if (!requested && (movingWindow_ || isMinimized() || isFullScreen() || isMaximized())) { videoResizeDeferred_ = true; return; }
    videoResizeDeferred_ = false;
    QScopedValueRollback resizing(applyingVideoResize_, true);
    auto *targetScreen = screen();
    if (isFullScreen() || isMaximized() || isMinimized()) {
        showNormal();
        if (targetScreen && screen() != targetScreen) move(targetScreen->availableGeometry().center() - rect().center());
    }
    centralWidget()->layout()->activate();
    const auto area = screen()->availableGeometry();
    const double dpr = windowHandle()->devicePixelRatio();
    const double scale = requested.value_or(sizePolicy_ == WindowSizePolicy::FitWorkArea ? 0.0 : lastVideoScale_);
    const auto solved = solveVideoWindow(videoSize_, dpr, scale, area, frameGeometry(),
        windowHandle()->frameMargins(), minimumSize(), topBar_->height() + controls_->height(),
        playlistHost_->dockExtent(), playlistHost_->dockThreshold());
    playlistHost_->beginVideoSizing(solved.docked);
    setGeometry(solved.client);
    centralWidget()->layout()->activate();
    playlistHost_->endVideoSizing();
    const auto viewport = video_->size();
    const double actual = dpr * qMin(double(viewport.width()) / videoSize_.width(), double(viewport.height()) / videoSize_.height());
    const bool limited = scale > 0 && std::abs(actual - scale) * qMax(videoSize_.width(), videoSize_.height()) > 2;
    if (limited) {
        surface_->showOsd("window-size", QStringLiteral("请求 %1%，受窗口或工作区限制，实际 %2%")
            .arg(qRound(scale * 100)).arg(qRound(actual * 100)));
    } else if (requested) {
        surface_->showOsd("window-size", scale == 0 ? QStringLiteral("窗口已适合工作区") : QStringLiteral("窗口 %1%").arg(qRound(scale * 100)));
    }
    if (requested) video_->setFocus();
}

void MainWindow::toggleFullscreen()
{
    if (!isFullScreen()) {
        enterFullscreen(false);
    } else if (fullscreenWithControls_ || restoreFullscreenWithControls_) {
        restoreFullscreenWithControls_ = fullscreenWithControls_;
        fullscreenWithControls_ = !fullscreenWithControls_;
        updateFullscreenControls();
    } else {
        leaveFullscreen();
    }
    video_->setFocus();
}

void MainWindow::toggleMaximize()
{
    if (isImmersiveFullscreen()) {
        fullscreenWithControls_ = true;
        restoreFullscreenWithControls_ = false;
        updateFullscreenControls();
    } else if (isFullScreen()) {
        leaveFullscreen();
    } else if (isMaximized()) {
        showNormal();
    } else {
        enterFullscreen(true);
    }
    video_->setFocus();
}

void MainWindow::enterFullscreen(bool withControls)
{
    // On Windows, Qt can report a different normal rectangle after the native frame changes.
    geometryBeforeFullscreen_ = windowedGeometry();
    wasMaximized_ = isMaximized();
    fullscreenWithControls_ = withControls;
    restoreFullscreenWithControls_ = false;
    showFullScreen();
}

void MainWindow::leaveFullscreen()
{
    if (wasMaximized_) showMaximized();
    else showNormal();
}

void MainWindow::updateFullscreenControls()
{
    const bool immersive = isImmersiveFullscreen();
    actions_->setFullscreen(immersive);
    updateWindowButtons();
    hideTimer_.stop();
    const bool show = !immersive || state_ == Player::State::Error || surface_->property("resumePending").toBool();
    topBar_->setVisible(show);
    controls_->setVisible(show);
    if (show) {
        unsetCursor();
        if (immersive) hideTimer_.start();
    } else {
        setCursor(Qt::BlankCursor);
    }
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (!actions_) return;
    if (event->type() == QEvent::WindowStateChange) {
        const bool fullscreen = isFullScreen();
        if (!fullscreen && isVisible() && !isMinimized()) enableResizeFrame();
        auto *layout = static_cast<QVBoxLayout *>(centralWidget()->layout());
        if (fullscreen && layout->indexOf(topBar_) >= 0) {
            layout->removeWidget(topBar_);
            topBar_->setGeometry(0, 0, centralWidget()->width(), topBar_->height());
        } else if (!fullscreen && layout->indexOf(topBar_) < 0) layout->insertWidget(0, topBar_);
        surface_->setFullscreen(fullscreen, fullscreen ? topBar_->height() : 0);
        playlistHost_->setFullscreen(fullscreen);
        updateFullscreenControls();
        if (!fullscreen && !isMaximized() && !isMinimized() && videoResizeDeferred_)
            scheduleVideoResize();
    }
    if (event->type() == QEvent::ActivationChange) {
        if (!isActiveWindow()) {
            unsetCursor();
            hideTimer_.stop();
            video_->cancelInput();
            controls_->cancelSeekPreview();
        } else if (isImmersiveFullscreen()) {
            if (topBar_->isVisible() || controls_->isVisible()) hideTimer_.start();
            else setCursor(Qt::BlankCursor);
        }
    }
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange) {
        actions_->refreshIcons(); if (controls_) controls_->refreshIcons();
    }
}

void MainWindow::updateMedia(Player::State state, const QString &path, const QString &error)
{
    state_ = state; path_ = path;
    const QString file = QFileInfo(path).fileName();
    setWindowTitle(file.isEmpty() ? QCoreApplication::applicationName() : file + QStringLiteral(" — ") + QCoreApplication::applicationName());
    static_cast<WindowTitle *>(title_)->setTitle(file.isEmpty() ? QCoreApplication::applicationName() : file);
    updateRateLabel();
    if (state != Player::State::Loaded) {
        cancelVideoResize();
        audioAvailable_ = false; actions_->setAudioAvailable(false); controls_->setAudioAvailable(false);
        controls_->cancelSeekPreview(); video_->cancelInput(); zoomLabel_->hide();
        videoSize_ = {};
        video_->setVideoTransform(std::nullopt);
        video_->setVideoSize({});
    }
    if (state == Player::State::Loading || state == Player::State::Idle || state == Player::State::Error) {
        position_ = 0; durationSeconds_ = 0; paused_ = false;
    } else if (state == Player::State::Ended) position_ = durationSeconds_;
    updateTimeline();
    surface_->setEmptyState(state == Player::State::Idle && file.isEmpty());
    updatePresentation();
    switch (state) {
    case Player::State::Idle:
        if (!file.isEmpty()) surface_->showOsd("playback", QStringLiteral("已停止"));
        break;
    case Player::State::Loading:
        surface_->showOsd("loading", QStringLiteral("正在打开… %1").arg(file), 3000);
        break;
    case Player::State::Loaded:
        surface_->dismissOsd("loading");
        break;
    case Player::State::Ended:
        surface_->showOsd("playback", QStringLiteral("播放完毕"));
        break;
    case Player::State::Error:
        surface_->showOsd("error", QStringLiteral("无法打开文件：%1\n%2").arg(file, error), 4000);
        revealControls();
        break;
    }
}

void MainWindow::updatePresentation()
{
    const bool loaded = state_ == Player::State::Loaded;
    const bool replayable = !path_.isEmpty() && (state_ == Player::State::Ended || state_ == Player::State::Idle);
    actions_->setMediaState(loaded, paused_, replayable, loaded && !videoSize_.isEmpty(), state_ == Player::State::Error);
    if (!loaded && playlist_->model().rowCount() && state_ == Player::State::Idle) actions_->get(PlayerActions::PlayPause)->setEnabled(true);
    actions_->get(PlayerActions::Stop)->setEnabled(loaded || state_ == Player::State::Loading);
    updateFraming();
}

void MainWindow::showLicenses()
{
    QDialog dialog(QApplication::activeWindow() ? QApplication::activeWindow() : this); dialog.setWindowTitle(QStringLiteral("第三方许可 · Lucide"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *text = new QPlainTextEdit; text->setReadOnly(true); text->setAccessibleName(QStringLiteral("Lucide 完整许可"));
    QFile license(":/licenses/lucide.txt");
    if (license.open(QIODevice::ReadOnly)) text->setPlainText(QString::fromUtf8(license.readAll()));
    layout->addWidget(text);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close); layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(720, 500); dialog.exec();
}

void MainWindow::updateTimeline()
{
    const bool enabled = player_.canSeek();
    actions_->setSeekable(enabled);
    controls_->setTimeline(position_, durationSeconds_, enabled);
}

void MainWindow::gotoTime()
{
    auto *owner = QApplication::activeWindow() ? QApplication::activeWindow() : this;
    const auto generation = player_.generation();
    const auto epoch = player_.renderEpoch();
    const auto origin = player_.position();
    if (const auto time = PlaybackDialogs::gotoTime(owner, player_.positionTarget(), durationSeconds_);
        time && generation == player_.generation() && epoch == player_.renderEpoch()) player_.seekFrom(*time, origin);
    if (owner == this) video_->setFocus();
}

void MainWindow::showShortcuts() { PlaybackDialogs::shortcuts(QApplication::activeWindow() ? QApplication::activeWindow() : this, *actions_); }

void MainWindow::revealControls()
{
    if (!isImmersiveFullscreen()) return;
    topBar_->show(); topBar_->raise(); controls_->show(); controls_->raise(); unsetCursor(); hideTimer_.start();
}

bool MainWindow::fullscreenControlsBusy() const
{
    return !isActiveWindow() || QApplication::activePopupWidget() || QApplication::activeModalWidget()
        || controls_->seekPreviewActive() || video_->gestureActive() || playlistHost_->overlayVisible()
        || surface_->property("resumePending").toBool() || state_ == Player::State::Error;
}

QWidget *MainWindow::fullscreenBarAt(QPoint globalPosition) const
{
    const auto point = centralWidget()->mapFromGlobal(globalPosition);
    const auto bounds = centralWidget()->rect();
    if (!bounds.contains(point)) {
        // High-DPI rounding can place the last physical pixel one logical pixel outside the window.
        if (!bounds.adjusted(-1, -1, 1, 1).contains(point)) return nullptr;
        const auto monitor = MonitorFromWindow(reinterpret_cast<HWND>(winId()), MONITOR_DEFAULTTONULL);
        POINT cursor{};
        if (!monitor || !GetCursorPos(&cursor) || MonitorFromPoint(cursor, MONITOR_DEFAULTTONULL) != monitor)
            return nullptr;
    }
    if (point.y() < topBar_->height()) return topBar_;
    if (point.y() >= bounds.height() - controls_->height()) return controls_;
    return nullptr;
}

void MainWindow::updateFullscreenHover(QPoint globalPosition, Qt::MouseButtons buttons)
{
    if (!isImmersiveFullscreen()) return;
    const auto *hoveredBar = fullscreenBarAt(globalPosition);
    const bool canHide = buttons == Qt::NoButton && !fullscreenControlsBusy();
    const auto updateBar = [this, canHide](QWidget *bar, bool hovered) {
        if (hovered) {
            bar->show();
            bar->raise();
        } else if (canHide && bar->isVisible()) {
            const auto *focus = QApplication::focusWidget();
            if (focus && bar->isAncestorOf(focus)) video_->setFocus(Qt::MouseFocusReason);
            bar->hide();
        }
    };
    updateBar(topBar_, hoveredBar == topBar_);
    updateBar(controls_, hoveredBar == controls_);
    unsetCursor();
    hideTimer_.start();
}

void MainWindow::hideControls()
{
    if (!isImmersiveFullscreen()) return;
    auto *focus = QApplication::focusWidget();
    const bool controlFocus = focus && (controls_->isAncestorOf(focus) || topBar_->isAncestorOf(focus));
    const auto *hoveredBar = fullscreenBarAt(QCursor::pos());
    const bool pointerInControls = hoveredBar && hoveredBar->isVisible();
    if (fullscreenControlsBusy() || controlFocus || pointerInControls || QApplication::mouseButtons() != Qt::NoButton) {
        hideTimer_.start(); return;
    }
    topBar_->hide(); controls_->hide(); setCursor(Qt::BlankCursor);
}

bool MainWindow::eventFilter(QObject *object, QEvent *event)
{
    if ((object == video_ || object == surface_) && event->type() == QEvent::ContextMenu) {
        auto *context = static_cast<QContextMenuEvent *>(event);
        const auto point = context->reason() == QContextMenuEvent::Keyboard
            ? video_->mapToGlobal(video_->rect().center()) : context->globalPos();
        const bool onControls = object == surface_ && controls_->isVisible()
            && controls_->rect().contains(controls_->mapFromGlobal(point));
        if (video_->rect().contains(video_->mapFromGlobal(point)) && !onControls) {
            video_->cancelInput();
            video_->setFocus(Qt::PopupFocusReason);
            revealControls();
            // Qt fades the Windows popup by changing its opacity on the GUI thread.
            const bool animated = QApplication::isEffectEnabled(Qt::UI_AnimateMenu);
            if (animated) QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
            menuButton_->menu()->popup(point);
            if (animated) QApplication::setEffectEnabled(Qt::UI_AnimateMenu, true);
            context->accept();
            return true;
        }
    }
    if (object == watchedWindow_ && event->type() == QEvent::DevicePixelRatioChange) scheduleVideoResize();
    if (object == topBar_ && event->type() == QEvent::Resize) updateTopBarLayout();
    auto *widget = qobject_cast<QWidget *>(object);
    if (isFullScreen() && (object == topBar_ || object == title_) && event->type() == QEvent::MouseButtonDblClick
        && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        toggleMaximize();
        return true;
    }
    if (topBar_ && isFullScreen() && widget && widget->window() == this) {
        switch (event->type()) {
        case QEvent::Resize:
            if (widget == centralWidget()) topBar_->resize(centralWidget()->width(), topBar_->height());
            break;
        case QEvent::MouseMove: {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            updateFullscreenHover(mouse->globalPosition().toPoint(), mouse->buttons());
            break;
        }
        case QEvent::Leave:
            if (widget == this) updateFullscreenHover(QCursor::pos(), QApplication::mouseButtons());
            break;
        case QEvent::MouseButtonRelease: {
            if (!isImmersiveFullscreen()) break;
            const auto *mouse = static_cast<QMouseEvent *>(event);
            QWidget *bar = nullptr;
            if (topBar_->isAncestorOf(widget)) bar = topBar_;
            else if (controls_->isAncestorOf(widget)) bar = controls_;
            if (bar && mouse->buttons() == Qt::NoButton
                && !bar->rect().contains(bar->mapFromGlobal(mouse->globalPosition().toPoint()))) {
                // Let the slider finish its drag before deciding whether to hide the bar.
                QTimer::singleShot(0, this, [this] { updateFullscreenHover(QCursor::pos(), QApplication::mouseButtons()); });
            }
            break;
        }
        case QEvent::MouseButtonPress:
        case QEvent::Wheel:
        case QEvent::KeyPress:
            revealControls(); break;
        default: break;
        }
    }
    return QMainWindow::eventFilter(object, event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    event->acceptProposedAction(); revealControls();
    ingestUrls(event->mimeData()->urls(), !event->modifiers().testFlag(Qt::ControlModifier));
}

void MainWindow::setupPlaylist()
{
    playlist_ = new PlaylistController(player_, this); playlist_->setObjectName("playlistController");
    panel_ = new PlaylistPanel(playlist_->model(), *actions_);
    playlistHost_ = new PlaylistHost(*this, *centralWidget(), *splitter_, panel_, *topBar_, *controls_);
    scanner_ = new FolderScanner(this); scanner_->setObjectName("folderScanner");
    actions_->attachPlaylist(*playlistHost_->window(), *panel_->view());
    const auto action = [this](PlayerActions::Id id) { return actions_->get(id); };
    connect(action(PlayerActions::Add), &QAction::triggered, this, [this] { openFiles(true); });
    connect(action(PlayerActions::OpenPlaylistFile), &QAction::triggered, this, [this] { openPlaylistFile(false); });
    connect(action(PlayerActions::AppendPlaylistFile), &QAction::triggered, this, [this] { openPlaylistFile(true); });
    connect(action(PlayerActions::ExportPlaylistFile), &QAction::triggered, this, &MainWindow::exportPlaylistFile);
    connect(action(PlayerActions::AddFolder), &QAction::triggered, this, &MainWindow::addFolder);
    connect(action(PlayerActions::CancelScan), &QAction::triggered, scanner_, &FolderScanner::cancel);
    connect(action(PlayerActions::Previous), &QAction::triggered, playlist_, &PlaylistController::previous);
    connect(action(PlayerActions::Next), &QAction::triggered, playlist_, &PlaylistController::next);
    connect(action(PlayerActions::Playlist), &QAction::triggered, playlistHost_, &PlaylistHost::toggle);
    connect(action(PlayerActions::PlaylistMode), &QAction::triggered, this, [this] { playlistHost_->setDetached(!playlistHost_->detached()); });
    connect(action(PlayerActions::ClosePlaylist), &QAction::triggered, this, [this] { playlistHost_->setVisible(false); });
    connect(action(PlayerActions::QueuePlay), &QAction::triggered, this, [this] { playlist_->play(panel_->selectedId()); });
    connect(action(PlayerActions::QueueRemove), &QAction::triggered, this, [this] { playlist_->remove(panel_->selectedIds()); });
    connect(action(PlayerActions::QueueUp), &QAction::triggered, this, [this] { playlist_->model().moveSelected(panel_->selectedIds(), -1); });
    connect(action(PlayerActions::QueueDown), &QAction::triggered, this, [this] { playlist_->model().moveSelected(panel_->selectedIds(), 1); });
    connect(action(PlayerActions::QueueClear), &QAction::triggered, playlist_, &PlaylistController::clear);
    for (auto repeatMode : {RepeatMode::None, RepeatMode::One, RepeatMode::All})
        connect(actions_->repeatModeAction(repeatMode), &QAction::triggered, this, [this, repeatMode] {
            playlist_->setPlaybackOrder(repeatMode, playlist_->shuffleEnabled());
        });
    connect(action(PlayerActions::OrderRandom), &QAction::triggered, this, [this] {
        playlist_->setPlaybackOrder(RepeatMode::All, true);
    });
    connect(action(PlayerActions::RepeatCycle), &QAction::triggered, playlist_, &PlaylistController::cycleRepeatMode);
    connect(action(PlayerActions::ShuffleToggle), &QAction::triggered, this, [this](bool checked) {
        playlist_->setPlaybackOrder(playlist_->repeatMode(), checked);
    });
    connect(actions_, &PlayerActions::playlistSortRequested, playlist_, &PlaylistController::sortItems);
    connect(action(PlayerActions::SortAgain), &QAction::triggered, this, [this] { playlist_->sortItems(playlist_->lastSort()); });
    connect(action(PlayerActions::ReverseQueue), &QAction::triggered, playlist_, &PlaylistController::reverseItems);
    connect(action(PlayerActions::ShuffleQueue), &QAction::triggered, playlist_, &PlaylistController::shuffleItems);
    connect(action(PlayerActions::CancelSort), &QAction::triggered, playlist_, &PlaylistController::cancelSort);
    connect(playlist_, &PlaylistController::sortChanged, this, [this] {
        actions_->setPlaylistSortState(playlist_->lastSort(), playlist_->model().rowCount());
        panel_->setSortOrder(playlist_->appliedSort());
    });
    connect(playlist_, &PlaylistController::sortProgress, panel_, &PlaylistPanel::setSortProgress);
    connect(playlist_, &PlaylistController::sortProgress, this, [this](int, int total) {
        actions_->get(PlayerActions::CancelSort)->setEnabled(total > 0);
    });
    connect(playlist_, &PlaylistController::changed, this, [this] { updatePlaylistActions(); updatePresentation(); });
    connect(playlist_, &PlaylistController::selectItem, panel_, &PlaylistPanel::select);
    connect(playlist_, &PlaylistController::message, this, [this](const QString &text) { surface_->showOsd("queue", text, 3000); });
    connect(panel_, &PlaylistPanel::selectionChanged, this, &MainWindow::updatePlaylistActions);
    connect(panel_, &PlaylistPanel::playItem, playlist_, &PlaylistController::play);
    connect(panel_, &PlaylistPanel::filesDropped, this, [this](const QList<QUrl> &urls, int row) { ingestUrls(urls, false, row); });
    connect(playlistHost_, &PlaylistHost::changed, this, &MainWindow::updatePlaylistActions);
    connect(&playlist_->model(), &QAbstractItemModel::modelAboutToBeReset, scanner_, &FolderScanner::cancel);
    connect(scanner_, &FolderScanner::busyChanged, panel_, &PlaylistPanel::setScanning);
    connect(scanner_, &FolderScanner::busyChanged, this, [this](bool busy) { actions_->get(PlayerActions::CancelScan)->setEnabled(busy); });
    connect(scanner_, &FolderScanner::canceled, this, [this] { surface_->showOsd("queue", QStringLiteral("已取消文件夹扫描")); });
    connect(scanner_, &FolderScanner::completed, this, [this](const QStringList &paths, int ignored) {
        if (!paths.isEmpty()) { playlist_->addFiles(paths, false); playlistHost_->setVisible(true, false); }
        surface_->showOsd("queue", QStringLiteral("扫描到 %1 个媒体文件，忽略 %2 个其他或不可读文件。").arg(paths.size()).arg(ignored), 3000);
    });
    action(PlayerActions::CancelScan)->setEnabled(false);
    updatePlaylistActions();
}

void MainWindow::updatePlaylistActions()
{
    if (!panel_ || !playlistHost_) return;
    const auto selected = panel_->selectedIds(); const auto &model = playlist_->model();
    actions_->get(PlayerActions::Previous)->setEnabled(playlist_->canPrevious());
    actions_->get(PlayerActions::Next)->setEnabled(playlist_->canNext());
    actions_->setPlaybackOrderState(playlist_->repeatMode(), playlist_->shuffleEnabled());
    actions_->setPlaylistSortState(playlist_->lastSort(), model.rowCount());
    actions_->get(PlayerActions::QueuePlay)->setEnabled(!selected.isEmpty());
    actions_->get(PlayerActions::QueueRemove)->setEnabled(!selected.isEmpty());
    actions_->get(PlayerActions::QueueClear)->setEnabled(model.rowCount() > 0);
    actions_->get(PlayerActions::ExportPlaylistFile)->setEnabled(model.rowCount() > 0);
    bool up = false, down = false;
    if (!panel_->filtered()) {
        for (auto id : selected) {
            const int row = model.rowOf(id);
            up |= row > 0 && !selected.contains(model.idAt(row - 1));
            down |= row + 1 < model.rowCount() && !selected.contains(model.idAt(row + 1));
        }
    }
    actions_->get(PlayerActions::QueueUp)->setEnabled(up); actions_->get(PlayerActions::QueueDown)->setEnabled(down);
    actions_->get(PlayerActions::Playlist)->setChecked(playlistHost_->visible());
    actions_->get(PlayerActions::ClosePlaylist)->setEnabled(playlistHost_->visible());
    auto *mode = actions_->get(PlayerActions::PlaylistMode);
    const bool detached = playlistHost_->detached();
    mode->setText(detached ? QStringLiteral("停靠回主窗口") : QStringLiteral("独立窗口"));
    mode->setProperty("iconName", detached ? "panel-right-open" : "panel-right-close");
    actions_->refreshIcons();
}

void MainWindow::openPlaylistFile(bool append)
{
    auto *owner = QApplication::activeWindow() ? QApplication::activeWindow() : this;
    const auto path = QFileDialog::getOpenFileName(owner, append ? QStringLiteral("追加片单") : QStringLiteral("打开片单"), {}, playlistFileFilter);
    if (!path.isEmpty() && !playlist_->importPlaylist(path, !append).isEmpty()) playlistHost_->setVisible(true, false);
}

void MainWindow::exportPlaylistFile()
{
    auto *owner = QApplication::activeWindow() ? QApplication::activeWindow() : this;
    QFileDialog dialog(owner, QStringLiteral("导出片单"), {}, playlistFileFilter);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("m3u8");
    if (dialog.exec() != QDialog::Accepted) return;
    const auto path = dialog.selectedFiles().value(0);
    if (QFileInfo(path).suffix().compare(QStringLiteral("m3u8"), Qt::CaseInsensitive) != 0) {
        surface_->showOsd("queue", QStringLiteral("请使用 .m3u8 作为片单扩展名。"), 3000);
        return;
    }
    playlist_->exportPlaylist(path);
}

void MainWindow::addFolder()
{
    auto *owner = QApplication::activeWindow() ? QApplication::activeWindow() : this;
    const QString folder = QFileDialog::getExistingDirectory(owner, QStringLiteral("添加文件夹（不含子文件夹）"));
    if (!folder.isEmpty()) { playlistHost_->setVisible(true, false); scanner_->start(folder); }
}

void MainWindow::ingestUrls(const QList<QUrl> &urls, bool replace, int row)
{
    QStringList paths;
    for (const auto &url : urls) {
        if (url.isLocalFile()) paths.append(url.toLocalFile());
    }
    const auto ignored = urls.size() - paths.size();
    if (ignored) surface_->showOsd("drop", QStringLiteral("已跳过 %1 个非本地路径。").arg(ignored), 3000);
    ingestPaths(paths, replace, row);
}

void MainWindow::ingestPaths(const QStringList &paths, bool replace, int row)
{
    if (paths.isEmpty()) return;
    const auto added = replace ? playlist_->openFiles(paths, relatedVideoMode_) : playlist_->addFiles(paths, false, row);
    if (added.isEmpty()) return;
    if (added.size() > 1 || !replace) playlistHost_->setVisible(true, false);
    if (QApplication::activeWindow() == this) video_->setFocus();
}

void MainWindow::setRelatedVideoMode(RelatedVideoMode mode)
{
    if (relatedVideoMode_ == mode) return;
    relatedVideoMode_ = mode;
    playlist_->cancelRelatedScan();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    actions_->get(PlayerActions::ControlWindowToggle)->setChecked(false);
    scanner_->cancel();
    playlist_->cancelRelatedScan();
    playlist_->cancelSort();
    playlistHost_->shutdown();
    QMainWindow::closeEvent(event);
}
