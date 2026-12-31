#pragma once

#include "viewgeometry.h"

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QTimer>
#include <array>
#include <functional>
#include <memory>
#include <optional>

#ifdef ZOPANA_TEST_D3D11
#include "d3d11widget.h"
using VideoWidgetBase = D3D11Widget;
#else
#include <QOpenGLWidget>
using VideoWidgetBase = QOpenGLWidget;
#endif

class QOpenGLFramebufferObject;
struct mpv_handle;
struct mpv_render_context;

class VideoWidget final : public VideoWidgetBase
{
    Q_OBJECT

public:
    enum class ViewSlot { First, Second };
    enum class InputMode { Feature, Standard };
    enum class FullViewInput { ViewingKey, ControlMouse, ControlKey };
    struct Framing {
        QSize viewportPixels;
        QSize displaySize;
        QRect picture;
        double scale;
        int rotation;
        bool operator==(const Framing &) const = default;
    };

    explicit VideoWidget(mpv_handle *handle, QWidget *parent = nullptr);
    ~VideoWidget() override;

    bool rendererReady() const { return renderer_ != nullptr; }
    bool fitOnly() const { return fitOnly_; }
    void setInputMode(InputMode mode);
    void setVideoSize(QSize displaySize, int rotation = 0);
    void setVideoTransform(std::optional<quint64> version);
    void redrawDroppedFrame(quint64 version);
    void restoreView(double scale, QPointF focus);
    void setControlGestureActive(bool active);
    bool canUseSavedViews() const;
    bool hasSavedView(ViewSlot slot) const;
    std::optional<ViewGeometry> savedViewGeometry(ViewSlot slot) const;
    bool saveView(ViewSlot slot);
    bool recallView(ViewSlot slot);
    bool clearSavedView(ViewSlot slot);
    void clearSavedViews();
    bool selectingZoom() const { return selectingZoom_; }
    void setSelectingZoom(bool active);
    bool canUndoSelection() const { return selectionUndo_.has_value(); }
    void undoSelection();
    bool beginFullViewPreview(FullViewInput input);
    void endFullViewPreview(FullViewInput input);
    void cancelFullViewPreview();
    bool fullViewPreviewActive() const { return fullViewPreview_.has_value(); }
    double previewReturnScale() const { return fullViewPreview_ ? fullViewPreview_->saved.scale : zoomScale(); }
    bool fullViewPreviewActive(FullViewInput input) const;
    QRectF fullViewOutline() const;
    Framing framing() const;
    void resetView();
    void centerView();
    std::optional<ViewGeometry::PixelTarget> showActualPixels();
    void setZoomScale(double scale);
    void zoomSteps(double steps);
    double zoomScale() const { return view_.scale(); }
    QPointF viewFocus() const;
    const ViewGeometry &viewGeometry() const { return view_; }
    bool canPanBy(QPointF delta) const;
    void panBy(QPointF delta);
    bool cancelInput();
    bool gestureActive() const { return dragTarget_ != DragTarget::None; }
    bool panningPicture() const { return dragTarget_ == DragTarget::Picture; }
    quint64 bufferRevision() const { return bufferRevision_; }
    QSize allocatedBufferSize() const;
    QSize renderedBufferSize() const;
    QImage navigationImage();
    bool canCapture() const { return renderer_ && hasFrame_ && view_.valid(); }
    bool canCaptureTransform(quint64 version) const { return canCapture() && paintedTransform_ == version; }

signals:
    void rendererReadyChanged(bool ready);
    void firstFrameMissing(quint64 version);
    void fitOnlyChanged(bool fitOnly);
    void volumeStepsRequested(double steps);
    void playbackToggleRequested();
    void windowMoveRequested();
    void zoomChanged(double scale);
    void viewChanged();
    void savedViewsChanged();
    void viewInteractionChanged();
    void zoomSelectionChanged();
    void selectionOutlineChanged(QRectF bounds);

protected:
    void initializeGL() override;
    void paintGL() override;
    void customEvent(QEvent *event) override;
    bool event(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    void releaseRenderer();
    ViewGeometry viewBeforePreview() const;
    void cancelGestures();
    bool canAdjustView() const { return !fitOnly_ && canCapture(); }
    friend class VideoBufferProbe;
    friend class NavigationProbe;
    friend class FramingProbe;
    std::function<void(const char *)> renderTrace_;
    using BufferAllocator = std::unique_ptr<QOpenGLFramebufferObject> (*)(QSize);
    void prepareVideoBuffer(BufferAllocator allocate);
    BufferAllocator navigationAllocator_;
    bool renderFrame(int fbo, QSize pixels);
    void skipFrame();
    void stopZoom();
    void advanceZoom();
    void applyZoomProgress(double progress);
    void zoomAt(QPointF pointer, double steps);
    bool usesPictureControls(Qt::KeyboardModifiers modifiers) const;
    bool withinClickDistance(QPointF position) const;
    void finishSelection(QPointF position);
    void dragTo(QPointF position);
    void moveViewTo(QPointF position);

    mpv_handle *player_;
    mpv_render_context *renderer_ = nullptr;
    QOpenGLContext *ownerContext_ = nullptr;
    QMetaObject::Connection destructionConnection_;
    bool hasFrame_ = false;
    bool checkedFirstFrame_ = false;
    std::unique_ptr<QOpenGLFramebufferObject> videoBuffer_;
    QSize bufferForSize_;
    bool bufferHasFrame_ = false;
    quint64 bufferRevision_ = 0, navigationReadbacks_ = 0;
    bool fitOnly_ = false;
    std::optional<quint64> videoTransform_, paintedTransform_;

    QSize displaySize_;
    int rotation_ = 0;
    ViewGeometry view_;
    struct SavedView {
        double scale;
        QPointF focus;
    };
    struct FullViewPreview {
        FullViewInput input;
        SavedView saved;
    };
    std::array<std::optional<SavedView>, 2> savedViews_;
    std::optional<SavedView> selectionUndo_;
    std::optional<FullViewPreview> fullViewPreview_;
    ViewGeometry zoomStart_;
    QTimer zoomTimer_;
    QElapsedTimer sinceZoomFrame_;
    QDeadlineTimer zoomDeadline_;
    QPointF zoomPointer_;
    double zoomTarget_ = 1;
    InputMode inputMode_ = InputMode::Feature;
    enum class DragTarget { None, Picture, Window, Selection };
    bool controlGestureActive_ = false;
    bool selectingZoom_ = false;
    DragTarget dragTarget_ = DragTarget::None;
    bool suppressRelease_ = false;
    bool selectionPress_ = false;
    QPointF dragPosition_;
};
