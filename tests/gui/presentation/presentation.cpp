#include "presentation.h"
#include "playbackevents.h"

#include "playback/player.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QScopeGuard>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <mpv/client.h>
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
    const auto mode = QCoreApplication::arguments().value(1);
    if (mode == "presentation" || mode.startsWith("compare-")) {
        QFile input(output.filePath("plan.json"));
        if (!input.open(QIODevice::ReadOnly)) throw std::runtime_error("missing presentation plan");
        auto plan = QJsonDocument::fromJson(input.readAll()).object();
        fault_ = plan.take("fault").toString();
        if (mode.startsWith("compare-")) {
            const auto trace = plan.take("traceDrags");
            if (fault_ != "none" || (!trace.isUndefined() && !trace.isBool()))
                throw std::runtime_error("invalid comparison plan");
            if (trace.toBool()) drags_ = std::make_unique<DividerTiming>(video);
        } else if (plan.contains("rounds")) {
            rounds_ = plan.take("rounds").toInt(-1);
            scenario_ = plan.take("scenario").toString();
            const auto readback = plan.take("readback");
            const auto phases = plan.take("traceLoads");
            if (!phases.isUndefined() && !phases.isBool()) throw std::runtime_error("invalid trace flag");
            traceLoads_ = phases.toBool();
            const auto loop = plan.take("eventLoop");
            eventLoop_ = loop.toBool();
            if ((!loop.isUndefined() && !loop.isBool()) || (eventLoop_ && !traceLoads_))
                throw std::runtime_error("event loop requires load timing");
            const auto engine = plan.take("traceEngine");
            traceEngine_ = engine.toBool();
            if ((!engine.isUndefined() && !engine.isBool()) || (traceEngine_ && !traceLoads_))
                throw std::runtime_error("engine observer requires load timing");
            if ((rounds_ != 32 && rounds_ != 96 && rounds_ != 256 && rounds_ != 512)
                || (scenario_ != "alternate" && scenario_ != "reopen" && scenario_ != "idle")
                || !readback.isBool() || fault_ != "none")
                throw std::runtime_error("invalid measurement plan");
            readback_ = readback.toBool();
            measurements_ = std::make_unique<Measurements>(output.filePath("observations.jsonl"));
        }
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
    if (measurements_) return measure(player, video, fixtures, details);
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

namespace {
struct LoadTracker : public QObject {
    LoadTracker(Player &player, const Measurements *timeline) : clock(timeline)
    {
        connect(&player, &Player::requestSubmitted, this,
                [this](quint64 id, quint64 file, quint64 render, const QString &command) {
            if (!command.startsWith("loadfile ")) return;
            if (submitted != completed || id <= request) failed = true;
            request = id;
            generation = file;
            epoch = render;
            ++submitted;
            if (clock) sentUs = clock->elapsedUs() - startUs;
        });
        connect(&player, &Player::requestFinished, this, [this](quint64 id, bool current, bool success) {
            if (!request || id != request) return;
            ++completed;
            if (!current || !success || completed != submitted) failed = true;
            if (clock) replyUs = clock->elapsedUs() - startUs;
        });
        if (!clock) return;
        connect(&player, &Player::mediaChanged, this, [this, &player](Player::State state) {
            if (state != Player::State::Loaded) return;
            if (readyUs >= 0) failed = true;
            readyUs = clock->elapsedUs() - startUs;
            ready = player.playbackIdentity();
        });
        ticks.reserve(1800);
        heartbeat.setTimerType(Qt::PreciseTimer);
        connect(&heartbeat, &QTimer::timeout, this, [this] { ticks.append(clock->elapsedUs() - startUs); });
    }

    void begin(qint64 start)
    {
        if (!clock) return;
        startUs = start;
        readyUs = sentUs = replyUs = -1;
        ticks.clear();
        heartbeat.start(4);
    }

    QJsonObject phases(const Player::PlaybackIdentity &shown, qint64 swap) const
    {
        if (!clock || swap < 0) return {};
        if (shown != ready || sentUs < 0 || sentUs > readyUs || readyUs > swap || replyUs < sentUs)
            throw std::runtime_error("incomplete load timing");
        QJsonArray beats;
        for (qint64 tick : ticks) beats.append(tick);
        return {{"sentUs", sentUs}, {"readyUs", readyUs}, {"replyUs", replyUs}, {"ticksUs", beats}};
    }

    const Measurements *clock;
    QTimer heartbeat;
    QList<qint64> ticks;
    Player::PlaybackIdentity ready;
    qint64 startUs = 0, sentUs = -1, readyUs = -1, replyUs = -1;
    int submitted = 0, completed = 0;
    quint64 request = 0, generation = 0, epoch = 0;
    bool failed = false;
};

QString mediaString(Player &player, const char *name)
{
    auto *value = mpv_get_property_string(player.handle(), name);
    const auto result = QString::fromUtf8(value);
    mpv_free(value);
    return result;
}

int mediaInteger(Player &player, const char *name)
{
    int64_t value = 0;
    if (mpv_get_property(player.handle(), name, MPV_FORMAT_INT64, &value) < 0)
        throw std::runtime_error(name);
    return int(value);
}
}

bool PresentationStudy::measure(Player &player, VideoWidget &video, const QDir &fixtures, QJsonObject &details)
{
    constexpr int periodMs = 350;
    LoadTracker loads(player, traceLoads_ ? measurements_.get() : nullptr);
    if (traceLoads_) details["traceLoads"] = true;
    if (eventLoop_) details["eventLoop"] = true;
    const int expectedThreads = QThread::idealThreadCount() > 8 ? 8 : 0;
    details["scenario"] = scenario_;
    details["rounds"] = rounds_;
    details["readback"] = readback_;
    details["periodMs"] = periodMs;
    details["processors"] = QThread::idealThreadCount();
    details["mpv"] = player.runtimeVersion();
    details["pid"] = QCoreApplication::applicationPid();
    auto &log = *measurements_;
    std::unique_ptr<PlaybackEvents> engine;
    if (traceEngine_) {
        details["traceEngine"] = true;
        engine = std::make_unique<PlaybackEvents>(player, [&log] { return log.elapsedUs(); },
                                                  PlaybackEvents::Mode::Details);
    }
    QSize area;
    Player::PlaybackIdentity last;
    qint64 origin = 0;
    for (int i = 0; i <= rounds_; ++i) {
        const bool open = !i || scenario_ != "idle";
        const int clip = scenario_ == "alternate" ? i % 2 + 1 : 1;
        const auto path = fixtures.absoluteFilePath(clip == 1 ? "switch-a.mp4" : "switch-b.mp4");
        const auto previous = video.bufferRevision();
        qint64 submittedUs = -1;
        QImage source;
        QObject observation;
        const auto start = log.elapsedUs();
        if (open) {
            loads.begin(start);
            QObject::connect(&video, &VideoWidget::frameSwapped, &observation, [&] {
                if (submittedUs >= 0 || player.generation() != last.generation + 1 || !player.videoTransformReady()
                    || !video.canCaptureTransform(player.videoTransformVersion()) || video.bufferRevision() <= previous)
                    return;
                submittedUs = log.elapsedUs() - start;
                if (traceLoads_) loads.heartbeat.stop();
                if (readback_) source = readSource(video);
            });
            player.openFile(path, clip, {}, false, {960, 540});
            const QDeadlineTimer deadline(7000, Qt::PreciseTimer);
            if (eventLoop_ && submittedUs < 0) {
                // Avoid qWaitFor's polling sleeps until the measured endpoint.
                QEventLoop loop;
                QTimer timeout;
                timeout.setTimerType(Qt::PreciseTimer);
                timeout.setSingleShot(true);
                QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
                QObject::connect(&video, &VideoWidget::frameSwapped, &loop, [&] {
                    if (submittedUs >= 0) loop.quit();
                });
                timeout.start(int(deadline.remainingTime()));
                loop.exec();
                if (submittedUs < 0) throw std::runtime_error("no submission in event loop");
            }
            if (!QTest::qWaitFor([&] {
                return loads.failed || (submittedUs >= 0 && loads.completed == loads.submitted
                    && player.paused() && player.canSeek());
            }, deadline)) throw std::runtime_error("missing confirmed load or submitted frame");
        }

        const auto id = player.playbackIdentity();
        const auto view = video.framing();
        if (!i) area = view.viewportPixels;
        const int threads = mediaInteger(player, "vd-lavc-threads");
        const int dropped = mediaInteger(player, "frame-drop-count");
        const auto hwdec = mediaString(player, "hwdec-current");
        const auto vo = mediaString(player, "current-vo");
        const int expected = (0b10101 << 15) | (clip << 12);
        const bool verify = open && readback_;
        QImage target;
        if (verify) target = video.grabFramebuffer().convertToFormat(QImage::Format_RGBX8888);
        const int first = verify ? marker(source, view) : -1;
        const int second = verify ? marker(target, view) : -1;
        const bool same = verify && !source.isNull() && source == target;
        const auto revision = video.bufferRevision();
        const int wanted = scenario_ == "idle" ? 1 : i + 1;
        const bool valid = !loads.failed && loads.submitted == wanted && loads.completed == wanted
            && id.generation == loads.generation && id.renderEpoch == loads.epoch && id.itemId == clip
            && (open ? id.entry > last.entry && id.generation == last.generation + 1 && revision > previous : id == last)
            && (!i || id.renderEpoch == last.renderEpoch) && player.path() == path
            && QDir::fromNativeSeparators(mediaString(player, "path")) == path && player.paused()
            && player.position() == 0 && player.videoTransformReady() && !player.seekInProgress()
            && video.canCaptureTransform(player.videoTransformVersion()) && video.renderedBufferSize() == QSize(960, 540)
            && view.displaySize == QSize(960, 540) && !area.isEmpty() && view.viewportPixels == area
            && hwdec == "no" && vo == "libmpv" && threads == expectedThreads && dropped >= 0
            && (!verify || (same && first == expected && second == expected));
        QJsonObject row{{"round", i}, {"open", open}, {"clip", clip}, {"request", qint64(loads.request)},
                        {"submitted", loads.submitted}, {"completed", loads.completed}, {"entry", id.entry},
                        {"generation", qint64(id.generation)}, {"epoch", qint64(id.renderEpoch)},
                        {"revision", qint64(revision)}, {"transform", qint64(player.videoTransformVersion())},
                        {"width", area.width()}, {"height", area.height()}, {"hwdec", hwdec}, {"vo", vo},
                        {"threads", threads}, {"drops", dropped}, {"source", first}, {"target", second},
                        {"equal", same}, {"paused", player.paused()}, {"position", player.position()},
                        {"startUs", start}, {"submittedUs", submittedUs}, {"activeUs", log.elapsedUs() - start},
                        {"valid", valid}};
        if (traceLoads_) row["loadPhases"] = loads.phases(id, submittedUs);
        if (engine) row["engine"] = engine->take();
        if (!log.write(row))
            throw std::runtime_error("write presentation record");
        if (!valid) throw std::runtime_error("unexpected load, decoder, geometry or picture");
        last = id;

        // Align by elapsed time, including idle controls. Never skip a late round.
        if (!i) {
            QTest::qWait(3500);
            // A final startup redraw can follow the first submitted frame.
            details["baselineRevision"] = qint64(video.bufferRevision());
            origin = log.elapsedUs();
        } else {
            const auto left = origin + i * periodMs * 1000LL - log.elapsedUs();
            if (left > 0) QTest::qWait(int((left + 999) / 1000));
        }
        if (i % 4 == 0 && !log.sample(i)) throw std::runtime_error("unavailable or unsafe resource sample");
    }
    details["loads"] = loads.completed;
    if (!log.settle(-1)) return false;
    if (engine) {
        details["engineTail"] = engine->take();
        engine.reset();
    }
    player.stop();
    if (!log.settle(-2) || player.state() != Player::State::Idle) return false;
    finished_ = true;
    return true;
}

bool PresentationStudy::finish(QJsonObject &details) const
{
    details["fault"] = fault_;
    if (drags_ && !drags_->finish(details)) return false;
    if (measurements_ && finished_) {
        try {
            if (!measurements_->settle(-3)) return false;
        } catch (const std::exception &error) {
            details["error"] = QString::fromUtf8(error.what());
            return false;
        }
    }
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
