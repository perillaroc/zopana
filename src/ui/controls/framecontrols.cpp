#include "framecontrols.h"
#include "capture/captureservice.h"
#include "ui/actions/playeractions.h"
#include "ui/dialogs/playbackdialogs.h"
#include "ui/theme.h"

#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
// The same actions toggle in menus and via shortcuts. In the panel, clicking
// the currently selected display again must leave it selected.
class DisplayButton final : public QToolButton
{
public:
    DisplayButton()
    {
        setCheckable(true);
        setFocusPolicy(Qt::StrongFocus);
        setToolButtonStyle(Qt::ToolButtonTextOnly);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        setMinimumHeight(32);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QToolButton::paintEvent(event);
        if (!isChecked()) return;
        QPainter painter(this);
        Theme::drawSelectionBorder(painter, *this);
    }

    void nextCheckState() override
    {
        if (!isChecked()) QToolButton::nextCheckState();
    }
};

QToolButton *command(QAction *action, const char *name, const QString &text, bool mode = false)
{
    QToolButton *button = mode ? new DisplayButton : new QToolButton;
    button->setObjectName(name);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setMinimumHeight(30);
    button->setIconSize({16, 16});
    button->setToolButtonStyle(mode ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
    PlayerActions::bindButton(*button, action);
    action->setIconText(text);
    const auto label = [button, action] {
        button->setAccessibleName(action->iconText());
        button->setAccessibleDescription(action->toolTip());
    };
    QObject::connect(action, &QAction::changed, button, label);
    label();
    return button;
}
}

FrameControls::FrameControls(Player &player, PlayerActions &actions, CaptureService &captures)
    : player_(player), captures_(captures)
{
    using Id = PlayerActions::Id;
    auto *rows = new QVBoxLayout(this);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(5);
    auto *header = new QHBoxLayout;
    header->setSpacing(4);
    rows->addLayout(header);
    auto *title = new QLabel(tr("Frame comparison"));
    title->setObjectName("controlSectionTitle");
    header->addWidget(title, 1);
    header->addWidget(command(actions.get(Id::FrameBackward), "controlReferenceFrameBackward", tr("Previous")));
    header->addWidget(command(actions.get(Id::FrameForward), "controlReferenceFrameForward", tr("Next")));

    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    rows->addLayout(row);
    thumbnail_ = new QLabel;
    thumbnail_->setObjectName("controlPinnedThumbnail");
    thumbnail_->setAccessibleName(tr("Pinned frame"));
    thumbnail_->setFixedSize(60, 36);
    thumbnail_->setAlignment(Qt::AlignCenter);
    row->addWidget(thumbnail_);
    time_ = new QLabel;
    time_->setObjectName("controlPinnedTime");
    time_->setAccessibleName(tr("Reference time"));
    row->addWidget(time_, 1);
    pin_ = command(actions.get(Id::PinReferenceFrame), "controlPinReferenceFrame", tr("Pin current frame"));
    pin_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    pin_->setMinimumHeight(34);
    row->addWidget(pin_);
    clear_ = command(actions.get(Id::ClearReferenceFrame), "controlClearReferenceFrame", tr("Clear"));
    row->addWidget(clear_);

    modes_ = new QWidget;
    auto *modes = new QHBoxLayout(modes_);
    modes->setContentsMargins(0, 0, 0, 0);
    modes->setSpacing(4);
    rows->addWidget(modes_);
    current_ = new DisplayButton;
    current_->setObjectName("controlCurrentFrame");
    current_->setText(tr("Current"));
    current_->setAccessibleName(tr("Current frame"));
    connect(current_, &QToolButton::clicked, &captures_, &CaptureService::showLiveViewport);
    modes->addWidget(current_, 1);
    modes->addWidget(command(actions.get(Id::ToggleReferenceFrame), "controlToggleReferenceFrame", tr("Reference"), true), 1);
    modes->addWidget(command(actions.get(Id::CompareFrames), "controlCompareFrames", tr("Slide to compare"), true), 1);
    hint_ = new QLabel;
    hint_->setObjectName("controlFrameHint");
    hint_->setAlignment(Qt::AlignCenter);
    rows->addWidget(hint_);

    connect(&captures_, &CaptureService::referenceChanged, this, &FrameControls::updateReference);
    connect(&player_, &Player::pausedChanged, this, &FrameControls::updateHint);
    updateReference();
}

bool FrameControls::event(QEvent *event)
{
    if (event->type() == QEvent::DevicePixelRatioChange || event->type() == QEvent::Show)
        updateThumbnail();
    return QWidget::event(event);
}

void FrameControls::updateThumbnail()
{
    const auto *frame = captures_.pinnedReference();
    if (!frame) {
        thumbnail_->clear();
        thumbnailKey_ = 0;
        return;
    }
    const auto ratio = devicePixelRatioF();
    if (!isVisible() || (thumbnailKey_ == frame->image.cacheKey() && thumbnail_->pixmap().devicePixelRatio() == ratio))
        return;
    auto image = frame->image.scaled(thumbnail_->size() * ratio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    image.setDevicePixelRatio(ratio);
    thumbnail_->setPixmap(QPixmap::fromImage(std::move(image)));
    thumbnailKey_ = frame->image.cacheKey();
}

void FrameControls::updateReference()
{
    const auto *frame = captures_.pinnedReference();
    const bool pinned = frame != nullptr;
    const bool restoreFocus = !pinned && (clear_->hasFocus() || (focusWidget() && modes_->isAncestorOf(focusWidget())));
    thumbnail_->setVisible(pinned);
    time_->setVisible(pinned);
    time_->setText(frame ? PlaybackDialogs::timestamp(frame->position) : QString());
    clear_->setVisible(pinned);
    pin_->defaultAction()->setIconText(pinned ? tr("Replace") : tr("Pin current frame"));
    modes_->setVisible(pinned);
    current_->setChecked(captures_.display() == CaptureService::Display::Current);
    if (restoreFocus && pin_->isEnabled()) pin_->setFocus();
    updateThumbnail();
    updateHint();
}

void FrameControls::updateHint()
{
    const bool pinned = captures_.hasReference();
    hint_->setVisible(!pinned || !player_.paused());
    hint_->setText(pinned ? tr("Pause to compare") : tr("Pin a frame to review it or compare frames."));
}
