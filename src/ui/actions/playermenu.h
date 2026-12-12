#pragma once

#include <QMenu>

class PlayerMenu final : public QMenu
{
    Q_OBJECT
public:
    using QMenu::QMenu;
    PlayerMenu *submenu(const QString &title, const char *name, const char *icon = nullptr);
    void followActionAvailability();

protected:
    void changeEvent(QEvent *event) override;
    void initStyleOption(QStyleOptionMenuItem *option, const QAction *action) const override;
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    const char *iconName_ = nullptr;
    bool paintingItems_ = false;
};
