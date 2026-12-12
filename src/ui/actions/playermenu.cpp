#include "playermenu.h"
#include "ui/theme.h"

#include <QAction>
#include <QKeyEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QScopedValueRollback>
#include <QStyleOptionMenuItem>
#include <algorithm>

PlayerMenu *PlayerMenu::submenu(const QString &title, const char *name, const char *icon)
{
    auto *menu = new PlayerMenu(title, this);
    menu->setObjectName(QString::fromLatin1(name));
    menu->iconName_ = icon;
    if (icon) menu->setIcon(Theme::icon(icon, menu->palette()));
    addMenu(menu);
    return menu;
}

void PlayerMenu::followActionAvailability()
{
    const auto update = [this] {
        menuAction()->setEnabled(std::ranges::any_of(actions(), [](const QAction *action) {
            return action->isEnabled() && action->isVisible() && !action->isSeparator();
        }));
    };
    for (auto *action : actions()) connect(action, &QAction::changed, this, update);
    update();
}

void PlayerMenu::changeEvent(QEvent *event)
{
    QMenu::changeEvent(event);
    if (iconName_ && event->type() == QEvent::PaletteChange) setIcon(Theme::icon(iconName_, palette()));
}

void PlayerMenu::initStyleOption(QStyleOptionMenuItem *option, const QAction *action) const
{
    QMenu::initStyleOption(option, action);
    if (!paintingItems_) return;
    const auto tab = option->text.indexOf('\t');
    if (tab >= 0) option->text.truncate(tab);
    if (option->checkType == QStyleOptionMenuItem::Exclusive) option->checked = false;
}

void PlayerMenu::paintEvent(QPaintEvent *event)
{
    // Keep Qt's measured shortcut column when painting its contents separately.
    sizeHint();
    {
        const QScopedValueRollback guard(paintingItems_, true);
        QMenu::paintEvent(event);
    }

    QPainter painter(this);
    painter.setClipRegion(event->region());
    painter.setRenderHint(QPainter::Antialiasing);
    for (auto *action : actions()) {
        const auto rect = actionGeometry(action);
        if (!rect.intersects(event->rect()) || action->isSeparator()) continue;
        QStyleOptionMenuItem option;
        initStyleOption(&option, action);
        const bool enabled = action->isEnabled();
        const auto role = enabled && activeAction() == action ? QPalette::HighlightedText : QPalette::Text;
        const auto color = option.palette.color(enabled ? QPalette::Active : QPalette::Disabled, role);
        const auto tab = option.text.indexOf('\t');
        if (tab >= 0) {
            painter.setFont(option.font);
            painter.setPen(color);
            painter.drawText(rect.adjusted(0, 0, -12, 0), Qt::AlignRight | Qt::AlignVCenter | Qt::TextSingleLine,
                option.text.mid(tab + 1));
        }
        if (option.checkType == QStyleOptionMenuItem::Exclusive && option.checked) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawEllipse(QPointF(rect.left() + 8, rect.center().y() + .5), 3, 3);
        }
    }
}

void PlayerMenu::keyPressEvent(QKeyEvent *event)
{
    if ((event->key() == Qt::Key_Escape || event->key() == Qt::Key_Left)
        && !(event->modifiers() & ~Qt::KeypadModifier)) {
        hide();
        event->accept();
        return;
    }
    QMenu::keyPressEvent(event);
}
