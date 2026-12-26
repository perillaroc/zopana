#pragma once

#include <QLabel>
#include <optional>

class VideoWidget;

// F7 has two pointer conventions. Pan moves the picture while navigation
// moves the visible region in a full, display-oriented representation.
class FramingPad final : public QLabel
{
    Q_OBJECT
public:
    explicit FramingPad(VideoWidget &video);
    void setNavigation(bool enabled);
    bool navigation() const { return navigation_; }
    QRectF mapPicture() const;
    QRectF mapOutline() const;
    void cancelDrag();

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

    VideoWidget &video_;
    std::optional<QPointF> dragPosition_;
    bool navigation_ = false;
};
