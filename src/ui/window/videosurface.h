#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

class QAction;
class QImage;
class QLabel;
class QPushButton;
class QToolButton;
class VideoWidget;
class ReferenceOverlay;

class VideoSurface final : public QWidget
{
    Q_OBJECT
public:
    explicit VideoSurface(VideoWidget *video, QWidget *parent = nullptr);
    void setReferenceFrame(const QImage &image, const QString &notice, int column = -1,
                           const QString &compactNotice = {});
    ReferenceOverlay &referenceOverlay() const { return *referenceImage_; }
    void setControls(QWidget *controls);
    void setOpenAction(QAction *open);
    void setEmptyState(bool empty);
    void setFullscreen(bool fullscreen, int topInset);
    int overlayTop() const { return 24 + topInset_; }
    void showResumePrompt(int seconds);
    void hideResumePrompt();
    bool resumePromptVisible() const { return resumePrompt_->isVisible(); }
    bool resumePromptOpen() const { return !resumePrompt_->isHidden(); }
    void setOpeningNotice(const QString &notice);
    void showOsd(const QString &kind, const QString &text, int milliseconds = 1200);
    void showOpacityOsd(int percent, bool dragging = false);
    void showToggleOsd(const QString &label, bool enabled);
    bool dismissOsd(const QString &kind = {});
    void showCaptureSaved(const QString &path, QAction *openFolder);

signals:
    void resumeChosen(bool resume);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void setupResumePrompt();
    void positionResumePrompt();
    void arrange();
    void positionEmptyState();
    void positionNotices();
    void raiseNotice(QWidget *notice);
    VideoWidget *video_;
    ReferenceOverlay *referenceImage_;
    QLabel *referenceNotice_;
    QWidget *controls_ = nullptr;
    QWidget *emptyState_ = nullptr;
    QLabel *osd_;
    QToolButton *captureFolder_;
    QWidget *resumePrompt_;
    QLabel *resumeText_;
    QPushButton *resumeButton_;
    QTimer osdTimer_;
    QString openingNotice_;
    QElapsedTimer openingTime_;
    bool zoomHidePending_ = false;
    bool fullscreen_ = false;
    bool empty_ = false;
    int topInset_ = 0;
};
