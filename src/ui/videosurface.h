#pragma once

#include <QWidget>
#include <QTimer>

class QAction;
class QImage;
class QLabel;
class QToolButton;
class VideoWidget;

class VideoSurface final : public QWidget
{
    Q_OBJECT
public:
    explicit VideoSurface(VideoWidget *video, QWidget *parent = nullptr);
    void setReferenceFrame(const QImage &image, const QString &notice);
    void setControls(QWidget *controls);
    void setOpenAction(QAction *open);
    void setEmptyState(bool empty);
    void setFullscreen(bool fullscreen, int topInset);
    int overlayTop() const { return 24 + topInset_; }
    void showOsd(const QString &kind, const QString &text, int milliseconds = 1200);
    bool dismissOsd(const QString &kind = {});
    void showCaptureSaved(const QString &path, QAction *openFolder);

signals:
    void overlayTopChanged();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void arrange();
    void positionEmptyState();
    void positionNotices();
    void raiseNotice(QWidget *notice);
    VideoWidget *video_;
    QLabel *referenceImage_, *referenceNotice_;
    QWidget *controls_ = nullptr;
    QWidget *emptyState_ = nullptr;
    QLabel *osd_;
    QToolButton *captureFolder_;
    QTimer osdTimer_;
    bool fullscreen_ = false;
    bool empty_ = false;
    int topInset_ = 0;
};
