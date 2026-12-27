#pragma once

#include "framingmetrics.h"

#include <QByteArrayView>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>

// All timestamps use one monotonic clock. Write only at operation boundaries,
// never from paintGL or a libmpv callback. Each complete line survives early exit.
class PlaybackTrace
{
public:
    PlaybackTrace(const QString &path, const QJsonObject &plan) : file_(path)
    {
        FramingMetrics::require(file_.open(QIODevice::NewOnly | QIODevice::WriteOnly), "cannot create trace");
        timer_.start();
        write("begin", plan);
    }

    const QElapsedTimer &clock() const { return timer_; }
    qint64 us() const { return timer_.nsecsElapsed() / 1000; }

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
        });
        startUs_ = trace_.us();
    }

    ~FramingProbe() override { video_.renderTrace_ = {}; }

    void finish(quint64 item, const QString &path, int expectedRequests)
    {
        trace_.check(QTest::qWaitFor([&] { return swapUs_ || player_.state() == Player::State::Error; }, 15000)
                     && swapUs_ && player_.state() == Player::State::Loaded, "no matching swap");
        const auto actual = QDir::fromNativeSeparators(FramingMetrics::stringProperty(player_, "path"));
        trace_.write("load", {
            {"startUs", startUs_}, {"submitUs", submitUs_}, {"loadedUs", loadedUs_},
            {"renderUs", renderUs_}, {"swapUs", swapUs_}, {"path", path}, {"actualPath", actual},
            {"requests", requests_}, {"submissions", submissions_}, {"requestId", qint64(requestId_)},
            {"submittedGeneration", qint64(generation_)}, {"generation", qint64(loaded_.generation)},
            {"epoch", qint64(loaded_.renderEpoch)}, {"item", qint64(loaded_.itemId)},
            {"expectedItem", qint64(item)}, {"entry", loaded_.entry},
            {"transform", qint64(transform_)}, {"decoder", FramingMetrics::stringProperty(player_, "hwdec-current")},
            {"swapped", QJsonArray{qint64(swapped_.generation), qint64(swapped_.renderEpoch),
                                   qint64(swapped_.itemId), swapped_.entry, qint64(painted_)}}});
        trace_.check(submissions_ == 1 && requests_ == expectedRequests && loaded_ == swapped_
                     && swapped_ == player_.playbackIdentity() && requestId_ && loaded_.entry > 0
                     && loaded_.itemId == item && generation_ == loaded_.generation && epoch_ == loaded_.renderEpoch
                     && transform_ == painted_ && player_.path() == path && actual == path, "unexpected load identity");
    }

private:
    PlaybackTrace &trace_;
    Player &player_;
    VideoWidget &video_;
    Player::PlaybackIdentity loaded_, swapped_;
    int requests_ = 0, submissions_ = 0;
    quint64 requestId_ = 0, generation_ = 0, epoch_ = 0, transform_ = 0, painted_ = 0;
    qint64 startUs_ = 0, submitUs_ = 0, loadedUs_ = 0, renderUs_ = 0, swapUs_ = 0;
};
