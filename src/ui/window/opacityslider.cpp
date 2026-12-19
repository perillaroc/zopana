#include "opacityslider.h"

#include <QMouseEvent>
#include <QStyleOptionSlider>
#include <QToolTip>
#include <QWheelEvent>

OpacitySlider::OpacitySlider(QWidget *parent) : QSlider(Qt::Horizontal, parent)
{
    setObjectName("opacitySlider");
    setAccessibleName(tr("Window opacity"));
    setRange(WindowOpacity::minimum, 100);
    setValue(opacity_.percent);
    setFocusPolicy(Qt::TabFocus);
    setMinimumHeight(24);
    setTracking(false);
    connect(this, &QSlider::sliderPressed, this, [this] { emit feedbackRequested(value(), true); });
    connect(this, &QSlider::sliderMoved, this, &OpacitySlider::preview);
    connect(this, &QSlider::sliderReleased, this, [this] { emit feedbackRequested(sliderPosition()); });
    connect(this, &QSlider::actionTriggered, this, [this](int action) {
        if (action != SliderMove) emit feedbackRequested(sliderPosition());
    });
    connect(this, &QSlider::valueChanged, this, [this](int percent) {
        setOpacity(opacity_.withPercent(percent));
    });
    preview(value());
}

void OpacitySlider::setOpacity(WindowOpacity opacity)
{
    cancelDrag();
    if (opacity_ == opacity) return;
    opacity_ = opacity;
    beforeClick_ = opacity_;
    setValue(opacity_.percent);
    preview(opacity_.percent);
    emit opacityChanged();
}

void OpacitySlider::preview(int percent)
{
    if (isSliderDown()) emit feedbackRequested(percent, true);
    else setToolTip(tr("Window opacity %1% · Double-click to restore 100%").arg(percent));
    emit previewChanged(percent);
}

void OpacitySlider::cancelDrag()
{
    if (!isSliderDown()) return;
    setSliderPosition(value());
    setSliderDown(false);
}

bool OpacitySlider::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip && isSliderDown()) return true;
    if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide)
        cancelDrag();
    return QSlider::event(event);
}

void OpacitySlider::moveTo(int x)
{
    // The compact track has fewer pixels than selectable percentages.
    if (handlePressX_ == x) {
        setSliderPosition(value());
        return;
    }
    QStyleOptionSlider option;
    initStyleOption(&option);
    const auto groove = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, this);
    const auto handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
    setSliderPosition(QStyle::sliderValueFromPosition(minimum(), maximum(), x - handleOffset_ - groove.left(),
                                                      groove.width() - handle.width(), option.upsideDown));
}

void OpacitySlider::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) { event->ignore(); return; }
    QToolTip::hideText();
    QStyleOptionSlider option;
    initStyleOption(&option);
    const auto handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
    const auto point = event->position().toPoint();
    handlePressX_ = handle.contains(point) ? std::optional(point.x()) : std::nullopt;
    handleOffset_ = handlePressX_ ? point.x() - handle.left() : handle.width() / 2;
    setSliderDown(true);
    moveTo(point.x());
}

void OpacitySlider::mouseMoveEvent(QMouseEvent *event)
{
    if (isSliderDown()) moveTo(event->position().toPoint().x());
}

void OpacitySlider::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !isSliderDown()) return;
    moveTo(event->position().toPoint().x());
    const auto previous = opacity_;
    setSliderDown(false);
    beforeClick_ = previous;
}

void OpacitySlider::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) return;
    // The first click may already have committed a new track position.
    setOpacity(beforeClick_.withPercent(100));
    emit feedbackRequested(value());
}

void OpacitySlider::wheelEvent(QWheelEvent *event)
{
    event->accept();
    if (isSliderDown()) return;
    wheelDelta_ += event->angleDelta().y();
    const int steps = wheelDelta_ / 120;
    wheelDelta_ %= 120;
    if (!steps) return;
    setOpacity(opacity_.withPercent(value() + 5 * steps));
    emit feedbackRequested(value());
}
