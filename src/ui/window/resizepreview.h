#pragma once

#include <QObject>
#include <QTimer>
#include <memory>

class QOpenGLWidget;
class QWidget;

// Present the owner's live contents and native bounds in a single desktop update.
class ResizePreview final : public QObject
{
public:
    ResizePreview(QWidget &window, QOpenGLWidget &video);
    ~ResizePreview() override;
    void setActive(bool active);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    struct Layer;
    bool isCurrent() const;
    void present();
    void restore();

    QWidget &window_;
    QOpenGLWidget &video_;
    std::shared_ptr<Layer> layer_;
    QTimer restoreTimer_;
    bool dirty_ = false;
    bool painting_ = false;
};
