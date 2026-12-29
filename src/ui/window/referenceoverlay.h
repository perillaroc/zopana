#pragma once

#include <QLabel>
#include <functional>

class VideoWidget;

// A sibling of the GL surface. Only the narrow divider receives pointer input.
class ReferenceOverlay final : public QLabel
{
    Q_OBJECT
public:
    explicit ReferenceOverlay(VideoWidget &video, QWidget *parent);
    void setFrame(const QImage &image, int column);
    void setColumn(int column);
    bool cancelDrag();

signals:
    void columnRequested(int column);
    void painted(int column);

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    friend class ComparisonProbe;
    std::function<void(const char *)> trace_;
    void positionDivider();
    void paintDivider();
    static void drawDivider(QPainter &p, qreal line, QSize size, qreal ratio, QColor outline);
    void dragTo(double x);
    VideoWidget &video_;
    QWidget *divider_;
    int column_ = -1;
    double lastX_ = 0;
    bool dragging_ = false;
};
