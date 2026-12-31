#include "theme.h"

#include <QApplication>
#include <QFile>
#include <QFocusEvent>
#include <QIconEngine>
#include <QPainter>
#include <QSlider>
#include <QStyle>
#include <QStyleHints>
#include <QSvgRenderer>
#include <QTimer>
#include <QToolButton>
#include <QWidget>
#include <windows.h>

static void initializePlayerResources()
{
    Q_INIT_RESOURCE(player);
}

namespace {
bool systemHighContrast()
{
    HIGHCONTRASTW contrast{sizeof(contrast)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0)
        && (contrast.dwFlags & HCF_HIGHCONTRASTON);
}

QColor systemColor(int index)
{
    const COLORREF color = GetSysColor(index);
    return {GetRValue(color), GetGValue(color), GetBValue(color)};
}

class SvgIcon final : public QIconEngine
{
public:
    SvgIcon(QByteArray data, QPalette palette, bool primary)
        : data_(std::move(data)), palette_(std::move(palette)), primary_(primary) {}
    QIconEngine *clone() const override { return new SvgIcon(*this); }
    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override
    {
        const auto role = primary_ || mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::ButtonText;
        const QColor color = mode == QIcon::Disabled ? palette_.color(QPalette::Disabled, QPalette::ButtonText) : palette_.color(role);
        auto svg = data_;
        svg.replace("currentColor", color.name().toUtf8());
        QSvgRenderer renderer(svg);
        renderer.render(painter, rect);
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1);
    }
    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
        // The palette belongs to this engine. Keep just its most recent raster.
        const QSize pixels = size * scale;
        if (raster_.size() != pixels || raster_.devicePixelRatio() != scale || mode_ != mode || state_ != state) {
            raster_ = QPixmap(pixels);
            raster_.setDevicePixelRatio(scale);
            raster_.fill(Qt::transparent);
            mode_ = mode;
            state_ = state;
            QPainter painter(&raster_);
            paint(&painter, QRect(QPoint(), size), mode, state);
        }
        return raster_;
    }
private:
    QByteArray data_;
    QPalette palette_;
    bool primary_;
    QPixmap raster_;
    QIcon::Mode mode_ = QIcon::Normal;
    QIcon::State state_ = QIcon::Off;
};

const char stylesheet[] = R"(
QMainWindow, QWidget#controlBar, QWidget#playerTopBar { background:palette(button); }
QWidget#controlBar { border-top:1px solid palette(mid); }
QWidget#playerTopBar { border-bottom:1px solid palette(mid); }
QMenu::item:selected { background:palette(highlight); color:palette(highlighted-text); }
QMenu { background:palette(button); border:1px solid palette(mid); padding:5px; }
QMenu::item { padding:7px 24px 7px 28px; border-radius:3px; }
PlayerMenu::item { padding-left:14px; }
QMenu::item:disabled { color:palette(disabled,button-text); }
QMenu::separator { height:1px; background:palette(mid); margin:5px; }
QTreeWidget#settingsTree { background:palette(base); border:0; border-right:1px solid palette(mid); padding:8px 8px 8px 4px; show-decoration-selected:0; }
QDialog#settingsDialog QLabel[secondary="true"] { color:palette(placeholder-text); }
QDialog#settingsDialog QPushButton { min-height:24px; padding:3px 8px; }
QDialog#settingsDialog QPushButton:default { background:palette(highlight); color:palette(highlighted-text); border:1px solid palette(highlight); border-radius:4px; }
QToolButton { color:palette(button-text); border:1px solid transparent; border-bottom-width:2px; border-radius:5px; padding:6px; }
QToolButton:hover { background:palette(alternate-base); }
QToolButton:pressed { background:palette(mid); }
QToolButton:checked { background:palette(midlight); }
QToolButton[keyboardFocus="true"]:focus { border-bottom-color:palette(highlight); }
QToolButton:disabled { color:palette(disabled,button-text); }
QToolButton::menu-indicator { image:none; }
QToolButton#playPauseButton { background:palette(highlight); color:palette(highlighted-text); }
QToolButton#playPauseButton:disabled { background:palette(alternate-base); }
QToolButton#playPauseButton[keyboardFocus="true"]:focus { border-bottom-color:palette(highlighted-text); }
QToolButton#volumeButton { padding:2px 6px; }
QToolButton#windowCloseButton:hover { background:#a82b35; color:white; }
QWidget#controlWindow QTabWidget::pane { border:0; border-top:1px solid palette(mid); }
QWidget#controlWindow QTabBar::tab { background:palette(window); color:palette(placeholder-text); border-bottom:2px solid transparent; padding:5px 10px; }
QWidget#controlWindow QTabBar::tab:selected { color:palette(window-text); border-bottom-color:palette(highlight); }
QWidget#controlWindow QTabBar::tab:focus { background:palette(alternate-base); }
QWidget#controlWindow QToolButton { background:palette(button); padding:3px 5px; }
QWidget#controlWindow QToolButton#controlBackSmall, QWidget#controlWindow QToolButton#controlForwardSmall { padding-right:20px; }
QWidget#controlWindow QToolButton:hover { background:palette(alternate-base); }
QWidget#controlWindow QToolButton:pressed { background:palette(mid); }
QWidget#controlWindow QToolButton:checked { background:palette(midlight); }
QWidget#controlWindow QToolButton:disabled { background:palette(window); }
QWidget#controlWindow QToolButton[keyboardFocus="true"]:focus { border-bottom-color:palette(highlight); }
QWidget#controlWindow QToolButton::menu-button { width:14px; border:0; border-left:1px solid palette(mid); background:palette(button); }
QWidget#controlWindow QToolButton::menu-button:hover { background:palette(alternate-base); }
QWidget#controlWindow QToolButton::menu-button:disabled { background:palette(window); }
QLabel#controlPanPad { background:palette(button); border-radius:5px; }
QWidget#controlWindow QToolButton#controlPinReferenceFrame:enabled { background:palette(midlight); }
QWidget#controlWindow QToolButton#controlPinReferenceFrame:hover { border-color:palette(highlight); }
QLabel#controlFrameHint { color:palette(placeholder-text); }
QLabel#controlPinnedThumbnail { background:palette(button); border-radius:4px; }
QLabel#controlSectionTitle { font-weight:600; }
QFrame#controlRowDivider { border:0; background:palette(mid); }
QLabel#controlRowLabel, QLabel#zoomLabel, QLabel#rateLabel, QLabel#durationTimeLabel, QLabel#emptyDropHint, QLabel#playlistNoResults { color:palette(placeholder-text); }
QToolButton#emptyOpenButton { background:palette(midlight); padding:4px 10px; }
QToolButton#emptyOpenButton:hover { background:palette(alternate-base); }
QToolButton#playlistEmptyAddButton { border:1px solid palette(mid); padding:4px 10px; }
QLabel#playlistCount { font-weight:600; }
QLineEdit#playlistSearch { background:palette(button); border:1px solid palette(mid); border-radius:4px; padding:4px 7px; }
QLineEdit#playlistSearch:focus { border-color:palette(highlight); }
QListView#playlistView { border:0; outline:0; selection-background-color:palette(midlight); selection-color:palette(text); }
QLabel#playerOsd, QLabel#referenceFrameNotice { background:palette(button); color:palette(text); border:1px solid palette(mid); border-radius:6px; }
QSlider { border:2px solid transparent; outline:0; }
QSlider::groove:horizontal { height:4px; background:palette(mid); border-radius:2px; }
QSlider::sub-page:horizontal { background:palette(highlight); border-radius:2px; }
QSlider::handle:horizontal { width:10px; margin:-3px 0; background:palette(highlight); border-radius:5px; }
QSlider[keyboardFocus="true"]::handle:horizontal:focus { background:palette(text); }
QSlider::handle:horizontal:disabled { background:palette(disabled,button-text); }
QToolTip { background:palette(button); color:palette(text); border:1px solid palette(mid); padding:5px; }
)";
}

namespace Theme {
QIcon icon(const QString &name, const QPalette &palette, bool primary)
{
    QFile file(":/icons/lucide/" + name + ".svg");
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QIcon(new SvgIcon(file.readAll(), palette, primary && !qApp->property("playerHighContrast").toBool()));
}

void drawSelectionBorder(QPainter &painter, const QWidget &widget)
{
    // The system palette path has no stylesheet to distinguish checked tools.
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(widget.palette().highlight(), 1.5));
    painter.drawRoundedRect(QRectF(widget.rect()).adjusted(1, 1, -1, -1), 5, 5);
    painter.restore();
}

Controller::Controller(QApplication &app, QObject *parent) : QObject(parent), app_(app)
{
    static const bool initialized = [] { initializePlayerResources(); return true; }();
    Q_UNUSED(initialized);
    app_.setWindowIcon(QIcon(QStringLiteral(":/brand/zopana.svg")));
    app_.installNativeEventFilter(this);
    app_.installEventFilter(this);
    apply(systemHighContrast());
}

Controller::~Controller() { app_.removeEventFilter(this); app_.removeNativeEventFilter(this); }

bool Controller::eventFilter(QObject *object, QEvent *event)
{
    switch (event->type()) {
    case QEvent::FocusIn:
    case QEvent::MouseButtonPress:
    case QEvent::KeyPress: {
        auto *widget = qobject_cast<QWidget *>(object);
        if (!widget || (!qobject_cast<QToolButton *>(widget) && !qobject_cast<QSlider *>(widget))) break;
        bool keyboardFocus = event->type() == QEvent::KeyPress;
        if (event->type() == QEvent::FocusIn) {
            const auto reason = static_cast<QFocusEvent *>(event)->reason();
            keyboardFocus = reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason || reason == Qt::ShortcutFocusReason;
        }
        if (widget->property("keyboardFocus").toBool() != keyboardFocus) {
            widget->setProperty("keyboardFocus", keyboardFocus);
            if (!highContrast_) { widget->style()->unpolish(widget); widget->style()->polish(widget); widget->update(); }
        }
        break;
    }
    default: break;
    }
    return false;
}

void Controller::apply(bool highContrast)
{
    highContrast_ = highContrast;
    app_.setProperty("playerHighContrast", highContrast);
    // Remove palette-dependent style caches before changing their inputs.
    app_.setStyleSheet({});
    QPalette palette;
    if (highContrast) {
        app_.styleHints()->unsetColorScheme();
        for (auto [role, index] : {std::pair{QPalette::Window, COLOR_WINDOW}, {QPalette::WindowText, COLOR_WINDOWTEXT},
                {QPalette::Base, COLOR_WINDOW}, {QPalette::Text, COLOR_WINDOWTEXT},
                {QPalette::Button, COLOR_BTNFACE}, {QPalette::ButtonText, COLOR_BTNTEXT},
                {QPalette::Accent, COLOR_HIGHLIGHT}, {QPalette::Highlight, COLOR_HIGHLIGHT}, {QPalette::HighlightedText, COLOR_HIGHLIGHTTEXT},
                {QPalette::Link, COLOR_HOTLIGHT}, {QPalette::LinkVisited, COLOR_HOTLIGHT},
                {QPalette::ToolTipBase, COLOR_INFOBK}, {QPalette::ToolTipText, COLOR_INFOTEXT}})
            palette.setColor(role, systemColor(index));
        palette.setColor(QPalette::Disabled, QPalette::Text, systemColor(COLOR_GRAYTEXT));
        palette.setColor(QPalette::Disabled, QPalette::ButtonText, systemColor(COLOR_GRAYTEXT));
    } else {
        app_.styleHints()->setColorScheme(Qt::ColorScheme::Dark);
        for (auto [role, color] : {std::pair{QPalette::Window, Window}, {QPalette::WindowText, Text},
                {QPalette::Base, Window}, {QPalette::AlternateBase, Raised}, {QPalette::Button, Surface},
                {QPalette::ButtonText, Text}, {QPalette::Text, Text}, {QPalette::Mid, Border}, {QPalette::Midlight, Selected},
                {QPalette::Accent, Accent}, {QPalette::Highlight, Accent}, {QPalette::HighlightedText, AccentText},
                {QPalette::Link, Accent}, {QPalette::LinkVisited, Secondary},
                {QPalette::PlaceholderText, Secondary}, {QPalette::ToolTipBase, Surface}, {QPalette::ToolTipText, Text}})
            palette.setColor(role, QColor(color));
        palette.setColor(QPalette::Disabled, QPalette::Text, QColor(Disabled));
        palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(Disabled));
    }
    app_.setPalette(palette);
    // Stylesheets leave resolved widget palettes behind when unpolished.
    // Reset them as well, including menus and existing modal dialogs.
    for (auto *widget : app_.allWidgets()) widget->setPalette(palette);
    if (!highContrast) app_.setStyleSheet(QString::fromLatin1(stylesheet));
    emit applied();
}

bool Controller::nativeEventFilter(const QByteArray &, void *message, qintptr *)
{
    const auto *event = static_cast<MSG *>(message);
    if ((event->message == WM_SETTINGCHANGE || event->message == WM_SYSCOLORCHANGE) && !pending_) {
        pending_ = true;
        QTimer::singleShot(0, this, [this] {
            pending_ = false;
            const bool contrast = systemHighContrast();
            if (contrast || contrast != highContrast_) apply(contrast);
        });
    }
    return false;
}
}
