#include "controlwindow.h"
#include "ui/dialogs/playbackdialogs.h"
#include "playback/player.h"
#include "ui/actions/playeractions.h"
#include "ui/window/windowsizing.h"
#include "ui/theme.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QFrame>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyleOptionFocusRect>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

namespace {
constexpr struct Direction {
    QPointF delta;
    const char *symbol, *label, *name;
    int row, column;
} directions[] = {
    {{0, -1}, "↑", QT_TRANSLATE_NOOP("ControlWindow", "Pan Up"), "panUp", 0, 1},
    {{-1, 0}, "←", QT_TRANSLATE_NOOP("ControlWindow", "Pan Left"), "panLeft", 1, 0},
    {{1, 0}, "→", QT_TRANSLATE_NOOP("ControlWindow", "Pan Right"), "panRight", 1, 2},
    {{0, 1}, "↓", QT_TRANSLATE_NOOP("ControlWindow", "Pan Down"), "panDown", 2, 1}
};

class ControlPage final : public QWidget
{
public:
    QSize sizeHint() const override { return visibleSize(QWidget::sizeHint()); }
    QSize minimumSizeHint() const override { return visibleSize(QWidget::minimumSizeHint()); }

private:
    QSize visibleSize(QSize size) const
    {
        // QTabWidget measures every tab, including pages excluded from vertical layout.
        if (sizePolicy().verticalPolicy() == QSizePolicy::Ignored) size.setHeight(0);
        return size;
    }
};

class RotationSwitch final : public QCheckBox
{
public:
    using QCheckBox::QCheckBox;

    QSize sizeHint() const override
    {
        return {trackWidth + gap + fontMetrics().horizontalAdvance(text()) + 2 * inset,
                qMax(trackHeight, fontMetrics().height()) + 2 * inset};
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    bool hitButton(const QPoint &point) const override { return rect().contains(point); }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto colors = palette();
        const QRectF track(inset, (height() - trackHeight) / 2.0, trackWidth, trackHeight);
        painter.setPen(colors.color(isChecked() ? QPalette::Highlight : QPalette::ButtonText));
        painter.setBrush(colors.color(isChecked() ? QPalette::Highlight : QPalette::Button));
        painter.drawRoundedRect(track, trackHeight / 2.0, trackHeight / 2.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(colors.color(isChecked() ? QPalette::HighlightedText : QPalette::ButtonText));
        const qreal radius = trackHeight / 2.0 - 3;
        const qreal centerX = isChecked() ? track.right() - trackHeight / 2.0 : track.left() + trackHeight / 2.0;
        painter.drawEllipse(QPointF(centerX, track.center().y()), radius, radius);
        style()->drawItemText(&painter, rect().adjusted(inset + trackWidth + gap, 0, -inset, 0),
            Qt::AlignLeft | Qt::AlignVCenter, colors, isEnabled(), text(), QPalette::WindowText);
        if (hasFocus()) {
            QStyleOptionFocusRect option;
            option.initFrom(this);
            option.rect = rect().adjusted(1, 1, -1, -1);
            option.backgroundColor = colors.color(QPalette::Window);
            style()->drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, this);
        }
    }

private:
    static constexpr int trackWidth = 34, trackHeight = 18, gap = 8, inset = 3;
};

QToolButton *toolButton(const char *name)
{
    auto *button = new QToolButton;
    button->setObjectName(name);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setMinimumSize(32, 32);
    button->setIconSize({16, 16});
    return button;
}

QToolButton *actionButton(PlayerActions &actions, PlayerActions::Id id, const char *name,
    Qt::ToolButtonStyle style = Qt::ToolButtonIconOnly)
{
    auto *button = toolButton(name);
    auto *action = actions.get(id);
    button->setDefaultAction(action);
    button->setToolButtonStyle(style);
    const auto syncAccessibility = [button, action] {
        button->setAccessibleName(action->text());
        button->setAccessibleDescription(action->toolTip());
    };
    QObject::connect(action, &QAction::changed, button, syncAccessibility);
    syncAccessibility();
    return button;
}

void useMonospace(QWidget &widget)
{
    auto font = widget.font();
    font.setFamilies({"Cascadia Mono", "Consolas", font.family()});
    widget.setFont(font);
}

QHBoxLayout *controlRow(QGridLayout &grid, int row, const QString &name)
{
    if (row > 0) {
        auto *divider = new QFrame;
        divider->setObjectName("controlRowDivider");
        divider->setFrameShape(QFrame::HLine);
        divider->setFixedHeight(1);
        grid.addWidget(divider, 2 * row - 1, 0, 1, 2);
    }
    auto *label = new QLabel(name);
    label->setObjectName("controlRowLabel");
    grid.addWidget(label, 2 * row, 0);
    auto *controls = new QHBoxLayout;
    controls->setSpacing(4);
    grid.addLayout(controls, 2 * row, 1);
    return controls;
}

QString loopPoint(const QVariant &value)
{
    bool numeric = false;
    const double seconds = value.toDouble(&numeric);
    return numeric && value.metaType().id() != QMetaType::Bool && std::isfinite(seconds) && seconds >= 0
        ? PlaybackDialogs::timestamp(seconds) : QStringLiteral("—");
}
}

ControlWindow::ControlWindow(QWidget &main, Player &player, PlayerActions &actions, VideoWidget &video, QMenu &chapters)
    : QWidget(&main, Qt::Tool), main_(main), player_(player), video_(video),
      toggle_(actions.get(PlayerActions::ControlWindowToggle))
{
    setObjectName("controlWindow");
    setWindowTitle(tr("Control Window"));
    setAttribute(Qt::WA_QuitOnClose, false);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMinimumWidth(360);
    addAction(toggle_);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setVerticalSizeConstraint(QLayout::SetFixedSize);
    tabs_ = new QTabWidget;
    tabs_->setObjectName("controlTabs");
    tabs_->addTab(createPlaybackPage(actions, chapters), tr("Playback"));
    framingPage_ = createFramingPage(actions);
    tabs_->addTab(framingPage_, tr("Zoom and Pan"));
    const auto syncPage = [this] {
        if (tabs_->currentWidget() != framingPage_) video_.cancelFullViewPreview();
        for (int i = 0; i < tabs_->count(); ++i)
            tabs_->widget(i)->setSizePolicy(QSizePolicy::Preferred,
                i == tabs_->currentIndex() ? QSizePolicy::Preferred : QSizePolicy::Ignored);
        tabs_->updateGeometry();
        this->layout()->activate();
        if (isVisible()) ensureOnScreen();
    };
    layout->addWidget(tabs_);
    connect(tabs_, &QTabWidget::currentChanged, this, syncPage);
    syncPage();
    tabs_->setFocus();

    noticeTimer_.setSingleShot(true);
    connect(&noticeTimer_, &QTimer::timeout, notice_, &QWidget::hide);
    connect(&player_, &Player::notice, this, [this](const QString &message, bool loopPointConfirmation) {
        if (loopPointConfirmation) {
            noticeTimer_.stop();
            notice_->hide();
            return;
        }
        if (!isVisible() || tabs_->currentIndex() != 0) return;
        notice_->setText(message);
        notice_->show();
        noticeTimer_.start(3500);
    });
    connect(toggle_, &QAction::toggled, this, &ControlWindow::syncVisibility);
    main_.installEventFilter(this);
    connect(qApp, &QGuiApplication::screenRemoved, this, [this] {
        if (placed_) QTimer::singleShot(0, this, &ControlWindow::ensureOnScreen);
    });
    const auto clearGesture = [this] { cancelPan(); notice_->hide(); };
    connect(&player_, &Player::fileOpening, this, clearGesture);
    connect(&player_, &Player::stopping, this, clearGesture);
    connect(&player_, &Player::detailsChanged, this, &ControlWindow::updatePlayback);
    connect(&player_, &Player::mediaChanged, this, [this] { updatePlayback(); updateView(); });
    connect(&player_, &Player::videoTransformChanged, this, &ControlWindow::updateView);
    connect(&video_, &VideoWidget::viewChanged, this, &ControlWindow::updateView);
    connect(&video_, &QOpenGLWidget::frameSwapped, this, [this] {
        if (viewAvailable() != viewReady_) updateView();
    });
    updatePlayback();
    updateView();
    adjustSize();
}

QWidget *ControlWindow::createPlaybackPage(PlayerActions &actions, QMenu &chapters)
{
    using Id = PlayerActions::Id;
    auto *page = new ControlPage;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(6);
    auto *rows = new QGridLayout;
    rows->setHorizontalSpacing(8);
    rows->setVerticalSpacing(5);
    rows->setColumnStretch(1, 1);
    layout->addLayout(rows);

    auto *seekRow = controlRow(*rows, 0, tr("Seek"));
    const auto seekButton = [&](Id id, const char *name, std::optional<Id> medium = {}) {
        auto *button = actionButton(actions, id, name, Qt::ToolButtonTextOnly);
        if (medium) {
            auto *menu = new QMenu(button);
            menu->addAction(actions.get(*medium));
            button->setMenu(menu);
            button->setPopupMode(QToolButton::MenuButtonPopup);
        }
        seekRow->addWidget(button, 1);
    };
    seekButton(Id::BackLarge, "controlBackLarge");
    seekButton(Id::BackSmall, "controlBackSmall", Id::BackMedium);
    seekButton(Id::ForwardSmall, "controlForwardSmall", Id::ForwardMedium);
    seekButton(Id::ForwardLarge, "controlForwardLarge");
    auto *speedRow = controlRow(*rows, 1, tr("Speed"));
    auto *rateDown = actionButton(actions, Id::RateLess, "controlRateLess");
    rate_ = actionButton(actions, Id::RateReset, "controlRateReset", Qt::ToolButtonTextOnly);
    auto *rateUp = actionButton(actions, Id::RateMore, "controlRateMore");
    useMonospace(*rate_);
    rate_->setMinimumWidth(62);
    for (auto *button : {rateDown, rate_, rateUp}) speedRow->addWidget(button);
    speedRow->addStretch();

    auto *loopButtons = controlRow(*rows, 2, tr("A–B Loop"));
    loopA_ = actionButton(actions, Id::LoopA, "controlSetA", Qt::ToolButtonTextOnly);
    loopB_ = actionButton(actions, Id::LoopB, "controlSetB", Qt::ToolButtonTextOnly);
    for (auto *button : {loopA_, loopB_}) {
        useMonospace(*button);
        button->setMinimumWidth(button->fontMetrics().horizontalAdvance(QStringLiteral("A  00:00:00.000")) + 12);
        loopButtons->addWidget(button, 1);
    }
    loopButtons->addWidget(actionButton(actions, Id::LoopClear, "controlClearLoop"));
    notice_ = new QLabel;
    notice_->setObjectName("controlLoopNotice");
    notice_->setAccessibleName(tr("Playback notification"));
    notice_->setWordWrap(true);
    layout->addWidget(notice_);
    notice_->hide();
    connect(actions.get(Id::LoopClear), &QAction::triggered, notice_, &QWidget::hide);
    auto *navigation = iconButton("controlNavigationButton", "list-video", tr("Chapters and Undo"));
    auto *menu = new QMenu(navigation);
    menu->setObjectName("controlNavigationMenu");
    menu->addAction(actions.get(Id::PreviousChapter));
    menu->addAction(actions.get(Id::NextChapter));
    menu->addMenu(&chapters);
    menu->addSeparator();
    menu->addAction(actions.get(Id::UndoSeek));
    navigation->setMenu(menu);
    navigation->setPopupMode(QToolButton::InstantPopup);
    auto *navigationRow = new QHBoxLayout;
    navigationRow->setSpacing(4);
    navigationRow->addWidget(navigation);
    navigationRow->addStretch();
    navigationRow->addWidget(actionButton(actions, Id::FrameBackward, "controlFrameBackward"));
    navigationRow->addWidget(actionButton(actions, Id::PlayPause, "controlPlayPause"));
    navigationRow->addWidget(actionButton(actions, Id::FrameForward, "controlFrameForward"));
    layout->addLayout(navigationRow);
    layout->addStretch();
    return page;
}

QWidget *ControlWindow::createFramingPage(PlayerActions &actions)
{
    using Id = PlayerActions::Id;
    auto *page = new ControlPage;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(6);
    framingControls_ = new QWidget;
    auto *rows = new QGridLayout(framingControls_);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setHorizontalSpacing(8);
    rows->setVerticalSpacing(5);
    rows->setColumnStretch(1, 1);
    layout->addWidget(framingControls_);
    auto *zoomRow = controlRow(*rows, 0, tr("Zoom"));
    zoom_ = new QSlider(Qt::Horizontal);
    zoom_->setObjectName("controlZoomSlider");
    zoom_->setAccessibleName(tr("Zoom level (percent)"));
    zoom_->setRange(qRound(ViewGeometry::minScale * 100), qRound(ViewGeometry::maxScale * 100));
    zoom_->setSingleStep(5);
    zoom_->setPageStep(25);
    zoomValue_ = new QLabel;
    zoomValue_->setObjectName("controlZoomValue");
    zoomValue_->setAccessibleName(tr("Current zoom level"));
    useMonospace(*zoomValue_);
    zoomValue_->setMinimumWidth(zoomValue_->fontMetrics().horizontalAdvance(QStringLiteral("8.00×")));
    zoomValue_->setAlignment(Qt::AlignCenter);
    zoomRow->addWidget(actionButton(actions, Id::ZoomOut, "controlZoomOut"));
    zoomRow->addWidget(zoom_, 1);
    zoomRow->addWidget(actionButton(actions, Id::ZoomIn, "controlZoomIn"));
    zoomRow->addWidget(zoomValue_);
    zoomRow->addWidget(actionButton(actions, Id::ResetView, "controlFit"));
    connect(zoom_, &QSlider::sliderPressed, this, [this] { video_.setControlGestureActive(true); });
    connect(zoom_, &QSlider::sliderReleased, this, [this] { video_.setControlGestureActive(false); });
    connect(zoom_, &QSlider::valueChanged, this, [this](int percent) { video_.setZoomScale(percent / 100.0); });

    auto *panRow = controlRow(*rows, 1, tr("Pan"));
    auto *arrows = new QGridLayout;
    arrows->setSpacing(4);
    for (size_t i = 0; i < panButtons_.size(); ++i) {
        const auto &direction = directions[i];
        auto *button = panButtons_[i] = toolButton(direction.name);
        button->setText(QString::fromUtf8(direction.symbol));
        button->setAccessibleName(tr(direction.label));
        button->setToolTip(button->accessibleName());
        button->setAutoRepeat(true);
        button->setAutoRepeatDelay(250);
        button->setAutoRepeatInterval(25);
        button->installEventFilter(this);
        arrows->addWidget(button, direction.row, direction.column);
        connect(button, &QToolButton::clicked, this, [this, delta = direction.delta] { video_.panBy(delta * 12); });
    }
    centerButton_ = iconButton("controlCenter", "crosshair", tr("Center Picture"));
    connect(centerButton_, &QToolButton::clicked, &video_, &VideoWidget::centerView);
    arrows->addWidget(centerButton_, 1, 1);
    panRow->addLayout(arrows);
    panPad_ = new QLabel(tr("Drag to pan · Scroll to zoom"));
    panPad_->setObjectName("controlPanPad");
    panPad_->setAccessibleName(tr("Zoom and pan area"));
    panPad_->setToolTip(tr("Drag with the left mouse button to pan. Scroll to zoom"));
    panPad_->setAlignment(Qt::AlignCenter);
    panPad_->setFrameStyle(QFrame::StyledPanel | QFrame::Sunken);
    panPad_->setMinimumWidth(130);
    panPad_->setMouseTracking(true);
    panPad_->installEventFilter(this);
    fullViewButton_ = actionButton(actions, Id::HoldFullView, "controlFullView", Qt::ToolButtonTextOnly);
    fullViewButton_->installEventFilter(this);
    auto *padLayout = new QVBoxLayout;
    padLayout->addWidget(panPad_, 1);
    auto *viewTools = new QHBoxLayout;
    viewTools->addWidget(actionButton(actions, Id::ZoomToSelection, "controlZoomToSelection"));
    viewTools->addWidget(actionButton(actions, Id::UndoSelection, "controlUndoSelection"));
    viewTools->addStretch();
    viewTools->addWidget(fullViewButton_);
    padLayout->addLayout(viewTools);
    panRow->addLayout(padLayout, 1);

    auto *views = controlRow(*rows, 2, tr("Views"));
    views->addWidget(actionButton(actions, Id::SaveView1, "controlSaveView1", Qt::ToolButtonTextOnly), 1);
    views->addWidget(actionButton(actions, Id::RecallView1, "controlRecallView1", Qt::ToolButtonTextOnly), 1);
    views->addSpacing(6);
    views->addWidget(actionButton(actions, Id::SaveView2, "controlSaveView2", Qt::ToolButtonTextOnly), 1);
    views->addWidget(actionButton(actions, Id::RecallView2, "controlRecallView2", Qt::ToolButtonTextOnly), 1);

    auto *referenceRow = controlRow(*rows, 3, tr("Reference Frame"));
    referenceRow->addWidget(actionButton(actions, Id::FrameBackward, "controlReferenceFrameBackward"));
    referenceRow->addWidget(actionButton(actions, Id::FrameForward, "controlReferenceFrameForward"));
    referenceRow->addSpacing(6);
    referenceRow->addWidget(actionButton(actions, Id::PinReferenceFrame, "controlPinReferenceFrame"));
    referenceRow->addWidget(actionButton(actions, Id::ToggleReferenceFrame, "controlToggleReferenceFrame"));
    referenceRow->addWidget(actionButton(actions, Id::ClearReferenceFrame, "controlClearReferenceFrame"));
    referenceRow->addStretch();
    referenceRow->addWidget(actionButton(actions, Id::CopyViewport, "controlCopyViewport"));
    auto *autoRotate = new RotationSwitch(tr("Automatically rotate landscape videos 90° clockwise"));
    autoRotate->setObjectName("autoRotateLandscapeCheck");
    autoRotate->setChecked(player_.autoRotateLandscape());
    connect(autoRotate, &QCheckBox::toggled, &player_, &Player::setAutoRotateLandscape);
    connect(&player_, &Player::autoRotateLandscapeChanged, autoRotate, &QCheckBox::setChecked);
    layout->addWidget(autoRotate, 0, Qt::AlignLeft);
    layout->addStretch();
    return page;
}

QToolButton *ControlWindow::iconButton(const char *name, const char *icon, const QString &description)
{
    auto *button = toolButton(name);
    button->setProperty("iconName", QString::fromLatin1(icon));
    button->setIcon(Theme::icon(QString::fromLatin1(icon), palette()));
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setAccessibleName(description);
    button->setToolTip(description);
    button->installEventFilter(this);
    return button;
}

void ControlWindow::syncVisibility(bool activate)
{
    const bool requested = toggle_->isChecked();
    if (!requested || !main_.isVisible() || main_.isMinimized()) {
        const bool restoreFocus = !requested && isVisible() && QApplication::activeWindow() == this
            && main_.isVisible() && !main_.isMinimized();
        hide();
        if (restoreFocus) {
            main_.raise();
            main_.activateWindow();
            if (returnFocus_ && returnFocus_->isVisible() && returnFocus_->isEnabled()) returnFocus_->setFocus();
            else video_.setFocus();
        }
        return;
    }
    if (activate) {
        auto *focus = QApplication::focusWidget();
        returnFocus_ = focus && focus->window() == &main_ ? focus : &video_;
    }
    if (!isVisible()) {
        if (!placed_) {
            const QRect work = main_.screen()->availableGeometry();
            const QRect owner = main_.frameGeometry();
            const int right = owner.right() + 12;
            const int x = right + width() <= work.right() ? right : qMin(owner.right(), work.right()) - width() - 16;
            move(x, owner.top() + 32);
            placed_ = true;
        }
        show();
        ensureOnScreen();
    }
    if (activate) {
        raise();
        activateWindow();
    }
}

void ControlWindow::ensureOnScreen()
{
    QList<QRect> areas;
    for (auto *screen : QGuiApplication::screens()) areas.append(screen->availableGeometry());
    const QRect frame = frameGeometry();
    const QSize margins = frame.size() - size();
    const QRect visible = visibleWindowGeometry(frame, areas, minimumSize().expandedTo(minimumSizeHint()) + margins);
    if (visible.size() != frame.size()) resize(visible.size() - margins);
    if (visible.topLeft() != frame.topLeft()) move(visible.topLeft());
}

void ControlWindow::updatePlayback()
{
    const double speed = player_.mediaProperty("speed").toDouble();
    const auto rate = QStringLiteral("%1×").arg(speed > 0 ? speed : 1, 0, 'f', 2);
    rate_->defaultAction()->setIconText(rate);
    rate_->defaultAction()->setToolTip(tr("Current speed %1, click to reset to 1.0×").arg(rate));
    const bool loaded = player_.state() == Player::State::Loaded;
    const auto updatePoint = [this, loaded](QToolButton *button, QChar point, const char *property) {
        const auto time = loaded ? loopPoint(player_.mediaProperty(property)) : QStringLiteral("—");
        auto *action = button->defaultAction();
        action->setIconText(QStringLiteral("%1  %2").arg(point).arg(time));
        action->setToolTip(QStringLiteral("%1 · %2").arg(action->text(), time));
    };
    updatePoint(loopA_, 'A', "ab-loop-a");
    updatePoint(loopB_, 'B', "ab-loop-b");
}

bool ControlWindow::viewAvailable() const
{
    return player_.videoTransformReady() && video_.canCaptureTransform(player_.videoTransformVersion());
}

void ControlWindow::updateView()
{
    using Input = VideoWidget::FullViewInput;
    viewReady_ = viewAvailable();
    const bool canFrame = viewReady_ && !video_.fitOnly();
    if (!canFrame) cancelPan();
    framingControls_->setEnabled(viewReady_);
    zoom_->setEnabled(canFrame);
    centerButton_->setEnabled(canFrame);
    panPad_->setEnabled(canFrame);
    fullViewButton_->defaultAction()->setEnabled(canFrame);
    fullViewButton_->setDown(video_.fullViewPreviewActive(Input::ControlMouse) || video_.fullViewPreviewActive(Input::ControlKey));
    const QSignalBlocker blocker(zoom_);
    zoom_->setValue(qRound(video_.zoomScale() * 100));
    zoomValue_->setText(viewReady_ ? QStringLiteral("%1×").arg(video_.zoomScale(), 0, 'f', 2) : QStringLiteral("—"));
    panAvailable_ = false;
    for (size_t i = 0; i < panButtons_.size(); ++i) {
        const bool enabled = viewReady_ && video_.canPanBy(directions[i].delta);
        panButtons_[i]->setEnabled(enabled);
        panAvailable_ |= enabled;
    }
    if (!panAvailable_) dragPosition_.reset();
    panPad_->setCursor(dragPosition_ ? Qt::ClosedHandCursor : panAvailable_ ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

void ControlWindow::cancelPan()
{
    dragPosition_.reset();
    video_.setControlGestureActive(false);
    if (panPad_) panPad_->setCursor(panAvailable_ ? Qt::OpenHandCursor : Qt::ArrowCursor);
    for (auto *button : panButtons_) if (button) button->setDown(false);
}

bool ControlWindow::handlePanPad(QEvent *event)
{
    if (event->type() == QEvent::Wheel && viewReady_) {
        auto *wheel = static_cast<QWheelEvent *>(event);
        const double steps = wheel->pixelDelta().isNull() ? wheel->angleDelta().y() / 60.0 : wheel->pixelDelta().y() / 120.0;
        if (steps == 0) return false;
        if (!dragPosition_) video_.zoomSteps(steps);
        wheel->accept();
        return true;
    }
    if (event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton || !panAvailable_) return false;
        video_.cancelFullViewPreview();
        dragPosition_ = mouse->position();
        video_.setControlGestureActive(true);
        panPad_->setCursor(Qt::ClosedHandCursor);
        return true;
    }
    if (event->type() == QEvent::MouseMove && dragPosition_) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (!mouse->buttons().testFlag(Qt::LeftButton)) {
            cancelPan();
            return true;
        }
        const auto delta = mouse->position() - *dragPosition_;
        dragPosition_ = mouse->position();
        video_.panBy(delta);
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && dragPosition_
        && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        const auto delta = static_cast<QMouseEvent *>(event)->position() - *dragPosition_;
        cancelPan();
        video_.panBy(delta);
        return true;
    }
    if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide) cancelPan();
    return false;
}

bool ControlWindow::handleFullViewButton(QEvent *event)
{
    using Input = VideoWidget::FullViewInput;
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease:
        if (static_cast<QMouseEvent *>(event)->button() != Qt::LeftButton) return false;
        if (event->type() == QEvent::MouseButtonRelease) {
            video_.endFullViewPreview(Input::ControlMouse);
        } else if (fullViewButton_->isEnabled()) {
            fullViewButton_->setFocus(Qt::MouseFocusReason);
            video_.beginFullViewPreview(Input::ControlMouse);
        }
        return true;
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() != Qt::Key_Space) return false;
        if (key->isAutoRepeat()) return true;
        if (event->type() == QEvent::KeyRelease) video_.endFullViewPreview(Input::ControlKey);
        else if (fullViewButton_->isEnabled()) video_.beginFullViewPreview(Input::ControlKey);
        return true;
    }
    case QEvent::UngrabMouse:
        video_.endFullViewPreview(Input::ControlMouse);
        break;
    case QEvent::FocusOut:
    case QEvent::Hide:
        video_.endFullViewPreview(Input::ControlMouse);
        video_.endFullViewPreview(Input::ControlKey);
        break;
    default:
        break;
    }
    return false;
}

void ControlWindow::closeEvent(QCloseEvent *event)
{
    event->ignore();
    toggle_->setChecked(false);
}

bool ControlWindow::event(QEvent *event)
{
    if (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide) {
        cancelPan();
        video_.cancelFullViewPreview();
    }
    return QWidget::event(event);
}

bool ControlWindow::eventFilter(QObject *object, QEvent *event)
{
    if (object == &main_) {
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide || event->type() == QEvent::WindowStateChange)
            syncVisibility();
    } else if (object == panPad_) {
        if (handlePanPad(event)) return true;
    } else if (object == fullViewButton_) {
        if (handleFullViewButton(event)) return true;
    } else if (event->type() == QEvent::PaletteChange) {
        if (auto *button = qobject_cast<QToolButton *>(object)) {
            const auto icon = button->property("iconName").toString();
            if (!icon.isEmpty()) button->setIcon(Theme::icon(icon, button->palette()));
        }
    } else if (event->type() == QEvent::FocusOut || event->type() == QEvent::UngrabMouse) {
        cancelPan();
    }
    return QWidget::eventFilter(object, event);
}
