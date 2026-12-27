#include "playbacktrace.h"

#include <mpv/render_gl.h>
#include <QDir>
#include <QOffscreenSurface>
#include <QThread>
#include <QOpenGLFramebufferObject>
#include <memory>
#include <thread>
#include <vector>

QJsonObject switchMemory();

namespace {
using FramingMetrics::require;
using FramingMetrics::stringProperty;

// Match the VideoWidget texture without creating a window or doing a native swap.
class Offscreen
{
public:
    explicit Offscreen(mpv_handle *handle)
    {
        surface_.create();
        require(context_.create() && context_.makeCurrent(&surface_), "offscreen GL context failed");
        buffer_ = std::make_unique<QOpenGLFramebufferObject>(960, 540);
        require(buffer_->isValid(), "offscreen framebuffer failed");
        char api[] = MPV_RENDER_API_TYPE_OPENGL;
        mpv_opengl_init_params init{[](void *gl, const char *name) -> void * {
            return reinterpret_cast<void *>(static_cast<QOpenGLContext *>(gl)->getProcAddress(name));
        }, &context_};
        mpv_render_param params[] = {{MPV_RENDER_PARAM_API_TYPE, api}, {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &init},
                                     {MPV_RENDER_PARAM_INVALID, nullptr}};
        require(!mpv_render_context_create(&renderer_, handle, params), "offscreen renderer failed");
    }

    ~Offscreen()
    {
        context_.makeCurrent(&surface_);
        mpv_render_context_free(renderer_);
    }

    bool draw()
    {
        require(context_.makeCurrent(&surface_), "offscreen GL context lost");
        if (!(mpv_render_context_update(renderer_) & MPV_RENDER_UPDATE_FRAME)) return false;
        int flip = 1;
        mpv_opengl_fbo fbo{int(buffer_->handle()), 960, 540, 0};
        mpv_render_param params[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &fbo}, {MPV_RENDER_PARAM_FLIP_Y, &flip},
                                     {MPV_RENDER_PARAM_INVALID, nullptr}};
        require(!mpv_render_context_render(renderer_, params), "offscreen render failed");
        context_.functions()->glFinish();
        return true;
    }

private:
    QOffscreenSurface surface_;
    QOpenGLContext context_;
    std::unique_ptr<QOpenGLFramebufferObject> buffer_;
    mpv_render_context *renderer_ = nullptr;
};
}

void measureLayer(PlaybackTrace &trace, const QStringList &media, const QJsonObject &plan)
{
    const int rounds = plan["rounds"].toInt(), dwell = plan["dwellMs"].toInt();
    const QString layer = plan["layer"].toString();
    trace.check(QStringList{"null", "offscreen", "widget", "blank"}.contains(layer)
                && media.size() == 2 && rounds > 0 && rounds % 4 == 0 && rounds <= 512
                && dwell >= 0 && dwell <= 2000, "invalid layer plan");
    Player player;
    trace.check(player.initialize(), "cannot initialize libmpv");
    player.setMuted(true);
    std::unique_ptr<Offscreen> offscreen;
    std::unique_ptr<QOpenGLWidget> blank;
    std::unique_ptr<VideoWidget> video;
    int frames = 0;
    QObject connections;
    if (layer == "widget") {
        video = std::make_unique<VideoWidget>(player.handle());
        QObject::connect(&player, &Player::videoSizeChanged, &connections, [&](QSize size) { video->setVideoSize(size); });
        QObject::connect(&player, &Player::videoTransformChanged, &connections, [&] {
            video->setVideoTransform(player.videoTransformReady() ? std::optional{player.videoTransformVersion()} : std::nullopt);
        });
        QObject::connect(video.get(), &VideoWidget::frameSwapped, &connections, [&] {
            if (video->canCaptureTransform(player.videoTransformVersion())) ++frames;
        });
        video->resize(1120, 610);
        video->show();
        trace.check(QTest::qWaitFor([&] { return video->rendererReady(); }, 8000), "widget setup failed");
    } else if (layer == "offscreen") {
        offscreen = std::make_unique<Offscreen>(player.handle());
    } else {
        trace.check(!mpv_set_property_string(player.handle(), "vo", "null"), "null output rejected");
        if (layer == "blank") {
            blank = std::make_unique<QOpenGLWidget>();
            blank->resize(1120, 610);
            blank->show();
            trace.check(QTest::qWaitFor([&] { return blank->isValid(); }, 8000), "blank widget setup failed");
        }
    }
    player.setRendererReady(true);
    QObject::connect(&player, &Player::mediaChanged, &connections, [&](Player::State state) {
        if (state == Player::State::Loading) player.setInitialPaused(true);
    });
    const auto pump = [&] {
        if (offscreen && offscreen->draw()) ++frames;
    };
    for (int i = 0; i <= rounds; ++i) {
        const auto start = trace.us();
        const int index = i ? (i - 1) % 2 : 0;
        const auto size = !plan["automatic"].toBool() && i && i != 2 ? QSize(960, 540) : QSize();
        const auto before = frames;
        player.openFile(media[index], index + 1, {}, false, size);
        trace.check(QTest::qWaitFor([&] {
            pump();
            return player.canSeek() && player.paused() && player.videoTransformReady()
                && (!(offscreen || video) || frames > before);
        }, 8000), "layer did not load");
        const auto loaded = trace.us();
        if (plan["seek"].toBool()) {
            player.seek(4);
            trace.check(QTest::qWaitFor([&] {
                pump();
                return !player.seekInProgress() && qAbs(player.position() - 4) < .00001;
            }, 8000), "layer seek failed");
        }
        if (blank) blank->update();
        const auto active = trace.us() - start;
        if (i && active < 1000 * dwell) QTest::qWait(dwell - active / 1000);
        pump();
        const auto actual = QDir::fromNativeSeparators(stringProperty(player, "path"));
        const auto decoder = stringProperty(player, "hwdec-current");
        const auto output = stringProperty(player, "current-vo");
        int64_t setting = -1;
        trace.check(!mpv_get_property(player.handle(), "vd-lavc-threads", MPV_FORMAT_INT64, &setting)
                    && decoder == "no" && actual == media[index] && player.generation() == quint64(i + 1)
                    && output == (video || offscreen ? "libmpv" : "null"), "unexpected layer identity");
        trace.write("layer", {{"round", i}, {"path", actual}, {"entry", player.playbackIdentity().entry},
                              {"output", output}, {"threadSetting", qint64(setting)}, {"decoder", decoder},
                              {"frames", frames}, {"loadUs", loaded - start}, {"elapsedUs", trace.us() - start},
                              {"position", player.position()}, {"audio", stringProperty(player, "current-ao")}});
        if (i % 4 == 0) {
            QTest::qWait(150);
            auto sample = switchMemory();
            sample["round"] = i;
            trace.write("checkpoint", sample);
        }
    }
    QTest::qWait(3000);
    trace.write("settle", switchMemory());
    player.shutdown();
}

// No Player or media. Isolate native window presentation from the creation and
// teardown of short-lived workers. Keep these samples apart from real reloads.
void measureWorkers(PlaybackTrace &trace, const QJsonObject &plan)
{
    const int rounds = plan["rounds"].toInt(), dwell = plan["dwellMs"].toInt();
    const int workers = plan["workers"].toInt(-1);
    const auto kind = plan["window"].toString();
    trace.check(QStringList{"raster", "gl", "gl-idle"}.contains(kind) && plan["media"].toArray().isEmpty()
                && rounds > 0 && rounds <= 512 && rounds % 4 == 0 && dwell >= 0 && dwell <= 2000
                && workers >= 0 && workers <= 32, "invalid worker plan");
    int swaps = 0, joined = 0;
    std::unique_ptr<QWidget> window;
    if (kind == "raster") {
        window = std::make_unique<QWidget>();
    } else {
        auto gl = std::make_unique<QOpenGLWidget>();
        QObject::connect(gl.get(), &QOpenGLWidget::frameSwapped, gl.get(), [&] { ++swaps; });
        window = std::move(gl);
    }
    window->resize(1120, 610);
    window->show();
    QTest::qWait(3300);
    trace.check(window->isVisible() && (kind == "raster" || swaps), "no initial frame");
    for (int i = 0; i <= rounds; ++i) {
        const auto start = trace.us();
        if (i) {
            std::vector<std::jthread> batch;
            batch.reserve(workers);
            for (int n = 0; n < workers; ++n) batch.emplace_back([] { QThread::msleep(2); });
            for (auto &worker : batch) {
                worker.join();
                ++joined;
            }
            const auto before = swaps;
            if (kind != "gl-idle") window->update();
            if (kind == "gl")
                trace.check(QTest::qWaitFor([&] { return swaps > before; }, 3000), "no swap after update");
            const auto active = trace.us() - start;
            if (active < 1000 * dwell) QTest::qWait(dwell - active / 1000);
        }
        trace.write("workers", {{"round", i}, {"joined", joined}, {"swaps", swaps},
                                {"elapsedUs", trace.us() - start}});
        if (i % 4 == 0) {
            auto sample = switchMemory();
            sample["round"] = i;
            trace.write("checkpoint", sample);
        }
    }
    QTest::qWait(3000);
    trace.write("settle", switchMemory());
}
