#include "mainwindow.h"
#include "playlist/playlistcontroller.h"
#include "theme.h"
#include "ui/actions/menubuilder.h"
#include "ui/actions/playeractions.h"
#include "ui/actions/playermenu.h"
#include "ui/controls/controlbar.h"
#include "ui/controls/controlwindow.h"
#include "ui/controls/mediacontrols.h"
#include "ui/dialogs/aboutdialog.h"
#include "ui/dialogs/playbackdialogs.h"
#include "ui/playlist/playlistcontrols.h"
#include "ui/playlist/playlisthost.h"
#include "ui/playlist/playlistpanel.h"
#include "ui/window/fullscreencontroller.h"
#include "ui/window/opacityslider.h"
#include "ui/window/resizepreview.h"
#include "ui/window/topmostcontroller.h"
#include "ui/window/videosurface.h"
#include "ui/window/referenceoverlay.h"
#include "capture/captureservice.h"
#include "ui/window/windowsizecontroller.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QCursor>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QLabel>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QSplitter>
#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMenu>
#include <QPainter>
#include <QScreen>
#include <QToolButton>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QWindow>
#include <QTimer>
#include <QtMath>
#include <windows.h>
#include <windowsx.h>

#include <cmath>
#include <optional>

namespace {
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

constexpr int topBarDetailsWidth = 720;
constexpr int topBarFitWidth = 376;
}

MainWindow::MainWindow(Player &player, QWidget *parent) : QMainWindow(parent), player_(player)
{
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowMinMaxButtonsHint | Qt::WindowSystemMenuHint);
    auto uiFont = font();
    if (uiFont.pointSizeF() < 10) { uiFont.setPointSizeF(10); setFont(uiFont); }
    auto *theme = new Theme::Controller(*qApp, this);
    auto *central = new QWidget;
    setCentralWidget(central);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    video_ = new VideoWidget(player.handle());
    video_->setObjectName("videoWidget");
    video_->setAccessibleName(tr("Video area"));
    auto *splitter = new QSplitter(Qt::Horizontal, central);
    splitter->setObjectName("playerSplitter");
    layout->addWidget(splitter);
    splitter->setChildrenCollapsible(false);
    surface_ = new VideoSurface(video_, splitter);
    splitter->addWidget(surface_);
    actions_ = new PlayerActions(*this, *video_, *surface_);
    surface_->setOpenAction(actions_->get(PlayerActions::Open));
    controls_ = new ControlBar(*actions_, surface_);
    surface_->setControls(controls_);
    auto *menu = setupTopBar();

    playlist_ = new PlaylistController(player_, this);
    playlist_->setObjectName("playlistController");
    auto *panel = new PlaylistPanel(playlist_->model(), *actions_);
    playlistHost_ = new PlaylistHost(*this, *central, *splitter, panel, *topBar_, *controls_);
    playlistControls_ = new PlaylistControls(*this, *actions_, *playlist_, *panel, *playlistHost_, *surface_, *video_);
    connect(playlist_, &PlaylistController::changed, this, &MainWindow::updatePresentation);
    setAcceptDrops(true);
    surface_->setMouseTracking(true);

    const WindowWidgets widgets{*this, *topBar_, *opacitySlider_, *controls_, *surface_, *video_, *playlistHost_, *actions_};
    windowSize_ = new WindowSizeController(widgets);
    connect(windowSize_, &WindowSizeController::policyChanged, this, &MainWindow::windowSizingChanged);
    connect(windowSize_, &WindowSizeController::interactiveResizeChanged, &player_, &Player::setInteractiveResize);
    auto *resizePreview = new ResizePreview(*this, *video_);
    connect(windowSize_, &WindowSizeController::interactiveResizeChanged, resizePreview, &ResizePreview::setActive);
    fullscreen_ = new FullscreenController(widgets, player_);
    topmost_ = new TopmostController(widgets, *topmostButton_, player_, *fullscreen_);
    connect(fullscreen_, &FullscreenController::modeChanged, this, &MainWindow::updateWindowButtons);
    connect(maximize_, &QToolButton::clicked, fullscreen_, &FullscreenController::toggleMaximize);
    updateWindowButtons();
    qApp->installEventFilter(this);
    connect(theme, &Theme::Controller::applied, this, [this] {
        actions_->refreshIcons(); controls_->refreshIcons(); menuButton_->setIcon(Theme::icon("ellipsis", palette()));
        topmost_->refreshIcon();
    });

    bindActions();
    bindPlayback();
    const auto menus = buildPlayerMenus(*menu, *actions_);
    recentFilesMenu_ = &menus.recentFiles;
    rotationMenu_ = &menus.rotation;
    setMinimumSize(208, 128);
    mediaControls_ = new MediaControls(player_, *actions_, *video_, *surface_, *controls_, *this, menus);
    auto *controlWindow = new ControlWindow(*this, player_, *actions_, *video_, menus.chapters, mediaControls_->captures());
    connect(controlWindow, &ControlWindow::framingPageHidden, &surface_->referenceOverlay(), &ReferenceOverlay::cancelDrag);

    const QSize available = QGuiApplication::primaryScreen()->availableGeometry().size();
    resize(QSize(1120, 720).boundedTo(available * .9).expandedTo(minimumSize()));
    updateMedia(Player::State::Idle, {}, {});
    video_->setFocus();
}

void MainWindow::bindActions()
{
    const auto action = [this](PlayerActions::Id id) { return actions_->get(id); };
    connect(action(PlayerActions::Retry), &QAction::triggered, this, [this] {
        if (playlist_->model().currentId()) playlist_->replay();
        else if (!path_.isEmpty()) player_.openFile(path_);
    });
    connect(action(PlayerActions::PlayPause), &QAction::triggered, this, [this] {
        if (state_ == Player::State::Idle && !path_.isEmpty()) player_.skipNextResume();
        if (state_ == Player::State::Loaded) {
            const bool wasPaused = player_.pauseTarget();
            player_.togglePaused();
            if (player_.pauseTarget() != wasPaused)
                surface_->showOsd("playback", player_.pauseTarget() ? tr("Paused") : tr("Resume"));
        } else if (playlist_->model().currentId()) playlist_->replay();
        else if (playlist_->model().rowCount()) playlistControls_->playSelectionOrFirst();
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
    for (const auto id : {PlayerActions::OpacityUp, PlayerActions::OpacityDown, PlayerActions::OpacityToggle}) {
        connect(action(id), &QAction::triggered, this, [this, id] {
            const auto current = opacity();
            const auto next = id == PlayerActions::OpacityToggle ? current.toggled()
                : current.withPercent(current.percent + (id == PlayerActions::OpacityUp ? 5 : -5));
            setOpacity(next);
            surface_->showOpacityOsd(next.percent);
        });
    }
    connect(action(PlayerActions::InputMode), &QAction::triggered, this, [this] {
        actions_->get(actions_->get(PlayerActions::FeatureMode)->isChecked() ? PlayerActions::StandardMode : PlayerActions::FeatureMode)->trigger();
    });
    connect(action(PlayerActions::ZoomIn), &QAction::triggered, this, [this] { video_->zoomSteps(1); });
    connect(action(PlayerActions::ZoomOut), &QAction::triggered, this, [this] { video_->zoomSteps(-1); });
    connect(action(PlayerActions::Shortcuts), &QAction::triggered, this, &MainWindow::showShortcuts);
    connect(action(PlayerActions::Escape), &QAction::triggered, this, [this] {
        if (QApplication::activeWindow() == playlistHost_->window()) return;
        if (video_->selectingZoom()) { video_->setSelectingZoom(false); return; }
        if (surface_->referenceOverlay().cancelDrag()) return;
        if (controls_->cancelSeekPreview() || video_->cancelInput()) { fullscreen_->revealControls(); return; }
        if (mediaControls_->captures().comparing()) { mediaControls_->captures().showLiveViewport(); return; }
        if (playlistHost_->dismissOverlay()) return;
        if (fullscreen_->isImmersive()) { fullscreen_->toggleFullscreen(); return; }
        player_.setPaused(true);
        showMinimized();
    });
    connect(action(PlayerActions::FeatureMode), &QAction::triggered, video_, [this] {
        video_->setInputMode(VideoWidget::InputMode::Feature);
        video_->setFocus();
        surface_->showOsd("mode", tr("Zoom and Pan: scroll to zoom, drag to pan"), 2000);
    });
    connect(action(PlayerActions::StandardMode), &QAction::triggered, video_, [this] {
        video_->setInputMode(VideoWidget::InputMode::Standard);
        video_->setFocus();
        surface_->showOsd("mode", tr("Normal Playback: scroll for volume, drag to move the window, Ctrl+drag to pan"), 2000);
    });
    connect(action(PlayerActions::Quit), &QAction::triggered, this, &QWidget::close);
    connect(action(PlayerActions::About), &QAction::triggered, this, [this] {
        auto *owner = QApplication::activeWindow();
        AboutDialog::show(owner ? owner : this, player_.runtimeVersion());
    });

    const auto rotate = [this](int step) {
        player_.setMediaProperty("video-rotate", player_.userVideoRotation() + step);
    };
    connect(action(PlayerActions::RotateNext), &QAction::triggered, this, [rotate] { rotate(90); });
    connect(action(PlayerActions::RotatePrevious), &QAction::triggered, this, [rotate] { rotate(-90); });
    connect(action(PlayerActions::RotateReset), &QAction::triggered, this, [this] { player_.setMediaProperty("video-rotate", 0); });
}

void MainWindow::bindPlayback()
{
    connect(video_, &VideoWidget::windowMoveRequested, this, [this] {
        if (auto *handle = windowHandle(); handle && !isFullScreen()) handle->startSystemMove();
    });
    connect(video_, &VideoWidget::viewChanged, this, &MainWindow::updateFraming);
    connect(video_, &VideoWidget::fitOnlyChanged, this, [this](bool fitOnly) {
        updatePresentation();
        if (fitOnly && state_ == Player::State::Loaded)
            surface_->showOsd("fitOnly", tr("Showing the full frame. Zoom and pan are unavailable."), 5000);
        else
            surface_->dismissOsd("fitOnly");
    });
    connect(video_, &VideoWidget::zoomChanged, this, [this](double scale) {
        surface_->showOsd("zoom", tr("Zoom %1×").arg(scale, 0, 'f', 2));
    });
    connect(video_, &VideoWidget::rendererReadyChanged, &player_, &Player::setRendererReady);
    connect(video_, &VideoWidget::playbackToggleRequested, this, [this] {
        if (actions_->get(PlayerActions::PlayPause)->isEnabled()) actions_->get(PlayerActions::PlayPause)->trigger();
    });
    connect(video_, &VideoWidget::volumeStepsRequested, this, [this](double steps) {
        if (actions_->get(PlayerActions::VolumeUp)->isEnabled()) player_.setVolume(player_.volumeTarget() + 5 * steps);
    });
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
        if (audioAvailable_) surface_->showOsd("audio", tr("%1 · Volume %2%").arg(player_.muted() ? tr("Mute") : tr("Sound on")).arg(qRound(volume)));
    });
    connect(&player_, &Player::mutedChanged, this, [this](bool muted) {
        actions_->setMuted(muted); controls_->setMuted(muted);
        if (audioAvailable_) surface_->showOsd("audio", muted ? tr("Muted") : tr("Unmuted"));
    });
    connect(&player_, &Player::audioAvailableChanged, this, [this](bool available) {
        audioAvailable_ = available;
        updateVolumeActions();
        if (actions_->get(PlayerActions::SeekGoto)->isEnabled() != player_.canSeek()) updateTimeline();
    });
    connect(&player_, &Player::seekRequested, this, [this](double target) { surface_->showOsd("seek", tr("Seek to %1").arg(PlaybackDialogs::timestamp(target))); });
    connect(&player_, &Player::subtitleLoaded, this, [this](const QString &path) { surface_->showOsd("subtitle", tr("Loaded subtitles: %1").arg(QFileInfo(path).fileName()), 2000); });
    connect(&player_, &Player::videoSizeChanged, this, [this](QSize size) {
        if (state_ != Player::State::Loaded) return;
        windowSize_->setVideoSize(size);
        video_->setVideoSize(size, player_.videoRotation());
        updatePresentation();
    });
    connect(&player_, &Player::videoTransformChanged, this, &MainWindow::updateRotation);
    connect(video_, &VideoWidget::firstFrameMissing, &player_, &Player::checkFirstFrameDrop, Qt::QueuedConnection);
    connect(&player_, &Player::firstFrameDropped, video_, &VideoWidget::redrawDroppedFrame);
    connect(&player_, &Player::preferenceTargetChanged, this, [this] {
        if (state_ != Player::State::Loaded) updateRotation();
    });
    connect(&player_, &Player::commandError, this, [this](const QString &message) {
        surface_->showOsd("error", tr("Action failed: %1").arg(message), 3000);
    });
}

MainWindow::SessionUi MainWindow::sessionUi() const
{
    return {*actions_, *playlist_, *playlistHost_, *surface_, *video_, *controls_, *mediaControls_, *topmost_, *recentFilesMenu_};
}

bool MainWindow::videoContextValid() const { return video_->isValid(); }

WindowOpacity MainWindow::opacity() const { return opacitySlider_->opacity(); }
void MainWindow::setOpacity(WindowOpacity opacity) { opacitySlider_->setOpacity(opacity); }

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
        PlayerActions::bindButton(*button, action);
        button->setToolButtonStyle(style);
        const auto sync = [button, action] { button->setAccessibleName(action->text()); };
        connect(action, &QAction::changed, button, sync);
        sync();
        return button;
    };

    menuButton_ = makeButton("moreButton");
    menuButton_->setFixedWidth(32);
    menuButton_->setAccessibleName(tr("Main menu"));
    menuButton_->setToolTip(menuButton_->accessibleName());
    menuButton_->setIcon(Theme::icon("ellipsis", palette()));
    auto *menu = new PlayerMenu(menuButton_);
    menu->setObjectName("playerMenu");
    menu->setAccessibleName(tr("Main menu"));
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

    opacitySlider_ = new OpacitySlider(topBar_);
    row->addWidget(opacitySlider_);
    connect(opacitySlider_, &OpacitySlider::previewChanged, this, [this](int percent) {
        setWindowOpacity(percent / 100.0);
    });
    connect(opacitySlider_, &OpacitySlider::feedbackRequested, surface_, &VideoSurface::showOpacityOsd);
    connect(opacitySlider_, &OpacitySlider::opacityChanged, this, &MainWindow::opacityChanged);

    topmostButton_ = makeButton("alwaysOnTopButton");
    topmostButton_->setFixedWidth(32);
    topmostButton_->setIconSize({18, 18});
    fullscreenButton_ = actionButton("fullscreenButton", PlayerActions::Fullscreen, Qt::ToolButtonIconOnly);
    fullscreenButton_->setFixedWidth(32);
    minimize_ = makeButton("windowMinimizeButton");
    maximize_ = makeButton("windowMaximizeButton");
    close_ = makeButton("windowCloseButton");
    QFont glyphFont(QStringLiteral("Segoe MDL2 Assets"));
    glyphFont.setPixelSize(12);
    for (auto *button : {minimize_, maximize_, close_}) button->setFont(glyphFont);
    minimize_->setText(QStringLiteral("\uE921"));
    minimize_->setAccessibleName(tr("Minimize"));
    minimize_->setToolTip(minimize_->accessibleName());
    close_->setText(QStringLiteral("\uE8BB"));
    close_->setAccessibleName(tr("Close"));
    close_->setToolTip(close_->accessibleName());
    connect(minimize_, &QToolButton::clicked, this, &QWidget::showMinimized);
    connect(close_, &QToolButton::clicked, this, &QWidget::close);
    static_cast<QVBoxLayout *>(centralWidget()->layout())->insertWidget(0, topBar_);
    return menu;
}

void MainWindow::updateTopBarLayout()
{
    const int width = topBar_->width();
    // Leave room for a usable track and all three system buttons even at 208 DIP.
    const bool compact = width < 224;
    const int margin = compact ? 2 : width < 424 ? 4 : 8;
    for (auto *button : {minimize_, maximize_, close_}) button->setFixedWidth(compact ? 32 : 36);
    topBar_->layout()->setContentsMargins(margin, 3, margin, 3);
    topBar_->layout()->setSpacing(margin / 2);
    const auto showButton = [this](QToolButton *button, bool visible) {
        if (!visible && button->hasFocus()) video_->setFocus();
        button->setVisible(visible);
    };
    modeButton_->setToolButtonStyle(width >= 552 ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    showButton(modeButton_, width >= 300);
    showButton(fullscreenButton_, width >= 340);
    opacitySlider_->setFixedWidth(qBound(30, width / 8, 70));
    updateFraming();
    updateRateLabel();
}

void MainWindow::updateWindowButtons()
{
    const bool maximized = isMaximized() || (isFullScreen() && !fullscreen_->isImmersive());
    maximize_->setText(maximized ? QStringLiteral("\uE923") : QStringLiteral("\uE922"));
    maximize_->setAccessibleName(maximized ? tr("Restore Window") : tr("Maximize"));
    maximize_->setToolTip(maximize_->accessibleName());
    minimize_->setVisible(!fullscreen_->isImmersive());
}

void MainWindow::updateFraming()
{
    if (video_->fullViewPreviewActive()) surface_->dismissOsd("zoom");
    const bool hasVideo = state_ == Player::State::Loaded && windowSize_->hasVideo();
    const bool showFit = topBar_->width() >= topBarFitWidth && hasVideo
        && (video_->zoomScale() != 1 || video_->viewFocus() != QPointF(.5, .5));
    showMultiplier(zoomLabel_, tr("Zoom"), hasVideo ? video_->zoomScale() : 1,
                   topBar_->width() >= topBarDetailsWidth);
    if (!showFit && fitButton_->hasFocus()) video_->setFocus();
    fitButton_->setVisible(showFit);
}

void MainWindow::updateRateLabel()
{
    showMultiplier(rateLabel_, tr("Speed"), player_.mediaProperty("speed").toDouble(),
                   topBar_->width() >= topBarDetailsWidth);
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (!isFullScreen()) enableResizeFrame();
    topmost_->syncWindow();
    windowSize_->watchWindowScreen();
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
        if (windowSize_) {
            if (msg.message == WM_ENTERSIZEMOVE) windowSize_->beginMove();
            if (msg.message == WM_EXITSIZEMOVE || msg.message == WM_CANCELMODE || msg.message == WM_CAPTURECHANGED)
                windowSize_->endMove();
            if (msg.message == WM_SIZING) windowSize_->manualResize();
        }
        if (msg.message == WM_NCLBUTTONDBLCLK && msg.wParam == HTCAPTION && fullscreen_ && !isFullScreen()) {
            fullscreen_->toggleMaximize();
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
                if (target == opacitySlider_) { *result = HTCLIENT; return true; }
                if (!qobject_cast<QToolButton *>(target)) { *result = HTCAPTION; return true; }
            }
            if (controls_ && childAt(local) == controls_) {
                *result = HTCAPTION;
                return true;
            }
        }
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}

bool MainWindow::restoreMaximized() const { return fullscreen_->restoreMaximized(); }
QRect MainWindow::windowedGeometry() const { return fullscreen_->windowedGeometry(); }

void MainWindow::updateRotation()
{
    const bool ready = player_.videoTransformReady();
    video_->setVideoTransform(ready ? std::optional{player_.videoTransformVersion()} : std::nullopt);
    if (!ready && state_ == Player::State::Loaded) return;
    const int degrees = ready ? player_.mediaProperty("video-rotate").toInt() : player_.userVideoRotation();
    const auto title = tr("Extra Rotation (%1°)").arg(degrees);
    if (rotationMenu_->title() == title) return;
    if (ready) surface_->showOsd("rotation", title);
    rotationMenu_->setTitle(title);
}

WindowSizePolicy MainWindow::sizePolicy() const { return windowSize_->policy(); }
double MainWindow::lastVideoScale() const { return windowSize_->lastVideoScale(); }

void MainWindow::setWindowSizing(WindowSizePolicy policy, double scale)
{
    windowSize_->setPolicy(policy, scale);
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (!fullscreen_) return;
    if (event->type() == QEvent::WindowStateChange) {
        const bool fullscreen = isFullScreen();
        if (!fullscreen && isVisible() && !isMinimized()) enableResizeFrame();
        fullscreen_->windowStateChanged();
        if (!fullscreen && !isMaximized() && !isMinimized()) windowSize_->resumeResize();
    }
    if (event->type() == QEvent::ActivationChange) fullscreen_->activationChanged();
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange) {
        actions_->refreshIcons(); if (controls_) controls_->refreshIcons();
        if (topmost_) topmost_->refreshIcon();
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
        // A renderer reload temporarily detaches the same media.
        if (!player_.recovering()) video_->clearSavedViews();
        windowSize_->setVideoSize({});
        audioAvailable_ = false;
        controls_->cancelSeekPreview(); video_->cancelInput(); zoomLabel_->hide();
        updateRotation();
        video_->setVideoSize({});
    }
    if (state == Player::State::Loading || state == Player::State::Idle || state == Player::State::Error) {
        position_ = 0; durationSeconds_ = 0; paused_ = false;
    } else if (state == Player::State::Ended) position_ = durationSeconds_;
    updateVolumeActions();
    updateTimeline();
    surface_->setEmptyState(state == Player::State::Idle && file.isEmpty());
    updatePresentation();
    switch (state) {
    case Player::State::Idle:
        if (!file.isEmpty()) surface_->showOsd("playback", tr("Stopped"));
        break;
    case Player::State::Loading:
        surface_->showOsd("loading", tr("Opening… %1").arg(file), 3000);
        break;
    case Player::State::Loaded:
        surface_->dismissOsd("loading");
        break;
    case Player::State::Ended:
        surface_->showOsd("playback", tr("Finished"));
        break;
    case Player::State::Error:
        surface_->showOsd("error", tr("Could not open file: %1\n%2").arg(file, error), 4000);
        fullscreen_->revealControls();
        break;
    }
}

void MainWindow::updatePresentation()
{
    const bool loaded = state_ == Player::State::Loaded;
    const bool replayable = !path_.isEmpty() && (state_ == Player::State::Ended || state_ == Player::State::Idle);
    actions_->setMediaState(loaded, paused_, replayable, loaded && windowSize_->hasVideo(), state_ == Player::State::Error);
    if (!loaded && playlist_->model().rowCount() && state_ == Player::State::Idle) actions_->get(PlayerActions::PlayPause)->setEnabled(true);
    actions_->get(PlayerActions::Stop)->setEnabled(loaded || state_ == Player::State::Loading);
    updateFraming();
}

void MainWindow::updateTimeline()
{
    const bool enabled = player_.canSeek();
    actions_->setSeekable(enabled);
    controls_->setTimeline(position_, durationSeconds_, enabled);
}

void MainWindow::updateVolumeActions()
{
    actions_->setVolumeEnabled(state_ != Player::State::Loaded || audioAvailable_);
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
            fullscreen_->revealControls();
            // Qt fades the Windows popup by changing its opacity on the GUI thread.
            const bool animated = QApplication::isEffectEnabled(Qt::UI_AnimateMenu);
            if (animated) QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
            menuButton_->menu()->popup(point);
            if (animated) QApplication::setEffectEnabled(Qt::UI_AnimateMenu, true);
            context->accept();
            return true;
        }
    }
    if (object == topBar_ && event->type() == QEvent::Resize) updateTopBarLayout();
    auto *widget = qobject_cast<QWidget *>(object);
    if (event->type() == QEvent::Show && widget && widget->windowType() == Qt::Popup
        && QGuiApplication::applicationState() != Qt::ApplicationActive && !widget->testAttribute(Qt::WA_DontShowOnScreen)) {
        // File completions can arrive after switching apps. Qt registers a popup
        // after its show event, so keep it off screen until it can be dismissed.
        widget->setAttribute(Qt::WA_DontShowOnScreen);
        QTimer::singleShot(0, widget, [widget] {
            widget->hide();
            widget->setAttribute(Qt::WA_DontShowOnScreen, false);
        });
    }
    if (isFullScreen() && (object == topBar_ || object == title_) && event->type() == QEvent::MouseButtonDblClick
        && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        fullscreen_->toggleMaximize();
        return true;
    }
    fullscreen_->handleEvent(widget, event);
    return QMainWindow::eventFilter(object, event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    event->acceptProposedAction(); fullscreen_->revealControls();
    playlistControls_->ingestUrls(event->mimeData()->urls(), !event->modifiers().testFlag(Qt::ControlModifier));
}

void MainWindow::ingestPaths(const QStringList &paths, bool replace, int row)
{
    playlistControls_->ingestPaths(paths, replace, row);
}

RelatedVideoMode MainWindow::relatedVideoMode() const
{
    return playlistControls_->relatedVideoMode();
}

void MainWindow::setRelatedVideoMode(RelatedVideoMode mode)
{
    playlistControls_->setRelatedVideoMode(mode);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    actions_->get(PlayerActions::ControlWindowToggle)->setChecked(false);
    playlistControls_->shutdown();
    QMainWindow::closeEvent(event);
}
