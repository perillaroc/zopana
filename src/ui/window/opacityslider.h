#pragma once

#include "settings/preferences.h"
#include <QSlider>
#include <optional>

class OpacitySlider final : public QSlider
{
    Q_OBJECT
public:
    explicit OpacitySlider(QWidget *parent);
    WindowOpacity opacity() const { return opacity_; }
    void setOpacity(WindowOpacity opacity);

signals:
    void previewChanged(int percent);
    void feedbackRequested(int percent, bool dragging = false);
    void opacityChanged();

protected:
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    void moveTo(int x);
    void preview(int percent);
    void cancelDrag();

    WindowOpacity opacity_, beforeClick_;
    std::optional<int> handlePressX_;
    int handleOffset_ = 0;
    int wheelDelta_ = 0;
};
