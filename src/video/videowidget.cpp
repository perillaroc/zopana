#include "videowidget.h"

#include <QApplication>
#include <QEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QResizeEvent>
#include <QScopeGuard>
#include <QWheelEvent>

#include <mpv/client.h>
#include <mpv/render.h>
#include <mpv/render_gl.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr int zoomDurationMs = 80;
const auto frameUpdateEvent = static_cast<QEvent::Type>(QEvent::registerEventType());

void requestFrameUpdate(void *widget)
{
    QCoreApplication::postEvent(static_cast<VideoWidget *>(widget), new QEvent(frameUpdateEvent));
}

void *getGlProcAddress(void *context, const char *name)
{
    return reinterpret_cast<void *>(static_cast<QOpenGLContext *>(context)->getProcAddress(name));
}

std::unique_ptr<QOpenGLFramebufferObject> createVideoBuffer(QSize pixels)
{
    QOpenGLFramebufferObjectFormat format;
    format.setInternalTextureFormat(GL_RGBA8);
    return std::make_unique<QOpenGLFramebufferObject>(pixels, format);
}

} // namespace

VideoWidget::VideoWidget(mpv_handle *handle, QWidget *parent)
    : VideoWidgetBase(parent), navigationAllocator_(createVideoBuffer), player_(handle)
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    zoomTimer_.setTimerType(Qt::PreciseTimer);
    zoomTimer_.setInterval(12);
    connect(&zoomTimer_, &QTimer::timeout, this, &VideoWidget::advanceZoom);
}

VideoWidget::~VideoWidget()
{
    releaseRenderer();
}

void VideoWidget::setInputMode(InputMode mode)
{
    if (inputMode_ == mode)
        return;
    cancelInput();
    inputMode_ = mode;
}

void VideoWidget::setVideoSize(QSize displaySize, int rotation)
{
    if (displaySize_ == displaySize && rotation_ == rotation)
        return;
    cancelFullViewPreview();
    cancelGestures();
    const auto focus = viewFocus();
    const bool rotationChanged = rotation_ != rotation;
    rotation_ = rotation;
    displaySize_ = displaySize;
    bufferHasFrame_ = false;
    view_.setSizes(size(), displaySize_);
    if (rotationChanged) view_.setFocus(view_.scale(), ViewGeometry::rotatedFocus(focus, rotation_));
    if (displaySize_.isEmpty()) {
        hasFrame_ = false;
        selectionUndo_.reset();
        // Retry a failed allocation even if the next file has the same dimensions.
        if (fitOnly_) {
            bufferForSize_ = {};
            fitOnly_ = false;
            emit fitOnlyChanged(false);
        }
    }
    emit viewChanged();
    update();
}

void VideoWidget::setVideoTransform(std::optional<quint64> version)
{
    if (videoTransform_ == version) return;
    setSelectingZoom(false);
    videoTransform_ = version;
    checkedFirstFrame_ = false;
    paintedTransform_.reset();
    if (version) bufferHasFrame_ = false;
    cancelFullViewPreview();
    update();
}

void VideoWidget::redrawDroppedFrame(quint64 version)
{
    if (!renderer_ || hasFrame_ || videoTransform_ != version) return;
    if (!view_.valid()) {
        checkedFirstFrame_ = false;
        return;
    }
    // libmpv promoted the missed frame to its current frame. A redraw
    // can now fetch it even though there is no longer an update flag.
    hasFrame_ = true;
    bufferHasFrame_ = false;
    update();
}

QPointF VideoWidget::viewFocus() const
{
    return ViewGeometry::rotatedFocus(view_.focus(), -rotation_);
}

VideoWidget::Framing VideoWidget::framing() const
{
    const QSize pixels = size() * devicePixelRatioF();
    return {pixels, displaySize_, view_.pictureBounds(pixels), view_.scale(), rotation_};
}

void VideoWidget::restoreView(double scale, QPointF focus)
{
    if (fitOnly_) return;
    cancelGestures();
    view_.setFocus(scale, ViewGeometry::rotatedFocus(focus, rotation_));
    emit viewChanged();
    update();
}

void VideoWidget::setControlGestureActive(bool active)
{
    if (controlGestureActive_ == active) return;
    controlGestureActive_ = active;
    emit viewInteractionChanged();
}

bool VideoWidget::canUseSavedViews() const
{
    return !controlGestureActive_ && !fitOnly_ && !selectingZoom_ && !fullViewPreview_ && !gestureActive() && !zoomTimer_.isActive()
        && videoTransform_ && canCaptureTransform(*videoTransform_);
}

bool VideoWidget::hasSavedView(ViewSlot slot) const
{
    return savedViews_[static_cast<size_t>(slot)].has_value();
}

std::optional<ViewGeometry> VideoWidget::savedViewGeometry(ViewSlot slot) const
{
    const auto &saved = savedViews_[static_cast<size_t>(slot)];
    if (!saved) return std::nullopt;
    auto projected = view_;
    projected.setFocus(saved->scale, ViewGeometry::rotatedFocus(saved->focus, rotation_));
    return projected;
}

bool VideoWidget::saveView(ViewSlot slot)
{
    if (!canUseSavedViews()) return false;
    savedViews_[static_cast<size_t>(slot)] = SavedView{zoomScale(), viewFocus()};
    emit savedViewsChanged();
    return true;
}

bool VideoWidget::recallView(ViewSlot slot)
{
    const auto saved = savedViews_[static_cast<size_t>(slot)];
    if (!canUseSavedViews() || !saved) return false;
    const double previous = zoomScale();
    if (saved->scale == previous && saved->focus == viewFocus()) return true;
    restoreView(saved->scale, saved->focus);
    if (previous != zoomScale()) emit zoomChanged(zoomScale());
    return true;
}

bool VideoWidget::clearSavedView(ViewSlot slot)
{
    if (!canUseSavedViews() || !hasSavedView(slot)) return false;
    savedViews_[static_cast<size_t>(slot)].reset();
    emit savedViewsChanged();
    return true;
}

void VideoWidget::clearSavedViews()
{
    if (!hasSavedView(ViewSlot::First) && !hasSavedView(ViewSlot::Second)) return;
    savedViews_ = {};
    emit savedViewsChanged();
}

bool VideoWidget::beginFullViewPreview(FullViewInput input)
{
    if (fitOnly_ || fullViewPreview_ || dragTarget_ == DragTarget::Selection
        || !videoTransform_ || !canCaptureTransform(*videoTransform_)) return false;
    fullViewPreview_ = FullViewPreview{input, {zoomScale(), viewFocus()}};
    restoreView(1, {0.5, 0.5});
    return true;
}

bool VideoWidget::fullViewPreviewActive(FullViewInput input) const
{
    return fullViewPreview_ && fullViewPreview_->input == input;
}

void VideoWidget::endFullViewPreview(FullViewInput input)
{
    if (fullViewPreviewActive(input)) cancelFullViewPreview();
}

void VideoWidget::cancelFullViewPreview()
{
    if (!fullViewPreview_) return;
    const auto saved = fullViewPreview_->saved;
    fullViewPreview_.reset();
    restoreView(saved.scale, saved.focus);
}

std::optional<ViewGeometry::PixelTarget> VideoWidget::showActualPixels()
{
    if (!canUseSavedViews() || !videoBuffer_) return std::nullopt;
    const auto target = view_.actualPixels(framing().viewportPixels, videoBuffer_->size());
    if (target && target->scale != zoomScale()) {
        view_.setFocus(target->scale, view_.focus());
        emit viewChanged();
        emit zoomChanged(zoomScale());
        update();
    }
    return target;
}

void VideoWidget::centerView()
{
    if (!canCapture()) return;
    cancelFullViewPreview();
    restoreView(view_.scale(), {0.5, 0.5});
}

void VideoWidget::resetView()
{
    cancelFullViewPreview();
    cancelGestures();
    view_.reset();
    emit zoomChanged(view_.scale());
    emit viewChanged();
    update();
}

void VideoWidget::cancelGestures()
{
    stopZoom();
    const bool dragging = gestureActive();
    dragTarget_ = DragTarget::None;
    if (dragging) emit viewInteractionChanged();
    suppressRelease_ = false;
    setSelectingZoom(false);
}

void VideoWidget::setSelectingZoom(bool active)
{
    if (selectingZoom_ == active) return;
    if (active) {
        if (fitOnly_ || !videoTransform_ || !canCaptureTransform(*videoTransform_) || gestureActive()) return;
        cancelFullViewPreview();
        stopZoom();
        setCursor(Qt::CrossCursor);
    } else {
        if (dragTarget_ == DragTarget::Selection) dragTarget_ = DragTarget::None;
        emit selectionOutlineChanged({});
        unsetCursor();
    }
    selectingZoom_ = active;
    emit zoomSelectionChanged();
}

bool VideoWidget::cancelInput()
{
    const bool active = gestureActive() || selectingZoom_ || fullViewPreview_.has_value();
    cancelFullViewPreview();
    cancelGestures();
    return active;
}

bool VideoWidget::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::FocusOut:
    case QEvent::WindowDeactivate:
    case QEvent::UngrabMouse:
    case QEvent::Hide:
        cancelGestures();
        break;
    case QEvent::DevicePixelRatioChange:
        // The FBO has a new pixel density; the model stays in widget-local DIP.
        cancelGestures();
        emit viewChanged();
        update();
        break;
    default:
        break;
    }
    return VideoWidgetBase::event(event);
}

void VideoWidget::resizeEvent(QResizeEvent *event)
{
    cancelGestures();
    if (!event->size().isEmpty()) {
        view_.setSizes(event->size(), displaySize_);
        emit viewChanged();
        if (view_.valid())
            update();
    }
    VideoWidgetBase::resizeEvent(event);
}

bool VideoWidget::usesPictureControls(Qt::KeyboardModifiers modifiers) const
{
    return inputMode_ == InputMode::Feature || modifiers.testFlag(Qt::ControlModifier);
}

void VideoWidget::wheelEvent(QWheelEvent *event)
{
    if (gestureActive()) {
        event->accept();
        return;
    }
    const double steps = event->pixelDelta().isNull() ? event->angleDelta().y() / 120.0
                                                      : event->pixelDelta().y() / 60.0;
    const bool zooming = usesPictureControls(event->modifiers());
    if (steps == 0 || (zooming && !canAdjustView())) {
        event->ignore();
        return;
    }
    event->accept();
    if (!zooming) {
        emit volumeStepsRequested(steps);
        return;
    }
    zoomAt(event->position(), steps);
}

void VideoWidget::setZoomScale(double scale)
{
    if (!canAdjustView() || gestureActive() || !std::isfinite(scale)) return;
    setSelectingZoom(false);
    cancelFullViewPreview();
    stopZoom();
    const double previous = view_.scale();
    view_.zoomAt({width() / 2.0, height() / 2.0}, scale);
    if (view_.scale() == previous) return;
    emit zoomChanged(view_.scale());
    emit viewChanged();
    update();
}

void VideoWidget::zoomSteps(double steps) { zoomAt({width() / 2.0, height() / 2.0}, steps); }

void VideoWidget::zoomAt(QPointF pointer, double steps)
{
    if (!canAdjustView() || gestureActive()) return;
    setSelectingZoom(false);
    cancelFullViewPreview();
    const bool continuing = zoomTimer_.isActive() && (zoomTarget_ - view_.scale()) * steps > 0;
    const double base = continuing ? zoomTarget_ : view_.scale();
    const double target = ViewGeometry::clampScale(base * std::pow(1.15, steps));
    if (target == view_.scale()) {
        stopZoom();
        return;
    }
    if (continuing && target == zoomTarget_ && pointer == zoomPointer_)
        return;

    zoomStart_ = view_;
    zoomTarget_ = target;
    zoomPointer_ = pointer;
    zoomDeadline_.setRemainingTime(zoomDurationMs, Qt::PreciseTimer);
    if (!zoomTimer_.isActive()) {
        sinceZoomFrame_.start();
        zoomTimer_.start();
        // Queue the video before the controls request a repaint. Qt coalesces
        // this with the first zoom step, so the navigator need not paint first.
        update();
        emit viewInteractionChanged();
        // A pending video frame can hold the GUI thread until presentation.
        // Include one animation step in that frame, keeping the same deadline.
        if (zoomTimer_.isActive())
            applyZoomProgress(double(zoomTimer_.interval()) / zoomDurationMs);
    }
}

void VideoWidget::stopZoom()
{
    if (!zoomTimer_.isActive()) return;
    zoomTimer_.stop();
    emit viewInteractionChanged();
}

void VideoWidget::advanceZoom()
{
    // Input can retarget faster than the display refreshes. Keep elapsed frame
    // time and extend only the finish deadline when more input arrives.
    const double elapsed = sinceZoomFrame_.restart();
    const double remaining = zoomDeadline_.remainingTime();
    applyZoomProgress(remaining > 0 ? elapsed / (elapsed + remaining) : 1.0);
}

void VideoWidget::applyZoomProgress(double progress)
{
    const double scale = std::lerp(view_.scale(), zoomTarget_, progress);
    view_ = zoomStart_;
    view_.zoomAt(zoomPointer_, scale);
    if (progress == 1)
        stopZoom();
    emit zoomChanged(view_.scale());
    emit viewChanged();
    update();
}

void VideoWidget::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) cancelGestures();
    if (event->button() == Qt::LeftButton) selectionPress_ = selectingZoom_;
    if (event->button() == Qt::LeftButton && selectionPress_) {
        dragTarget_ = DragTarget::Selection;
        dragPosition_ = event->position();
        event->accept();
        return;
    }
    const bool pan = usesPictureControls(event->modifiers());
    if (event->button() != Qt::LeftButton || (pan && !canAdjustView())) {
        VideoWidgetBase::mousePressEvent(event);
        return;
    }
    if (pan) {
        cancelFullViewPreview();
        stopZoom();
    }
    // Releasing Ctrl mid-drag must not start moving the window.
    dragTarget_ = pan ? DragTarget::Picture : DragTarget::Window;
    emit viewInteractionChanged();
    suppressRelease_ = false;
    dragPosition_ = event->position();
    event->accept();
}

void VideoWidget::mouseMoveEvent(QMouseEvent *event)
{
    if (!gestureActive() || !(event->buttons() & Qt::LeftButton)) {
        if (dragTarget_ == DragTarget::Selection) setSelectingZoom(false);
        if (gestureActive()) {
            dragTarget_ = DragTarget::None;
            emit viewInteractionChanged();
        }
        VideoWidgetBase::mouseMoveEvent(event);
        return;
    }
    if (dragTarget_ == DragTarget::Selection)
        emit selectionOutlineChanged(view_.clippedSelection({dragPosition_, event->position()}));
    else if (dragTarget_ == DragTarget::Picture)
        dragTo(event->position());
    else if (dragTarget_ == DragTarget::Window && !withinClickDistance(event->position())) {
        dragTarget_ = DragTarget::None;
        emit viewInteractionChanged();
        emit windowMoveRequested();
    }
    event->accept();
}

bool VideoWidget::withinClickDistance(QPointF position) const
{
    return (position - dragPosition_).manhattanLength() <= QApplication::startDragDistance();
}

void VideoWidget::finishSelection(QPointF position)
{
    setSelectingZoom(false);
    if (fitOnly_ || withinClickDistance(position)) return;
    auto next = view_;
    if (!next.zoomToSelection({dragPosition_, position})) return;
    const QSize pixels = size() * devicePixelRatioF();
    if (next.pictureBounds(pixels) == view_.pictureBounds(pixels)) return;
    selectionUndo_ = SavedView{zoomScale(), viewFocus()};
    view_ = next;
    if (selectionUndo_->scale != view_.scale()) emit zoomChanged(view_.scale());
    emit viewChanged();
    update();
}

void VideoWidget::undoSelection()
{
    if (!selectionUndo_ || !videoTransform_ || !canCaptureTransform(*videoTransform_)) return;
    cancelFullViewPreview();
    const auto saved = *selectionUndo_;
    selectionUndo_.reset();
    const double previous = zoomScale();
    restoreView(saved.scale, saved.focus);
    if (previous != zoomScale()) emit zoomChanged(zoomScale());
}

void VideoWidget::dragTo(QPointF position)
{
    // Consume each delta at the limit so reversing direction takes effect immediately.
    const auto delta = position - dragPosition_;
    dragPosition_ = position;
    moveViewTo(view_.topLeft() + delta);
}

ViewGeometry VideoWidget::viewBeforePreview() const
{
    auto savedView = view_;
    const auto &saved = fullViewPreview_->saved;
    savedView.setFocus(saved.scale, ViewGeometry::rotatedFocus(saved.focus, rotation_));
    return savedView;
}

QRectF VideoWidget::fullViewOutline() const
{
    return fullViewPreview_ ? viewBeforePreview().visibleAreaAtFit() : QRectF{};
}

bool VideoWidget::canPanBy(QPointF delta) const
{
    if (fitOnly_) return false;
    return fullViewPreview_ ? viewBeforePreview().canPanBy(delta) : view_.canPanBy(delta);
}

void VideoWidget::panBy(QPointF delta)
{
    if (!canAdjustView() || gestureActive()) return;
    setSelectingZoom(false);
    cancelFullViewPreview();
    stopZoom();
    moveViewTo(view_.topLeft() + delta);
}

void VideoWidget::moveViewTo(QPointF position)
{
    auto dragged = view_;
    dragged.moveTo(position);
    if (dragged.topLeft() == view_.topLeft()) return;
    view_ = dragged;
    emit viewChanged();
    update();
}

void VideoWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && dragTarget_ == DragTarget::Selection) {
        finishSelection(event->position());
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && suppressRelease_) {
        suppressRelease_ = false; event->accept(); return;
    }
    if (event->button() == Qt::LeftButton && gestureActive()) {
        const bool pan = dragTarget_ == DragTarget::Picture;
        dragTarget_ = DragTarget::None;
        event->accept();
        if (pan) dragTo(event->position());
        emit viewInteractionChanged();
        return;
    }
    VideoWidgetBase::mouseReleaseEvent(event);
}

void VideoWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) { VideoWidgetBase::mouseDoubleClickEvent(event); return; }
    // Qt delivers a double-click in place of the second press, after the
    // first release has already consumed the one-shot selection.
    const bool selecting = selectingZoom_ || selectionPress_;
    selectionPress_ = false;
    cancelGestures();
    suppressRelease_ = true;
    event->accept();
    if (!selecting) emit playbackToggleRequested();
}

void VideoWidget::initializeGL()
{
    auto *glContext = context();
    auto *gl = glContext->functions();
    std::fprintf(stderr, "GL vendor: %s\nGL renderer: %s\nGL version: %s\n",
                 reinterpret_cast<const char *>(gl->glGetString(GL_VENDOR)),
                 reinterpret_cast<const char *>(gl->glGetString(GL_RENDERER)),
                 reinterpret_cast<const char *>(gl->glGetString(GL_VERSION)));

    char apiType[] = MPV_RENDER_API_TYPE_OPENGL;
    mpv_opengl_init_params glInit{getGlProcAddress, glContext};
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, apiType},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInit},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };
    const int result = mpv_render_context_create(&renderer_, player_, params);
    std::fprintf(stderr, "mpv_render_context_create: %d (%s)\n", result, mpv_error_string(result));
    if (result < 0) {
        QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(EXIT_FAILURE); },
                                  Qt::QueuedConnection);
        return;
    }

    ownerContext_ = glContext;
    destructionConnection_ = connect(glContext, &QOpenGLContext::aboutToBeDestroyed, this, [this] {
        releaseRenderer();
        cancelFullViewPreview();
        emit rendererReadyChanged(false);
    }, Qt::DirectConnection);
    mpv_render_context_set_update_callback(renderer_, requestFrameUpdate, this);
    emit rendererReadyChanged(true);
}

void VideoWidget::customEvent(QEvent *event)
{
    if (event->type() != frameUpdateEvent) {
        VideoWidgetBase::customEvent(event);
        return;
    }
    // If rendering timed out before this event was delivered, libmpv may
    // already have promoted the pending frame and cleared the update flag.
    checkedFirstFrame_ = false;
    bufferHasFrame_ = false;
    if (isVisible() && !window()->isMinimized()) {
        update();
        return;
    }

    // A minimized widget may receive no paint events. Consume the frame so mpv can advance.
    makeCurrent();
    if (QOpenGLContext::currentContext() != ownerContext_)
        return;
    if (mpv_render_context_update(renderer_) & MPV_RENDER_UPDATE_FRAME) {
        skipFrame();
        hasFrame_ = true;
    }
    doneCurrent();
}

void VideoWidget::skipFrame()
{
    int skip = 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_SKIP_RENDERING, &skip},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };
    mpv_render_context_render(renderer_, params);
}

bool VideoWidget::renderFrame(int fbo, QSize pixels)
{
    mpv_opengl_fbo target{fbo, pixels.width(), pixels.height(), 0};
    int flipY = 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &target},
        {MPV_RENDER_PARAM_FLIP_Y, &flipY},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };
    const int result = mpv_render_context_render(renderer_, params);
    if (result < 0)
        std::fprintf(stderr, "mpv_render_context_render: %d (%s)\n", result, mpv_error_string(result));
    return result >= 0;
}

void VideoWidget::prepareVideoBuffer(BufferAllocator allocate)
{
    if (bufferForSize_ == displaySize_)
        return;
    videoBuffer_.reset();
    bufferHasFrame_ = false;
    bufferForSize_ = displaySize_;
    GLint maxSize = 0;
    context()->functions()->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
    QSize pixels = displaySize_;
    if (pixels.width() > maxSize || pixels.height() > maxSize)
        pixels.scale(maxSize, maxSize, Qt::KeepAspectRatio);
    while (!pixels.isEmpty()) {
        auto candidate = allocate(pixels);
        if (candidate && candidate->isValid()) {
            videoBuffer_ = std::move(candidate);
            break;
        }
        pixels = {pixels.width() / 2, pixels.height() / 2};
    }
    if (!videoBuffer_)
        std::fputs("Cannot allocate a video texture; displaying fit-to-window video\n", stderr);
    else if (pixels != displaySize_)
        std::fprintf(stderr, "Video texture reduced to %dx%d\n", pixels.width(), pixels.height());

    const bool fitOnly = !videoBuffer_;
    if (fitOnly_ == fitOnly) return;
    fitOnly_ = fitOnly;
    if (fitOnly_) {
        // Direct rendering bypasses the blit, so the actual image is always fitted.
        stopZoom();
        dragTarget_ = DragTarget::None;
        fullViewPreview_.reset();
        selectionUndo_.reset();
        view_.reset();
    }
    // Updating controls and reference layers can request a repaint. Leave paintGL first.
    QMetaObject::invokeMethod(this, [this, fitOnly] {
        if (fitOnly != fitOnly_) return;
        if (fitOnly) setSelectingZoom(false);
        emit viewChanged();
        emit fitOnlyChanged(fitOnly);
    }, Qt::QueuedConnection);
}

void VideoWidget::paintGL()
{
    paintedTransform_.reset();
    auto *gl = context()->extraFunctions();
    // Qt rounds the backing FBO size, but its initial GL viewport can truncate
    // fractional pixels (801 DIP at 150% gives 1202 vs 1201). Match framing().
    const QSize pixels = size() * devicePixelRatioF();
    gl->glViewport(0, 0, pixels.width(), pixels.height());
    const GLuint destination = defaultFramebufferObject();
    const bool newFrame = renderer_ && (mpv_render_context_update(renderer_) & MPV_RENDER_UPDATE_FRAME);
    if (newFrame)
        hasFrame_ = true;
    if (!hasFrame_ || !view_.valid()) {
        if (!hasFrame_ && renderer_ && videoTransform_ && view_.valid() && !checkedFirstFrame_) {
            checkedFirstFrame_ = true;
            emit firstFrameMissing(*videoTransform_);
        }
        if (newFrame)
            skipFrame();
        // libmpv can change GL bindings during reconfiguration even when skipping a frame.
        gl->glBindFramebuffer(GL_FRAMEBUFFER, destination);
        gl->glDisable(GL_SCISSOR_TEST);
        gl->glClearColor(0, 0, 0, 1);
        gl->glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    prepareVideoBuffer(createVideoBuffer);
    if (!videoBuffer_) {
        if (renderFrame(static_cast<int>(destination), pixels)) paintedTransform_ = videoTransform_;
        return;
    }
    const QSize source = videoBuffer_->size();
    if (newFrame || !bufferHasFrame_) {
        if (renderTrace_) renderTrace_("renderBegin");
        bufferHasFrame_ = renderFrame(static_cast<int>(videoBuffer_->handle()), source);
        if (bufferHasFrame_) ++bufferRevision_;
        if (renderTrace_) renderTrace_("renderEnd");
    } else if (renderTrace_) {
        renderTrace_("reuse");
    }

    gl->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, destination);
    gl->glDisable(GL_SCISSOR_TEST);
    gl->glClearColor(0, 0, 0, 1);
    gl->glClear(GL_COLOR_BUFFER_BIT);
    if (bufferHasFrame_) {
        // Composite one complete view of the full-resolution frame. GL clips
        // the destination at the viewport edges while preserving its scale.
        const auto picture = view_.pictureBounds(pixels);
        const int top = pixels.height() - picture.y();
        gl->glBindFramebuffer(GL_READ_FRAMEBUFFER, videoBuffer_->handle());
        if (renderTrace_) renderTrace_("copyBegin");
        gl->glBlitFramebuffer(0, 0, source.width(), source.height(),
            picture.x(), top - picture.height(), picture.x() + picture.width(), top, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        if (renderTrace_) renderTrace_("copyEnd");
        paintedTransform_ = videoTransform_;
    }
    gl->glBindFramebuffer(GL_FRAMEBUFFER, destination);
    gl->glViewport(0, 0, pixels.width(), pixels.height());
}

QSize VideoWidget::allocatedBufferSize() const
{
    return videoBuffer_ ? videoBuffer_->size() : QSize{};
}

QSize VideoWidget::renderedBufferSize() const
{
    return bufferHasFrame_ ? allocatedBufferSize() : QSize{};
}

QImage VideoWidget::navigationImage()
{
    if (renderedBufferSize().isEmpty() || !ownerContext_ || !isValid() || !videoTransform_
        || !canCaptureTransform(*videoTransform_)) return {};

    // Only the small framebuffer crosses back to the CPU. Do not paint, seek or
    // render a second frame here. The source already has the display orientation.
    if (renderTrace_) renderTrace_("navBegin");
    auto *previous = QOpenGLContext::currentContext();
    auto *surface = previous ? previous->surface() : nullptr;
    makeCurrent();
    if (QOpenGLContext::currentContext() != ownerContext_) return {};
    const auto restore = qScopeGuard([&] {
        if (previous && surface) previous->makeCurrent(surface);
        else doneCurrent();
    });
    if (renderTrace_) renderTrace_("navCurrent");
    const auto source = videoBuffer_->size();
    const auto size = source.scaled(source.boundedTo({384, 256}), Qt::KeepAspectRatio);
    if (size.isEmpty()) return {};
    auto *gl = context()->extraFunctions();
    const bool scissor = gl->glIsEnabled(GL_SCISSOR_TEST);
    if (scissor) gl->glDisable(GL_SCISSOR_TEST);
    const auto restoreScissor = qScopeGuard([&] { if (scissor) gl->glEnable(GL_SCISSOR_TEST); });
    auto small = navigationAllocator_(size);
    if (!small || !small->isValid()) return {};
    if (renderTrace_) renderTrace_("navBlit");
    QOpenGLFramebufferObject::blitFramebuffer(small.get(), QRect({}, size), videoBuffer_.get(), QRect({}, source),
        GL_COLOR_BUFFER_BIT, GL_LINEAR, 0, 0, QOpenGLFramebufferObject::RestoreFrameBufferBinding);
    if (gl->glGetError() != GL_NO_ERROR) return {};
    ++navigationReadbacks_;
    if (renderTrace_) renderTrace_("navRead");
    auto image = small->toImage();
    if (renderTrace_) renderTrace_("navReadDone");
    if (image.size() != size || gl->glGetError() != GL_NO_ERROR) return {};
    return image;
}

void VideoWidget::releaseRenderer()
{
    cancelGestures();
    paintedTransform_.reset();
    videoTransform_.reset();
    if (!renderer_)
        return;

    disconnect(destructionConnection_);
    makeCurrent();
    if (QOpenGLContext::currentContext() != ownerContext_)
        qFatal("Cannot make the libmpv renderer's OpenGL context current for cleanup");

    // libmpv serializes callback replacement with invocation. No more events can be
    // posted for this renderer once unregister returns.
    mpv_render_context_set_update_callback(renderer_, nullptr, nullptr);
    QCoreApplication::removePostedEvents(this, frameUpdateEvent);
    mpv_render_context_free(renderer_);
    videoBuffer_.reset();
    bufferForSize_ = {};
    bufferHasFrame_ = false;
    renderer_ = nullptr;
    ownerContext_ = nullptr;
    hasFrame_ = false;
    doneCurrent();
}
