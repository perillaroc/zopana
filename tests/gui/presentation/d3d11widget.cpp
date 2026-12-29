#include "d3d11widget.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QScopeGuard>
#include <QSurfaceFormat>
#include <QWindow>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
#include <d3d11.h>
#include <wrl/client.h>

QJsonObject D3D11Widget::Counters::report() const
{
    return {{"contexts", contexts}, {"destroyed", destroyed}, {"allocations", allocations},
            {"registrations", registrations}, {"unregistered", unregistered}, {"locks", locks},
            {"unlocks", unlocks}, {"copies", copies}, {"uploads", uploads}, {"submissions", submissions},
            {"requestedInterval", requestedInterval},
            {"frameLatencySetting", qEnvironmentVariable("QT_D3D_MAX_FRAME_LATENCY")},
            {"adapter", adapter}, {"fallback", fallback}, {"error", error}};
}

struct D3D11Widget::State {
    std::shared_ptr<Counters> stats = std::make_shared<Counters>();
    Failure failure = Failure::None;
    QOffscreenSurface surface;
    QOpenGLContext *gl = nullptr;
    std::unique_ptr<QOpenGLFramebufferObject> output;
    std::unique_ptr<QRhiTexture> shared;
    QRhi *owner = nullptr;
    ID3D11Device *native = nullptr;
    HANDLE device = nullptr, resource = nullptr;
    GLuint framebuffer = 0, attachment = 0;
    bool locked = false;
    HANDLE (WINAPI *open)(void *) = nullptr;
    BOOL (WINAPI *close)(HANDLE) = nullptr;
    HANDLE (WINAPI *attach)(HANDLE, void *, GLuint, GLenum, GLenum) = nullptr;
    BOOL (WINAPI *remove)(HANDLE, HANDLE) = nullptr;
    BOOL (WINAPI *lock)(HANDLE, GLint, HANDLE *) = nullptr;
    BOOL (WINAPI *unlock)(HANDLE, GLint, HANDLE *) = nullptr;

    void fail(const char *where)
    {
        if (stats->error.isEmpty()) stats->error = QString::fromLatin1(where);
    }

    template<class T> bool resolve(T &function, const char *name)
    {
        function = reinterpret_cast<T>(gl->getProcAddress(name));
        return function != nullptr;
    }

    bool available()
    {
        const char *(WINAPI *extensions)(HDC) = nullptr;
        if (failure == Failure::Unavailable || !resolve(extensions, "wglGetExtensionsStringARB")) return false;
        const QByteArray names(extensions(wglGetCurrentDC()));
        return names.split(' ').contains("WGL_NV_DX_interop2")
            && resolve(open, "wglDXOpenDeviceNV") && resolve(close, "wglDXCloseDeviceNV")
            && resolve(attach, "wglDXRegisterObjectNV") && resolve(remove, "wglDXUnregisterObjectNV")
            && resolve(lock, "wglDXLockObjectsNV") && resolve(unlock, "wglDXUnlockObjectsNV");
    }

    bool acquire()
    {
        locked = lock(device, 1, &resource);
        if (locked) ++stats->locks;
        return locked;
    }

    void relinquish()
    {
        if (!unlock(device, 1, &resource)) {
            fail("unlock shared texture");
            return;
        }
        locked = false;
        ++stats->unlocks;
    }

    void freeTexture()
    {
        auto *functions = gl->extraFunctions();
        if (framebuffer) functions->glDeleteFramebuffers(1, &framebuffer);
        if (locked) relinquish();
        if (resource) {
            if (remove(device, resource)) ++stats->unregistered;
            else fail("unregister shared texture");
        }
        if (attachment) functions->glDeleteRenderbuffers(1, &attachment);
        if (device && !close(device)) fail("close interop device");
        framebuffer = attachment = 0;
        resource = device = nullptr;
        locked = false;
        shared.reset();
    }

    // On a recoverable interop failure, abandon the whole shared path for the
    // rest of this run. A software upload can never qualify as a GPU sample.
    void fallback(const char *reason)
    {
        if (stats->fallback.isEmpty()) stats->fallback = QString::fromLatin1(reason);
        freeTexture();
    }

    void registerTexture(QSize size)
    {
        if (!stats->fallback.isEmpty()) return;
        if (!available()) return fallback("WGL_NV_DX_interop2 unavailable");
        if (native->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)
            return fallback("single-threaded D3D11 device");
        using Microsoft::WRL::ComPtr;
        ComPtr<IDXGIDevice> dx;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC desc{};
        if (FAILED(native->QueryInterface(IID_PPV_ARGS(&dx))) || FAILED(dx->GetAdapter(&adapter))
            || FAILED(adapter->GetDesc(&desc)) || desc.VendorId == 0x1414)
            return fallback("no hardware D3D11 adapter");
        stats->adapter = QStringLiteral("0x%1_0x%2").arg(UINT(desc.AdapterLuid.HighPart), 8, 16, QChar('0'))
                                                    .arg(desc.AdapterLuid.LowPart, 8, 16, QChar('0'));
        shared.reset(owner->newTexture(QRhiTexture::RGBA8, size, 1,
                                      QRhiTexture::UsedAsTransferSource | QRhiTexture::RenderTarget));
        if (!shared->create()) return fallback("allocate shared texture");
        auto *texture = reinterpret_cast<ID3D11Texture2D *>(shared->nativeTexture().object);
        if (!texture) return fallback("get native D3D11 texture");
        D3D11_TEXTURE2D_DESC format{};
        texture->GetDesc(&format);
        if (format.Format != DXGI_FORMAT_R8G8B8A8_UNORM || format.Width != UINT(size.width())
            || format.Height != UINT(size.height()) || format.MipLevels != 1 || format.SampleDesc.Count != 1)
            return fallback("D3D11 texture format");
        device = open(native);
        if (!device) return fallback("open interop device");
        auto *f = gl->extraFunctions();
        f->glGenFramebuffers(1, &framebuffer);
        f->glGenRenderbuffers(1, &attachment);
        if (!framebuffer || !attachment) return fallback("allocate GL objects");
        constexpr GLenum readWrite = 0x0001; // WGL_ACCESS_READ_WRITE_NV
        if (failure != Failure::Register)
            resource = attach(device, texture, attachment, GL_RENDERBUFFER, readWrite);
        if (!resource) return fallback("register shared texture");
        ++stats->registrations;
        if (!acquire()) return fallback("lock for initialization");
        f->glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        f->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, attachment);
        const bool complete = f->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        f->glBindFramebuffer(GL_FRAMEBUFFER, 0);
        relinquish();
        if (f->glGetError() != GL_NO_ERROR || !complete) fallback("incomplete shared framebuffer");
    }

    void copy()
    {
        if ((failure == Failure::Transfer && stats->copies > 0) || !acquire())
            return fallback("lock for transfer");
        auto *f = gl->extraFunctions();
        f->glDisable(GL_SCISSOR_TEST);
        f->glBindFramebuffer(GL_READ_FRAMEBUFFER, output->handle());
        f->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
        const auto size = output->size();
        f->glBlitFramebuffer(0, 0, size.width(), size.height(), 0, size.height(), size.width(), 0,
                             GL_COLOR_BUFFER_BIT, GL_NEAREST);
        f->glBindFramebuffer(GL_FRAMEBUFFER, 0);
        f->glFlush();
        relinquish();
        if (f->glGetError() != GL_NO_ERROR) fallback("interop blit");
    }
};

void D3D11Widget::configurePresentation()
{
    if (!qEnvironmentVariableIsSet("ZOPANA_TEST_SWAP_INTERVAL")) return;
    auto format = QSurfaceFormat::defaultFormat();
    format.setSwapInterval(qEnvironmentVariableIntValue("ZOPANA_TEST_SWAP_INTERVAL"));
    QSurfaceFormat::setDefaultFormat(format);
}

D3D11Widget::D3D11Widget(QWidget *parent) : QRhiWidget(parent), state_(std::make_unique<State>())
{
    setApi(Api::Direct3D11);
    setAutoRenderTarget(false);
    connect(this, &QRhiWidget::renderFailed, this, [this] { state_->fail("QRhi render failed"); });
    connect(this, &QRhiWidget::frameSubmitted, this, [this] {
        if (!state_->stats->error.isEmpty()) return;
        ++state_->stats->submissions;
        emit frameSwapped();
    });
}

D3D11Widget::~D3D11Widget()
{
    releaseResources();
}

std::shared_ptr<const D3D11Widget::Counters> D3D11Widget::counters() const { return state_->stats; }
void D3D11Widget::injectFailure(Failure failure) { state_->failure = failure; }
QOpenGLContext *D3D11Widget::context() const { return state_->gl; }
bool D3D11Widget::isValid() const
{
    return context() && context()->isValid() && state_->output && state_->output->isValid()
        && state_->stats->error.isEmpty();
}
unsigned D3D11Widget::defaultFramebufferObject() const { return state_->output ? state_->output->handle() : 0; }

void D3D11Widget::makeCurrent()
{
    if (context() && (!context()->makeCurrent(&state_->surface) || (state_->output && !state_->output->bind())))
        state_->fail("activate offscreen GL");
}

void D3D11Widget::doneCurrent()
{
    if (context() && QOpenGLContext::currentContext() == context()) context()->doneCurrent();
}

void D3D11Widget::initialize(QRhiCommandBuffer *)
{
    auto &s = *state_;
    if (!rhi() || rhi()->backend() != QRhi::D3D11 || !colorTexture() || colorTexture()->pixelSize().isEmpty())
        return s.fail("D3D11 target unavailable");
    const auto *top = window()->windowHandle();
    if (!top) return s.fail("missing top-level window");
    const auto interval = top->requestedFormat().swapInterval();
    if (s.stats->requestedInterval != -1 && s.stats->requestedInterval != interval)
        return s.fail("window swap interval changed");
    s.stats->requestedInterval = interval;
    auto *handles = static_cast<const QRhiD3D11NativeHandles *>(rhi()->nativeHandles());
    auto *device = handles ? static_cast<ID3D11Device *>(handles->dev) : nullptr;
    if (!device || FAILED(device->GetDeviceRemovedReason())) return s.fail("invalid D3D11 device");
    if (s.owner && (s.owner != rhi() || s.native != device)) releaseResources();
    if (!s.stats->error.isEmpty()) return;
    const bool first = !s.gl;
    if (first) {
        s.owner = rhi();
        s.native = device;
        s.gl = new QOpenGLContext(this);
        if (!s.gl->create()) return s.fail("create offscreen GL");
        ++s.stats->contexts;
        s.surface.setFormat(s.gl->format());
        s.surface.create();
        if (!s.surface.isValid()) return s.fail("create offscreen surface");
    }
    if (!s.gl->makeCurrent(&s.surface)) return s.fail("activate GL for resize");
    const auto done = qScopeGuard([this] { doneCurrent(); });
    const auto size = colorTexture()->pixelSize();
    if (s.output && s.output->size() == size) return;
    s.freeTexture();
    if (!s.stats->error.isEmpty()) return;
    s.output.reset();
    s.output = std::make_unique<QOpenGLFramebufferObject>(
        size, QOpenGLFramebufferObject::NoAttachment, GL_TEXTURE_2D, GL_RGBA8);
    if (!s.output->isValid()) return s.fail("allocate offscreen framebuffer");
    ++s.stats->allocations;
    s.registerTexture(size);
    if (!s.output->bind()) return s.fail("bind offscreen framebuffer");
    if (first && s.stats->error.isEmpty()) initializeGL();
}

void D3D11Widget::render(QRhiCommandBuffer *commands)
{
    auto &s = *state_;
    if (!isValid() || s.owner != rhi() || !colorTexture() || colorTexture()->pixelSize() != s.output->size())
        return s.fail("render target lifetime");
    if (FAILED(s.native->GetDeviceRemovedReason())) return s.fail("removed D3D11 device");
    makeCurrent();
    const auto done = qScopeGuard([this] { doneCurrent(); });
    if (!s.stats->error.isEmpty()) return;
    paintGL();
    if (s.shared) s.copy();
    if (!s.stats->error.isEmpty()) return;
    QImage image;
    if (!s.shared) {
        image = s.output->toImage().convertToFormat(QImage::Format_RGBA8888);
        if (image.size() != s.output->size() || s.gl->functions()->glGetError() != GL_NO_ERROR)
            return s.fail("fallback readback");
    }
    auto *batch = rhi()->nextResourceUpdateBatch();
    if (s.shared) {
        batch->copyTexture(colorTexture(), s.shared.get());
        ++s.stats->copies;
    } else {
        batch->uploadTexture(colorTexture(), image);
        ++s.stats->uploads;
    }
    commands->resourceUpdate(batch);
}

void D3D11Widget::releaseResources()
{
    auto &s = *state_;
    if (!s.gl) return;
    if (s.gl->isValid()) {
        if (s.gl->makeCurrent(&s.surface)) {
            s.freeTexture();
            s.output.reset();
            doneCurrent();
        } else {
            s.fail("activate GL for cleanup");
            s.shared.reset();
            s.output.reset();
        }
        ++s.stats->destroyed;
    }
    // Keep context() and the surface alive while aboutToBeDestroyed releases
    // the libmpv renderer. A new top-level window gets a fresh context.
    delete s.gl;
    s.gl = nullptr;
    s.surface.destroy();
    s.owner = nullptr;
    s.native = nullptr;
}
