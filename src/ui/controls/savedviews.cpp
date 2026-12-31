#include "savedviews.h"
#include "framingpad.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
QString location(QPointF focus)
{
    const auto offset = focus - QPointF(.5, .5);
    if (qMax(qAbs(offset.x()), qAbs(offset.y())) < .08) return SavedViews::tr("Center");
    if (qAbs(offset.x()) > qAbs(offset.y())) return offset.x() < 0 ? SavedViews::tr("Left") : SavedViews::tr("Right");
    return offset.y() < 0 ? SavedViews::tr("Top") : SavedViews::tr("Bottom");
}

// A location is always projected onto the navigator's current image. The
// player stores no screenshots here, even when both locations are filled.
class ViewCard final : public QToolButton
{
public:
    ViewCard(VideoWidget &video, FramingPad &pad, VideoWidget::ViewSlot slot, QAction *recall)
        : video_(video), pad_(pad), slot_(slot)
    {
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        PlayerActions::bindButton(*this, recall);
        connect(&pad_, &FramingPad::previewChanged, this, qOverload<>(&QWidget::update));
        connect(&video_, &VideoWidget::viewChanged, this, [this] { refresh(false); });
        connect(recall, &QAction::changed, this, [this] { refresh(); });
    }

    QSize sizeHint() const override
    {
        const auto fm = fontMetrics();
        const int label = qMax(fm.horizontalAdvance(location_), fm.horizontalAdvance(QStringLiteral("8.00×")));
        return {72 + label, qMax(48, fm.height() * 2 + 10)};
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

    void refresh(bool force = true)
    {
        const auto projected = video_.savedViewGeometry(slot_);
        if (!projected) {
            projection_.reset();
            setChecked(false);
            return;
        }
        setCheckable(true);
        const auto &current = video_.viewGeometry();
        setChecked(qFuzzyCompare(projected->scale(), current.scale()) && projected->focus() == current.focus());
        // Panning changes selection but not the saved map or its labels.
        if (!force && projection_ == projected) return;
        projection_ = projected;
        const QString name = location(projected->focus());
        const QString level = QStringLiteral("%1×").arg(projected->scale(), 0, 'f', 2);
        if (name != location_ || level != scale_) {
            location_ = name;
            scale_ = level;
            updateGeometry();
        }
        const auto description = defaultAction()->text() + QStringLiteral(" · ") + name + QStringLiteral(" · ") + level;
        if (accessibleName() != description) setAccessibleName(description);
        setAccessibleDescription(defaultAction()->toolTip());
        setToolTip(description + "\n" + defaultAction()->toolTip());
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QStylePainter painter(this);
        QStyleOptionToolButton option;
        initStyleOption(&option);
        option.icon = {};
        option.text.clear();
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
        if (!projection_) return;
        if (isChecked()) {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(palette().highlight(), 1.5));
            painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 5, 5);
        }
        if (!isEnabled()) painter.setOpacity(.6);
        const QRectF area(6, 6, 52, height() - 12);
        pad_.paintMap(painter, *projection_, area);
        const int line = fontMetrics().height();
        painter.setPen(palette().buttonText().color());
        painter.drawText(QRect(64, height() / 2 - line, width() - 66, line), Qt::AlignVCenter, location_);
        painter.setPen(palette().placeholderText().color());
        painter.drawText(QRect(64, height() / 2, width() - 66, line), Qt::AlignVCenter, scale_);
    }

private:
    VideoWidget &video_;
    FramingPad &pad_;
    VideoWidget::ViewSlot slot_;
    std::optional<ViewGeometry> projection_;
    QString location_, scale_;
};
}

SavedViews::SavedViews(PlayerActions &actions, VideoWidget &video, FramingPad &pad)
{
    auto *rows = new QVBoxLayout(this);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(5);
    auto *title = new QHBoxLayout;
    rows->addLayout(title);
    auto *heading = new QLabel(tr("Saved views"));
    heading->setObjectName("controlSectionTitle");
    title->addWidget(heading);
    auto *hint = new QLabel(tr("Saves zoom and position only"));
    hint->setObjectName("controlRowLabel");
    title->addWidget(hint, 1, Qt::AlignRight);
    auto *cards = new QHBoxLayout;
    cards->setSpacing(6);
    rows->addLayout(cards);

    for (const auto command : commands) {
        auto *item = new QWidget;
        auto *row = new QHBoxLayout(item);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(2);
        cards->addWidget(item, 1);
        auto *save = actions.get(command.save);
        auto *add = new QToolButton;
        add->setObjectName(QStringLiteral("controlSaveView%1").arg(command.number));
        PlayerActions::bindButton(*add, save);
        add->setFocusPolicy(Qt::StrongFocus);
        add->setToolButtonStyle(Qt::ToolButtonTextOnly);
        add->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        row->addWidget(add, 1);
        auto *card = new ViewCard(video, pad, command.slot, actions.get(command.recall));
        card->setObjectName(QStringLiteral("controlRecallView%1").arg(command.number));
        add->setMinimumHeight(card->sizeHint().height());
        row->addWidget(card, 1);

        auto *more = new QToolButton;
        more->setObjectName(QStringLiteral("controlViewOptions%1").arg(command.number));
        more->setText(QStringLiteral("•••"));
        more->setToolButtonStyle(Qt::ToolButtonTextOnly);
        more->setAccessibleName(tr("Options for view %1").arg(command.number));
        more->setToolTip(more->accessibleName());
        more->setFocusPolicy(Qt::StrongFocus);
        more->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        auto *menu = new QMenu(more);
        menu->addAction(tr("Replace with current view"), save, &QAction::trigger);
        menu->addAction(tr("Remove view"), &video, [&video, command] { video.clearSavedView(command.slot); });
        more->setMenu(menu);
        more->setPopupMode(QToolButton::InstantPopup);
        row->addWidget(more);
        const auto syncAction = [save, add, more] {
            add->setAccessibleName(save->text());
            add->setAccessibleDescription(save->toolTip());
            more->setEnabled(save->isEnabled());
        };
        connect(save, &QAction::changed, this, syncAction);
        syncAction();
        const auto syncCard = [=, &video] {
            const bool filled = video.hasSavedView(command.slot);
            const bool transferFocus = add->hasFocus() || card->hasFocus() || more->hasFocus();
            item->setVisible(command.number == 1 || filled || video.hasSavedView(VideoWidget::ViewSlot::First));
            card->refresh();
            card->setVisible(filled);
            more->setVisible(filled);
            add->setVisible(!filled);
            if (transferFocus && !item->isHidden()) {
                if (filled) card->setFocus();
                else add->setFocus();
            }
        };
        connect(&video, &VideoWidget::savedViewsChanged, this, syncCard);
        syncCard();
    }
}
