#include "referenceoverlay.h"

#include "capture/framecomparison.h"
#include "video/videowidget.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

ReferenceOverlay::ReferenceOverlay(VideoWidget &video, QWidget *parent)
    : QLabel(parent), video_(video), divider_(new QWidget(parent))
{
    setObjectName("referenceFrameImage");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
    divider_->setObjectName("comparisonDivider");
    divider_->setCursor(Qt::SplitHCursor);
    divider_->setFocusPolicy(Qt::StrongFocus);
    divider_->setAccessibleName(tr("Comparison divider"));
    divider_->setAccessibleDescription(tr("Drag or use the arrow keys to move one pixel at a time"));
    divider_->installEventFilter(this);
    divider_->hide();
}

void ReferenceOverlay::setFrame(const QImage &image, int column)
{
    cancelDrag();
    column_ = column;
    if (image.isNull()) {
        clear();
    } else {
        if (trace_) trace_("pixmapBegin");
        auto frame = QPixmap::fromImage(image);
        frame.setDevicePixelRatio(1);
        setPixmap(frame);
        if (trace_) trace_("pixmapReady");
        lower();
        video_.lower();
    }
    setVisible(!image.isNull());
    const bool split = !image.isNull() && column_ >= 0;
    if (split) {
        positionDivider();
    } else if (divider_->hasFocus()) {
        video_.setFocus(Qt::OtherFocusReason);
    }
    divider_->setVisible(split);
}

void ReferenceOverlay::setColumn(int column)
{
    if (column_ < 0 || column == column_) return;
    const auto ratio = devicePixelRatioF();
    const int from = qFloor(std::min(column_, column) / ratio);
    const int to = qCeil(std::max(column_, column) / ratio);
    column_ = column;
    positionDivider();
    update(from, 0, to - from, height());
}

void ReferenceOverlay::positionDivider()
{
    constexpr int hitWidth = 26;
    const int left = std::clamp(qRound(column_ / devicePixelRatioF()) - hitWidth / 2, 0,
                                std::max(0, width() - hitWidth));
    divider_->setGeometry(x() + left, y(), hitWidth, height());
    divider_->update();
}

void ReferenceOverlay::paintEvent(QPaintEvent *)
{
    const auto frame = pixmap();
    if (frame.isNull() || frame.size() != size() * devicePixelRatioF()) return;
    const int columns = column_ < 0 ? frame.width() : column_;
    if (columns > 0) {
        QPainter painter(this);
        const auto scale = 1 / devicePixelRatioF();
        painter.scale(scale, scale);
        const QRect source(0, 0, columns, frame.height());
        painter.drawPixmap(source, frame, source);
    }
    emit painted(column_);
}

void ReferenceOverlay::paintDivider()
{
    QPainter p(divider_);
    const auto ratio = devicePixelRatioF();
    const auto line = (std::clamp(column_, 0, pixmap().width() - 1) + .5) / ratio - (divider_->x() - x());
    const auto outline = divider_->hasFocus() ? palette().highlight().color() : Qt::white;
    drawDivider(p, line, QSize(divider_->width(), height()), ratio, outline);
}

void ReferenceOverlay::drawDivider(QPainter &p, qreal line, QSize size, qreal ratio, QColor outline)
{
    // A tall translucent fill can start Qt raster workers for just a few pixels per row.
    const int rows = qMax(1, int(64 / ratio));
    for (int y = 0; y < size.height(); y += rows)
        p.fillRect(QRectF(line - 1.5, y, 3, qMin(rows, size.height() - y)), QColor(0, 0, 0, 150));
    p.fillRect(QRectF(line - .5 / ratio, 0, 1 / ratio, size.height()), Qt::white);

    p.setRenderHint(QPainter::Antialiasing);
    p.translate(size.width() / 2., size.height() / 2.);
    p.setPen(QPen(outline, 1.5));
    p.setBrush(QColor(22, 26, 32, 230));
    const QRectF grip(-11.5, -16, 23, 32);
    // Clip the original curves to preserve the antialiased edges. At high DPI
    // retracing the curves for every band costs more than a single draw.
    if (ratio <= 2.25) {
        const auto area = grip.adjusted(-2, -2, 2, 2).toAlignedRect();
        const int band = int(24 / ratio);
        for (int y = area.top(); y <= area.bottom(); y += band) {
            p.save();
            p.setClipRect(QRect(area.left(), y, area.width(), band), Qt::IntersectClip);
            p.drawRoundedRect(grip, 8, 8);
            p.restore();
        }
    } else {
        p.drawRoundedRect(grip, 8, 8);
    }
    p.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (int sign : {-1, 1})
        p.drawPolyline(QPolygonF{{3. * sign, -3}, {6. * sign, 0}, {3. * sign, 3}});
}

bool ReferenceOverlay::cancelDrag()
{
    if (!dragging_) return false;
    dragging_ = false;
    if (QWidget::mouseGrabber() == divider_) divider_->releaseMouse();
    video_.setControlGestureActive(false);
    return true;
}

void ReferenceOverlay::dragTo(double x)
{
    if (width() <= 0 || x == lastX_) return;
    lastX_ = x;
    emit columnRequested(FrameComparison::columnAt(x / width(), pixmap().width()));
}

bool ReferenceOverlay::eventFilter(QObject *object, QEvent *event)
{
    if (object != divider_) return QLabel::eventFilter(object, event);
    switch (event->type()) {
    case QEvent::Paint:
        paintDivider();
        return true;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
        if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            divider_->setFocus(Qt::MouseFocusReason);
            lastX_ = divider_->x() - x() + static_cast<QMouseEvent *>(event)->position().x();
            dragging_ = true;
            video_.setControlGestureActive(true);
            divider_->grabMouse();
            return true;
        }
        break;
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (!dragging_) break;
        const bool release = event->type() == QEvent::MouseButtonRelease;
        if (release ? mouse->button() == Qt::LeftButton : mouse->buttons().testFlag(Qt::LeftButton))
            dragTo(divider_->x() - x() + mouse->position().x());
        if (release || !(mouse->buttons() & Qt::LeftButton)) cancelDrag();
        return true;
    }
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress: {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
            if (event->type() == QEvent::KeyPress)
                emit columnRequested(column_ + (key->key() == Qt::Key_Left ? -1 : 1));
            key->accept();
            return true;
        }
        break;
    }
    case QEvent::Hide:
    case QEvent::WindowDeactivate:
    case QEvent::UngrabMouse:
    case QEvent::FocusOut:
        cancelDrag();
        divider_->update();
        break;
    case QEvent::FocusIn:
        divider_->update();
        break;
    default:
        break;
    }
    return false;
}
