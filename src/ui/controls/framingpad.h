#pragma once

#include <QImage>
#include <QLabel>
#include <optional>

class VideoWidget;
class ViewGeometry;

// The navigator moves the visible region. Dragging on the video itself
// continues to move the picture.
class FramingPad final : public QLabel
{
    Q_OBJECT
public:
    explicit FramingPad(VideoWidget &video);
    QRectF mapPicture() const;
    QRectF mapOutline() const;
    void cancelDrag();
    void setPreview(QImage image);
    const QImage &preview() const { return preview_; }
    void paintMap(QPainter &painter, const ViewGeometry &view, QRectF area) const;

signals:
    void mapActivityChanged(bool active);
    void previewChanged();

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    QRectF mapArea() const;
    bool hitsOutline(QPointF point) const;
    void dragTo(QPointF point);
    void updateCursor();
    void updateMapActivity();

    VideoWidget &video_;
    std::optional<QPointF> dragPosition_;
    QImage preview_;
    bool mapActive_ = false;
};
