#pragma once

#include "framingmetrics.h"
#include "framerows.h"

#include <QByteArrayView>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QTest>
#include <QTimer>

// All timestamps use one monotonic clock. Write only at operation boundaries,
// never from paintGL or a libmpv callback. Each complete line survives early exit.
class PlaybackTrace
{
public:
    PlaybackTrace(const QString &path, const QJsonObject &plan) : file_(path), observeDecoder_(plan.contains("requested"))
    {
        FramingMetrics::require(file_.open(QIODevice::NewOnly | QIODevice::WriteOnly), "cannot create trace");
        if (observeDecoder_ && plan["mode"].toString() == "images")
            firstClip_ = plan["clip"].toInt(-1);
        timer_.start();
        write("begin", plan);
    }

    bool observeDecoder() const { return observeDecoder_; }
    int firstClip() const { return firstClip_; }
    void captureFirstClip(int clip) { firstClip_ = clip; }
    const QElapsedTimer &clock() const { return timer_; }
    qint64 us() const { return timer_.nsecsElapsed() / 1000; }

    // A millisecond timer can wake up just short of the sampling deadline.
    // Compare to the same monotonic clock that will be used to audit the trace.
    void dispatchUntil(qint64 deadlineUs) const
    {
        for (;;) {
            const auto remaining = deadlineUs - us();
            if (remaining <= 0) return;
            QEventLoop loop;
            QTimer::singleShot(int((remaining + 999) / 1000), Qt::PreciseTimer, &loop, &QEventLoop::quit);
            loop.exec();
        }
    }

    void check(bool ok, const char *message)
    {
        FramingMetrics::require(ok, message);
        ++checks_;
    }

    void write(const QString &kind, QJsonObject data = {})
    {
        data["kind"] = kind;
        data["seq"] = serial_++;
        data["us"] = us();
        const auto line = QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n';
        FramingMetrics::require(file_.write(line) == line.size() && file_.flush(), "trace write failed");
    }

    void complete()
    {
        FramingMetrics::require(checks_ > 0, "probe made no assertions");
        write("done", {{"checks", checks_}});
    }

private:
    QElapsedTimer timer_;
    QFile file_;
    bool observeDecoder_;
    int firstClip_ = -1;
    int serial_ = 0, checks_ = 0;
};

// Observe a single queue operation (including an optional immediately
// superseded request). A swap of the previous file cannot satisfy this probe.
class FramingProbe final : public QObject
{
public:
    FramingProbe(PlaybackTrace &trace, Player &player, VideoWidget &video)
        : trace_(trace), player_(player), video_(video)
    {
        connect(&player_, &Player::mediaChanged, this, [this](Player::State state) {
            if (state == Player::State::Loading) ++requests_;
            if (state == Player::State::Loaded) {
                loaded_ = player_.playbackIdentity();
                loadedUs_ = trace_.us();
            }
        });
        connect(&player_, &Player::requestSubmitted, this,
                [this](quint64 request, quint64 generation, quint64 epoch, const QString &op) {
            if (!op.startsWith("loadfile ")) return;
            ++submissions_;
            requestId_ = request;
            generation_ = generation;
            epoch_ = epoch;
            submitUs_ = trace_.us();
        });
        video_.renderTrace_ = [this](const char *event) {
            if (!renderUs_ && QByteArrayView(event) == "renderEnd" && player_.videoTransformReady()
                && player_.playbackIdentity() == loaded_) {
                renderUs_ = trace_.us();
                transform_ = player_.videoTransformVersion();
            }
        };
        connect(&video_, &VideoWidget::frameSwapped, this, [this] {
            if (swapUs_ || !renderUs_ || !video_.canCaptureTransform(transform_)) return;
            swapUs_ = trace_.us();
            swapped_ = player_.playbackIdentity();
            painted_ = player_.videoTransformVersion();
            if (trace_.firstClip() > 0) sampleFirstMarker();
            else if (!trace_.firstClip()) rows_ = FrameRows::displayedRows(video_);
            if (trace_.observeDecoder()) {
                lookupStartUs_ = trace_.us();
                atSwap_ = FramingMetrics::stringProperty(player_, "hwdec-current");
                lookupEndUs_ = trace_.us();
            }
        });
        startUs_ = trace_.us();
    }

    ~FramingProbe() override { video_.renderTrace_ = {}; }

    // A notification invalidates the current image before the next paint.
    // The FBO allocation can still be checked during this interval.
    static QSize storageSize(const VideoWidget &video)
    {
        return video.videoBuffer_ && video.videoBuffer_->isValid() ? video.videoBuffer_->size() : QSize{};
    }

    void finish(quint64 item, const QString &path, int expectedRequests)
    {
        trace_.check(QTest::qWaitFor([&] { return swapUs_ || player_.state() == Player::State::Error; }, 15000)
                     && swapUs_ && player_.state() == Player::State::Loaded, "no matching swap");
        // Property reads can block the GUI after the matching swap. Count
        // them separately from the response and the event-loop wait.
        const auto ready = trace_.us();
        const auto actual = QDir::fromNativeSeparators(FramingMetrics::stringProperty(player_, "path"));
        const auto afterPath = trace_.us();
        const auto decoder = FramingMetrics::stringProperty(player_, "hwdec-current");
        const auto afterDecoder = trace_.us();
        QJsonObject result{
            {"startUs", startUs_}, {"submitUs", submitUs_}, {"loadedUs", loadedUs_},
            {"renderUs", renderUs_}, {"swapUs", swapUs_}, {"path", path}, {"actualPath", actual},
            {"requests", requests_}, {"submissions", submissions_}, {"requestId", qint64(requestId_)},
            {"submittedGeneration", qint64(generation_)}, {"generation", qint64(loaded_.generation)},
            {"epoch", qint64(loaded_.renderEpoch)}, {"item", qint64(loaded_.itemId)},
            {"expectedItem", qint64(item)}, {"entry", loaded_.entry},
            {"transform", qint64(transform_)}, {"decoder", decoder},
            {"readyUs", ready}, {"pathReadUs", afterPath}, {"decoderReadUs", afterDecoder},
            {"swapped", QJsonArray{qint64(swapped_.generation), qint64(swapped_.renderEpoch),
                                   qint64(swapped_.itemId), swapped_.entry, qint64(painted_)}}};
        if (trace_.observeDecoder()) {
            result["swapDecoder"] = atSwap_;
            result["swapQueryUs"] = lookupStartUs_;
            result["swapReadUs"] = lookupEndUs_;
        }
        if (trace_.firstClip() > 0) result["swapLevels"] = levels_;
        else if (!trace_.firstClip()) result["swapRows"] = QString::fromLatin1(rows_.toBase64());
        trace_.write("load", result);
        trace_.check(submissions_ == 1 && requests_ == expectedRequests && loaded_ == swapped_
                     && swapped_ == player_.playbackIdentity() && requestId_ && loaded_.entry > 0
                     && loaded_.itemId == item && generation_ == loaded_.generation && epoch_ == loaded_.renderEpoch
                     && transform_ == painted_ && player_.path() == path && actual == path, "unexpected load identity");
    }

private:
    // Only in separate image checks. Sample the existing FBO in the first
    // matching swap instead of requesting a repaint with grabFramebuffer().
    void sampleFirstMarker()
    {
        const auto picture = video_.framing().picture;
        const auto size = video_.size() * video_.devicePixelRatioF();
        if (picture.isEmpty() || !QRect(QPoint(), size).contains(picture)) return;
        QByteArray pixels(picture.width() * 4, Qt::Uninitialized);
        video_.makeCurrent();
        auto *functions = video_.context()->functions();
        functions->glReadPixels(picture.left(), size.height() - picture.center().y() - 1, picture.width(), 1,
                                GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        const auto error = functions->glGetError();
        video_.doneCurrent();
        if (error != GL_NO_ERROR) return;
        const auto *rgba = reinterpret_cast<const uchar *>(pixels.constData());
        for (int i = 0; i < 20; ++i) {
            const int x = 4 * ((2 * i + 1) * picture.width() / 40);
            levels_.append(qGray(rgba[x], rgba[x + 1], rgba[x + 2]));
        }
    }

    QJsonArray levels_;
    QByteArray rows_;
    PlaybackTrace &trace_;
    Player &player_;
    VideoWidget &video_;
    Player::PlaybackIdentity loaded_, swapped_;
    QString atSwap_;
    qint64 lookupStartUs_ = 0, lookupEndUs_ = 0;
    int requests_ = 0, submissions_ = 0;
    quint64 requestId_ = 0, generation_ = 0, epoch_ = 0, transform_ = 0, painted_ = 0;
    qint64 startUs_ = 0, submitUs_ = 0, loadedUs_ = 0, renderUs_ = 0, swapUs_ = 0;
};
