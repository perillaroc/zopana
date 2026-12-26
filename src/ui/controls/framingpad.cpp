#include "framingpad.h"
#include "video/videowidget.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

FramingPad::FramingPad(VideoWidget &video) : video_(video)
{
    setObjectName("controlPanPad");
    setAlignment(Qt::AlignCenter);
    setFrameStyle(QFrame::StyledPanel | QFrame::Sunken);
    setMinimumWidth(130);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    connect(&video_, &VideoWidget::viewChanged, this, [this] {
        if (navigation_ && isVisible()) update();
    });
    updateCursor();
}

void FramingPad::setNavigation(bool enabled)
{
    if (navigation_ == enabled) return;
    cancelDrag();
    navigation_ = enabled;
    setMinimumHeight(enabled ? 112 : 0);
    setFocusPolicy(enabled ? Qt::StrongFocus : Qt::ClickFocus);
    updateCursor();
    updateMapActivity();
    update();
}

void FramingPad::updateMapActivity()
{
    const bool active = navigation_ && isEnabled() && isVisible();
    if (mapActive_ == active) return;
    mapActive_ = active;
    emit mapActivityChanged(active);
}

void FramingPad::setPreview(QImage image)
{
    if (preview_.isNull() && image.isNull()) return;
    preview_ = std::move(image);
    update();
}

QRectF FramingPad::mapArea() const
{
    return QRectF(contentsRect()).adjusted(4, 4, -4, -4);
}

QRectF FramingPad::mapPicture() const
{
    return navigation_ && isEnabled() ? video_.viewGeometry().navigationPicture(mapArea()) : QRectF{};
}

QRectF FramingPad::mapOutline() const
{
    return navigation_ && isEnabled() ? video_.viewGeometry().navigationOutline(mapArea()) : QRectF{};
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

void FramingPad::paintEvent(QPaintEvent *event)
{
    QLabel::paintEvent(event);
    const auto picture = mapPicture();
    if (picture.isEmpty()) return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    if (!preview_.isNull()) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(picture, preview_);
    } else {
        painter.fillRect(picture, palette().mid());
        painter.setPen(QColor(255, 255, 255, 55));
        for (int i : {1, 2}) {
            const auto x = picture.left() + picture.width() * i / 3;
            const auto y = picture.top() + picture.height() * i / 3;
            painter.drawLine(QPointF(x, picture.top()), QPointF(x, picture.bottom()));
            painter.drawLine(QPointF(picture.left(), y), QPointF(picture.right(), y));
        }
    }
    const auto box = mapOutline();
    if (!box.isEmpty()) {
        QPainterPath shade;
        shade.addRect(picture);
        shade.addRect(box);
        painter.fillPath(shade, QColor(0, 0, 0, 115));
        painter.setPen(QPen(QColor(0, 0, 0, 180), 3));
        painter.drawRect(box);
        painter.setPen(QPen(palette().highlight(), 1.5));
        painter.drawRect(box);
    }
    if (hasFocus()) {
        painter.setPen(QPen(palette().highlight(), 1, Qt::DotLine));
        painter.drawRoundedRect(QRectF(rect()).adjusted(2, 2, -2, -2), 4, 4);
    }
}

void FramingPad::updateCursor()
{
    setCursor(!isEnabled() ? Qt::ArrowCursor : dragPosition_ ? Qt::ClosedHandCursor
        : navigation_ ? Qt::CrossCursor : Qt::OpenHandCursor);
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
    if (navigation_ && !mapPicture().contains(point)) return;
    video_.cancelFullViewPreview();
    if (navigation_ && !hitsOutline(point)) {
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
    if (!delta.isNull())
        video_.panBy(navigation_ ? video_.viewGeometry().navigationPan(mapArea(), delta) : delta);
}

void FramingPad::mouseMoveEvent(QMouseEvent *event)
{
    if (dragPosition_) {
        if (event->buttons().testFlag(Qt::LeftButton)) dragTo(event->position());
        else cancelDrag();
    } else if (navigation_) {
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
