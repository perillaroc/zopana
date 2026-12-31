#pragma once

#include <QAbstractNativeEventFilter>
#include <QIcon>
#include <QObject>
#include <QPalette>

class QApplication;
class QPainter;
class QWidget;

namespace Theme {
// Keep colors in one place; QSS refers to palette roles rather than copies.
inline constexpr auto Window = "#1d1c23";
inline constexpr auto Surface = "#24232c";
inline constexpr auto Raised = "#32303a";
inline constexpr auto Border = "#3a3843";
inline constexpr auto Text = "#efedf5";
inline constexpr auto Secondary = "#b6b2c2";
inline constexpr auto Disabled = "#938c9f";
inline constexpr auto Accent = "#d7baf8";
inline constexpr auto AccentText = "#30223f";
inline constexpr auto TimelineRemaining = "#696675";
inline constexpr auto Selected = "#3c2e50";

QIcon icon(const QString &name, const QPalette &palette, bool primary = false);
void drawSelectionBorder(QPainter &painter, const QWidget &widget);

class Controller final : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT
public:
    explicit Controller(QApplication &app, QObject *parent = nullptr);
    ~Controller() override;
    void apply(bool highContrast);
    bool highContrast() const { return highContrast_; }
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

signals:
    void applied();

private:
    QApplication &app_;
    bool highContrast_ = false;
    bool pending_ = false;
};
}
