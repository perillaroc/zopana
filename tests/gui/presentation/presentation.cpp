#include "presentation.h"

#include "playback/player.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QScopeGuard>
#include <QTest>
#include <stdexcept>

namespace {
QImage readSource(VideoWidget &video)
{
    QImage image(video.framing().viewportPixels, QImage::Format_RGBA8888);
    if (image.isNull()) return {};
    video.makeCurrent();
    const auto restore = qScopeGuard([&] { video.doneCurrent(); });
    if (QOpenGLContext::currentContext() != video.context()) return {};
    auto *gl = video.context()->functions();
    gl->glReadPixels(0, 0, image.width(), image.height(), GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
    if (gl->glGetError() != GL_NO_ERROR) return {};
    return image.flipped(Qt::Vertical).convertToFormat(QImage::Format_RGBX8888);
}

// tests/fixtures/decoding.py encodes a five-bit synchronization word,
// a clip number and a frame number along the horizontal center line.
int marker(const QImage &image, const VideoWidget::Framing &view)
{
    if (image.size() != view.viewportPixels || !image.rect().contains(view.picture)) return -1;
    int result = 0;
    for (int i = 0; i < 20; ++i) {
        const auto x = view.picture.x() + (2 * i + 1) * view.picture.width() / 40;
        const auto value = qGray(image.pixel(x, view.picture.center().y()));
        if (value > 63 && value < 192) return -1;
        result = 2 * result + (value >= 192);
    }
    return result;
}
}

void PresentationStudy::prepare(VideoWidget &video, const QDir &output)
{
    if (QCoreApplication::arguments().value(1) == "presentation") {
        QFile input(output.filePath("plan.json"));
        if (!input.open(QIODevice::ReadOnly)) throw std::runtime_error("missing presentation plan");
        auto plan = QJsonDocument::fromJson(input.readAll()).object();
        fault_ = plan.take("fault").toString();
        if (!plan.isEmpty()) throw std::runtime_error("unknown presentation plan option");
    }
#ifdef ZOPANA_TEST_D3D11
    counters_ = video.counters();
    using Failure = D3D11Widget::Failure;
    if (fault_ == "unavailable") video.injectFailure(Failure::Unavailable);
    else if (fault_ == "register") video.injectFailure(Failure::Register);
    else if (fault_ == "transfer") video.injectFailure(Failure::Transfer);
    else if (fault_ != "none") throw std::runtime_error("invalid D3D11 fault");
#else
    if (fault_ != "none") throw std::runtime_error("fault requires a D3D11 build");
#endif
}

bool PresentationStudy::exercise(Player &player, QWidget &window, VideoWidget &video,
                                 const QDir &fixtures, QJsonObject &details)
{
    player.setMuted(true);
    QObject watch;
    QObject::connect(&player, &Player::mediaChanged, &watch, [&](Player::State state) {
        if (state == Player::State::Loading) player.setInitialPaused(true);
    });
    QJsonArray frames;
    for (int clip : {1, 2, 1}) {
        const auto path = fixtures.absoluteFilePath(clip == 1 ? "switch-a.mp4" : "switch-b.mp4");
        const auto previous = player.generation();
        const auto revision = video.bufferRevision();
        bool seen = false;
        QImage source;
        QObject observation;
        QObject::connect(&video, &VideoWidget::frameSwapped, &observation, [&] {
            if (seen || player.generation() != previous + 1 || !player.videoTransformReady()
                || !video.canCaptureTransform(player.videoTransformVersion()) || video.bufferRevision() <= revision)
                return;
            seen = true;
            source = readSource(video);
        });
        player.openFile(path, clip, {}, false, {960, 540});
        if (!QTest::qWaitFor([&] { return seen && player.paused() && player.canSeek(); }, 7000))
            throw std::runtime_error("missing paused submission");
        const auto target = video.grabFramebuffer().convertToFormat(QImage::Format_RGBX8888);
        const auto expected = (0b10101 << 15) | (clip << 12);
        const auto first = marker(source, video.framing());
        const auto second = marker(target, video.framing());
        frames.append(QJsonObject{{"clip", clip}, {"generation", qint64(player.generation())},
                                  {"source", first}, {"target", second}, {"equal", source == target},
                                  {"width", target.width()}, {"height", target.height()}});
        details["frames"] = frames;
        if (first != expected || second != expected || source != target || player.itemId() != clip
            || player.path() != path || player.position() != 0) return false;
        if (frames.size() < 3) {
            const auto previousSize = video.size();
            window.resize(window.size() + QSize(17, 11));
            if (!QTest::qWaitFor([&] { return video.size() != previousSize; }, 2000)) return false;
        }
    }
    return frames.size() == 3;
}

bool PresentationStudy::finish(QJsonObject &details) const
{
    details["fault"] = fault_;
#ifdef ZOPANA_TEST_D3D11
    details["presenter"] = "d3d11";
    if (!counters_) return false;
    const auto &s = *counters_;
    details["interop"] = s.report();
    if (!s.error.isEmpty() || !s.submissions || !s.contexts || s.contexts != s.destroyed
        || s.registrations != s.unregistered || s.locks != s.unlocks) return false;
    if (fault_ == "none")
        return s.fallback.isEmpty() && !s.uploads && s.copies && s.registrations && s.locks;
    if (!s.uploads) return false;
    if (fault_ == "unavailable") return !s.copies && s.fallback == "WGL_NV_DX_interop2 unavailable";
    if (fault_ == "register") return !s.copies && s.fallback == "register shared texture";
    return fault_ == "transfer" && s.copies == 1 && s.fallback == "lock for transfer";
#else
    details["presenter"] = "wgl";
    return fault_ == "none";
#endif
}
