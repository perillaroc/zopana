#include "resizepreview.h"
#include "video/videowidget.h"

#include <QEvent>
#include <QPainter>
#include <QScopedValueRollback>
#include <QWindow>
#include <utility>
#include <windows.h>
#include <dwmapi.h>

namespace {
bool shouldSyncToDisplay()
{
    // A disconnected desktop can retain one forced target with no monitor.
    // DwmFlush may then block for several frame intervals. Keep the normal
    // synchronization on real displays, multiple paths and query failures.
    DISPLAYCONFIG_PATH_INFO path{};
    DISPLAYCONFIG_MODE_INFO modes[2]{};
    UINT32 pathCount = 1, modeCount = 2;
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, &path, &modeCount, modes, nullptr) != ERROR_SUCCESS
        || pathCount != 1 || !(path.targetInfo.statusFlags & DISPLAYCONFIG_TARGET_FORCED_AVAILABILITY_SYSTEM))
        return true;
    DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
    target.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target), path.targetInfo.adapterId, path.targetInfo.id};
    return DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS || target.monitorDevicePath[0] != L'\0';
}
}

// The desktop can move an existing OpenGL frame to the new top-left corner
// before Qt finishes drawing at the new size. Keep native sizing on the owner.
// Only the fully rendered preview is visible during the drag.
struct ResizePreview::Layer
{
    explicit Layer(QWidget &window)
        : owner(reinterpret_cast<HWND>(window.winId())), opacity(window.windowOpacity())
    {
        popup = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                L"STATIC", nullptr, WS_POPUP, 0, 0, 0, 0, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    }

    ~Layer()
    {
        if (popup) DestroyWindow(popup);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }

    bool ensureBuffer(QSize size)
    {
        if (bitmap && capacity.width() >= size.width() && capacity.height() >= size.height()) return true;
        // Reuse a top-down DIB across small changes. Release it at the end of the drag.
        capacity = QSize((size.width() + 127) & ~127, (size.height() + 127) & ~127);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = capacity.width();
        info.bmiHeader.biHeight = -capacity.height();
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        if (bitmap) DeleteObject(bitmap);
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        return bitmap && pixels;
    }

    bool matchesOwner() const
    {
        RECT rect;
        return GetWindowRect(owner, &rect) && EqualRect(&rect, &presented);
    }

    bool layoutReady(const QWidget &window) const
    {
        RECT rect;
        if (!GetWindowRect(owner, &rect)) return false;
        return QSize(rect.right - rect.left, rect.bottom - rect.top) / window.devicePixelRatioF() == window.size();
    }

    bool draw(QWidget &window)
    {
        RECT rect;
        if (!popup || !dc || !GetWindowRect(owner, &rect) || window.size().isEmpty()) return false;
        const QSize size(rect.right - rect.left, rect.bottom - rect.top);
        if (size.isEmpty() || !ensureBuffer(size)) return false;

        // Render the complete widget tree, including video, OSD and docked
        // playlist. The native rectangle may differ by a pixel from rounded DIP.
        QImage image(static_cast<uchar *>(pixels), size.width(), size.height(), capacity.width() * 4, QImage::Format_RGB32);
        {
            QPainter painter(&image);
            if (!painter.isActive()) return false;
            painter.scale(qreal(size.width()) / window.width(), qreal(size.height()) / window.height());
            window.render(&painter);
        }
        const auto previous = SelectObject(dc, bitmap);
        if (!previous) return false;
        POINT destination{rect.left, rect.top}, origin{};
        SIZE extent{size.width(), size.height()};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>(qRound(255 * opacity)), 0};
        // Let the compositor finish with the previous rectangle before
        // replacing it. Video-only updates at a fixed size need no extra wait.
        if (syncToDisplay && !IsRectEmpty(&presented) && !EqualRect(&presented, &rect)) DwmFlush();
        const bool shown = UpdateLayeredWindow(popup, nullptr, &destination, &extent, dc, &origin, 0, &blend, ULW_ALPHA);
        SelectObject(dc, previous);
        if (shown) presented = rect;
        return shown;
    }

    const HWND owner;
    const qreal opacity;
    const bool syncToDisplay = shouldSyncToDisplay();
    HWND popup = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = nullptr;
    void *pixels = nullptr;
    QSize capacity;
    RECT presented{};
};

ResizePreview::ResizePreview(QWidget &window, VideoWidget &video)
    : QObject(&window), window_(window), video_(video)
{
    restoreTimer_.setSingleShot(true);
    connect(&restoreTimer_, &QTimer::timeout, this, &ResizePreview::restore);
    connect(&video, &VideoWidget::frameSwapped, this, &ResizePreview::present);
}

ResizePreview::~ResizePreview() = default;

bool ResizePreview::isCurrent() const
{
    return layer_ && !dirty_ && layer_->matchesOwner();
}

void ResizePreview::restore()
{
    restoreTimer_.stop();
    auto layer = std::move(layer_);
    if (!layer) return;
    window_.removeEventFilter(this);
    video_.removeEventFilter(this);
    if (auto *handle = window_.windowHandle()) handle->removeEventFilter(this);
    window_.setWindowOpacity(layer->opacity);
    window_.update();
}

void ResizePreview::setActive(bool active)
{
    if (active) restoreTimer_.stop();
    if (active == bool(layer_)) return;
    const bool available = window_.isVisible() && !window_.isMaximized() && !window_.isMinimized()
        && !window_.isFullScreen() && window_.windowHandle() && video_.isValid();
    if (!active) {
        if (painting_ || !available) return restore();
        // Escape releases capture before Windows restores the old rectangle.
        // Wait for a swap at the final size. Keep a fallback in case the
        // window stops getting frames during a hide or a context change.
        restoreTimer_.start(150);
        dirty_ = true;
        window_.update();
        return;
    }

    if (!available) return;
    // The first render also dispatches events. Publish the pending layer so
    // a cancellation from inside that render can stop activation.
    QScopedValueRollback painting(painting_, true);
    const auto layer = std::make_shared<Layer>(window_);
    layer_ = layer;
    const bool ready = layer->draw(window_);
    if (layer_ != layer) return;
    if (!ready) {
        layer_.reset();
        return;
    }
    ShowWindow(layer->popup, SW_SHOWNOACTIVATE);
    if (layer_ != layer) return;
    if (!IsWindowVisible(layer->popup)) {
        layer_.reset();
        return;
    }

    dirty_ = false;
    window_.installEventFilter(this);
    video_.installEventFilter(this);
    window_.windowHandle()->installEventFilter(this);
    window_.setWindowOpacity(0);
}

bool ResizePreview::eventFilter(QObject *object, QEvent *event)
{
    if (!layer_ || painting_) return false;
    if (object == window_.windowHandle()) {
        // A hidden or inactive owner may never swap again. This also covers
        // window state changes while the last resize frame is pending.
        if (event->type() == QEvent::Hide || event->type() == QEvent::WindowDeactivate
            || event->type() == QEvent::WindowStateChange) {
            restore();
            return false;
        }
        // Windows can deliver another Paint + Expose pair right after a resize
        // swap. A native paint notification alone doesn't mean a widget changed.
        if (event->type() == QEvent::Expose && window_.windowHandle()->isExposed()) {
            if (isCurrent()) return true;
            dirty_ = true;
        }
    } else if (event->type() == QEvent::Resize || event->type() == QEvent::Paint || event->type() == QEvent::UpdateRequest) {
        dirty_ = true;
    }
    return false;
}

void ResizePreview::present()
{
    if (!layer_ || !dirty_ || painting_) return;
    QScopedValueRollback painting(painting_, true);
    dirty_ = false;
    if (restoreTimer_.isActive()) {
        if (!layer_->layoutReady(window_)) return;
        if (layer_->syncToDisplay && !layer_->matchesOwner()) DwmFlush();
        return restore();
    }
    // Rendering dispatches widget events synchronously. A nested cancellation
    // must not release the DIB while its painter is still using the pixels.
    const auto layer = layer_;
    if (!layer->draw(window_) && layer_ == layer) restore();
}
