#include "framingpad.h"
#include "video/videowidget.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

namespace {
QPointF navigationStep(const QKeyEvent &event)
{
    if (event.modifiers() != Qt::NoModifier) return {};
    switch (event.key()) {
    case Qt::Key_Left: return {1, 0};
    case Qt::Key_Right: return {-1, 0};
    case Qt::Key_Up: return {0, 1};
    case Qt::Key_Down: return {0, -1};
    default: return {};
    }
}
}

FramingPad::FramingPad(VideoWidget &video) : video_(video)
{
    setObjectName("controlPanPad");
    setAccessibleName(tr("Picture navigator"));
    setToolTip(tr("Click to center a detail or drag the box. Scroll to zoom. Use the arrow keys to fine-tune."));
    setAccessibleDescription(toolTip());
    setMinimumSize(130, 112);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    connect(&video_, &VideoWidget::viewChanged, this, [this] {
        if (isVisible()) update();
    });
    updateCursor();
}

void FramingPad::updateMapActivity()
{
    const bool active = isEnabled() && isVisible();
    if (mapActive_ == active) return;
    mapActive_ = active;
    emit mapActivityChanged(active);
}

void FramingPad::setPreview(QImage image)
{
    if (preview_.isNull() && image.isNull()) return;
    preview_ = std::move(image);
    emit previewChanged();
    update();
}

QRectF FramingPad::mapArea() const
{
    return QRectF(contentsRect()).adjusted(4, 4, -4, -4);
}

QRectF FramingPad::mapPicture() const
{
    return isEnabled() ? video_.viewGeometry().navigationPicture(mapArea()) : QRectF{};
}

QRectF FramingPad::mapOutline() const
{
    return isEnabled() ? video_.viewGeometry().navigationOutline(mapArea()) : QRectF{};
}

bool FramingPad::hitsOutline(QPointF point) const
{
    auto box = mapOutline();
    if (box.isEmpty()) return false;
    const auto center = box.center();
    box.setSize(box.size().expandedTo({10, 10}));
    box.moveCenter(center);
    return mapPicture().contains(point) && box.contains(point);
}

void FramingPad::paintMap(QPainter &painter, const ViewGeometry &view, QRectF area) const
{
    const auto picture = view.navigationPicture(area);
    if (picture.isEmpty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    if (!preview_.isNull()) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(picture, preview_);
    } else {
        painter.fillRect(picture, palette().mid());
        painter.setPen(palette().placeholderText().color());
        for (int i : {1, 2}) {
            const auto x = picture.left() + picture.width() * i / 3;
            const auto y = picture.top() + picture.height() * i / 3;
            painter.drawLine(QPointF(x, picture.top()), QPointF(x, picture.bottom()));
            painter.drawLine(QPointF(picture.left(), y), QPointF(picture.right(), y));
        }
    }
    const auto box = view.navigationOutline(area);
    if (!box.isEmpty()) {
        QPainterPath shade;
        shade.addRect(picture);
        shade.addRect(box);
        painter.fillPath(shade, QColor(0, 0, 0, 115));
        painter.setPen(QPen(QColor(0, 0, 0, 180), 3));
        painter.drawRect(box);
        painter.setPen(QPen(Qt::white, 1.5));
        painter.drawRect(box);
    }
    painter.restore();
}

void FramingPad::paintEvent(QPaintEvent *event)
{
    QLabel::paintEvent(event);
    const auto picture = mapPicture();
    QPainter painter(this);
    if (picture.isEmpty()) {
        painter.setPen(palette().windowText().color());
        painter.drawText(contentsRect(), Qt::AlignCenter, tr("No preview"));
        return;
    }
    paintMap(painter, video_.viewGeometry(), mapArea());
    if (preview_.isNull()) {
        const auto label = tr("Position guide");
        const QRectF tag(picture.left() + 3, picture.bottom() - fontMetrics().height() - 7,
            fontMetrics().horizontalAdvance(label) + 10, fontMetrics().height() + 4);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, 165));
        painter.drawRoundedRect(tag, 3, 3);
        painter.setPen(Qt::white);
        painter.drawText(tag, Qt::AlignCenter, label);
    }
    if (hasFocus()) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(palette().highlight(), 1, Qt::DotLine));
        painter.drawRoundedRect(QRectF(rect()).adjusted(2, 2, -2, -2), 4, 4);
    }
}

void FramingPad::updateCursor()
{
    setCursor(!isEnabled() ? Qt::ArrowCursor : dragPosition_ ? Qt::ClosedHandCursor : Qt::CrossCursor);
}

void FramingPad::cancelDrag()
{
    if (!dragPosition_) return;
    dragPosition_.reset();
    if (mouseGrabber() == this) releaseMouse();
    video_.setControlGestureActive(false);
    updateCursor();
}

bool FramingPad::event(QEvent *event)
{
    if (event->type() == QEvent::Show || event->type() == QEvent::Hide || event->type() == QEvent::EnabledChange)
        updateMapActivity();
    if (event->type() == QEvent::EnabledChange) {
        if (!isEnabled()) cancelDrag();
        updateCursor();
    }
    if (event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse || event->type() == QEvent::FocusOut)
        cancelDrag();
    if (isEnabled() && !dragPosition_ && hasFocus()
        && (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)) {
        const auto step = navigationStep(*static_cast<QKeyEvent *>(event));
        if (!step.isNull()) {
            event->accept();
            if (event->type() == QEvent::KeyPress && !video_.gestureActive()) video_.panBy(step);
            return true;
        }
    }
    if (dragPosition_ && (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)
        && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        if (event->type() == QEvent::KeyPress) cancelDrag();
        event->accept();
        return true;
    }
    return QLabel::event(event);
}

void FramingPad::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || video_.gestureActive()) {
        event->ignore();
        return;
    }
    setFocus(Qt::MouseFocusReason);
    const auto point = event->position();
    if (!mapPicture().contains(point)) return;
    video_.cancelFullViewPreview();
    if (!hitsOutline(point)) {
        const auto &view = video_.viewGeometry();
        const auto focus = view.navigationFocus(mapArea(), point);
        if (!focus) return;
        const auto frame = view.frameSize();
        const QPointF target(video_.width() / 2.0 - focus->x() * frame.width(),
                             video_.height() / 2.0 - focus->y() * frame.height());
        video_.panBy(target - view.topLeft());
        return;
    }
    dragPosition_ = point;
    video_.setControlGestureActive(true);
    grabMouse();
    updateCursor();
}

void FramingPad::dragTo(QPointF point)
{
    const auto delta = point - *dragPosition_;
    dragPosition_ = point;
    if (!delta.isNull()) video_.panBy(video_.viewGeometry().navigationPan(mapArea(), delta));
}

void FramingPad::mouseMoveEvent(QMouseEvent *event)
{
    if (dragPosition_) {
        if (event->buttons().testFlag(Qt::LeftButton)) dragTo(event->position());
        else cancelDrag();
    } else {
        const auto point = event->position();
        setCursor(!mapPicture().contains(point) ? Qt::ArrowCursor
            : hitsOutline(point) ? Qt::OpenHandCursor : Qt::CrossCursor);
    }
}

void FramingPad::mouseReleaseEvent(QMouseEvent *event)
{
    if (dragPosition_ && event->button() == Qt::LeftButton) {
        dragTo(event->position());
        cancelDrag();
    }
}

void FramingPad::wheelEvent(QWheelEvent *event)
{
    const double steps = event->pixelDelta().isNull() ? event->angleDelta().y() / 60.0 : event->pixelDelta().y() / 120.0;
    if (steps == 0) {
        event->ignore();
        return;
    }
    if (!dragPosition_) video_.zoomSteps(steps);
    event->accept();
}
