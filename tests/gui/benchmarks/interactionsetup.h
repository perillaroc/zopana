#pragma once

#include "playbacktrace.h"
#include "stalltrace.h"
#include "playlist/playlistcontroller.h"
#include "ui/mainwindow.h"

#include <QDir>
#include <QFileInfo>
#include <QOpenGLFramebufferObject>
#include <QTest>
#include <functional>
#include <memory>
#include <utility>

class VideoBufferProbe
{
public:
    static void observe(VideoWidget &video, StallTrace *trace)
    {
        // A load's FramingProbe owns its callback until the matched swap
        // and clears it on destruction. Only the final interaction needs
        // a cleanup connection of its own.
        if (!video.renderTrace_)
            QObject::connect(trace, &QObject::destroyed, &video, [&video] { video.renderTrace_ = {}; });
        video.renderTrace_ = [trace, previous = video.renderTrace_](const char *stage) {
            if (previous) previous(stage);
            trace->render(stage);
        };
    }

    static void watch(VideoWidget &video, std::function<void(const char *)> trace) { video.renderTrace_ = trace; }

    static void allocate(VideoWidget &video, bool reduced)
    {
        video.makeCurrent();
        video.bufferForSize_ = {};
        static bool first;
        first = reduced;
        video.prepareVideoBuffer([](QSize size) -> std::unique_ptr<QOpenGLFramebufferObject> {
            if (std::exchange(first, false)) return {};
            return std::make_unique<QOpenGLFramebufferObject>(size);
        });
        video.doneCurrent();
        video.update();
    }
};

// Use a single initial clip and the same final destination even for the timed
// wait control. Each preconditioning load has its own entry and matching swap.
inline std::unique_ptr<StallTrace> beforeInteraction(Player &player, MainWindow &window, const QString &path,
                                                     const QDir &out, const QJsonObject &plan)
{
    using namespace FramingMetrics;
    auto &queue = window.sessionUi().playlist;
    auto &video = window.sessionUi().video;
    PlaybackTrace trace(out.filePath("events.jsonl"), plan);
    const auto source = QDir::fromNativeSeparators(plan["source"].toString());
    const int count = plan["rounds"].toInt(-1), dwell = plan["dwellMs"].toInt(-1);
    const bool reload = plan["reload"].toBool();
    trace.check(QList<int>{0, 12, 96, 256}.contains(count) && dwell >= 100 && dwell <= 2000
                && QFileInfo::exists(source), "bad preconditioning plan");
    QList<quint64> ids;
    QObject controls;
    QObject::connect(&player, &Player::mediaChanged, &controls, [&](Player::State state, const QString &opened) {
        if (state == Player::State::Loading) player.setInitialPaused(QDir::fromNativeSeparators(opened) == source);
    });
    auto log = StallTrace::open(out, plan, player, video, trace.clock());
    // A long heartbeat gap can include the synchronous diagnostic queries
    // themselves, even during a paused control with no files to open.
    const auto checkpoint = [&](int round) {
        const auto mark = [&](const char *name) { if (log) log->mark(name, round); };
        mark("sampleBegin");
        auto sample = resources(player, mark);
        if (round >= 0) {
            sample["round"] = round;
            sample["position"] = player.position();
        }
        if (log) sample["timed"] = true;
        trace.write(round >= 0 ? "checkpoint" : "settle", sample);
        mark("sampleEnd");
    };
    QTest::qWait(2100);
    for (int i = 0; i <= count; ++i) {
        const auto start = trace.us();
        if (!i || reload) {
            FramingProbe load(trace, player, video);
            if (log) VideoBufferProbe::observe(video, log.get());
            if (!i) ids = queue.addFiles({source, path}, true);
            else queue.play(ids[0]);
            trace.check(ids.size() == 2, "missing preconditioning clip");
            load.finish(ids[0], source, 1);
        }
        trace.check(QTest::qWaitFor([&] { return player.paused() && !player.seekInProgress(); }, 5000),
                    "preconditioning clip not paused");
        const auto active = trace.us() - start;
        if (i && active < 1000 * dwell) QTest::qWait(dwell - active / 1000);
        if (i % 4 == 0) {
            QTest::qWait(150);
            checkpoint(i);
        }
    }
    QTest::qWait(3000);
    checkpoint(-1);
    FramingProbe target(trace, player, video);
    if (log) VideoBufferProbe::observe(video, log.get());
    queue.play(ids[1]);
    target.finish(ids[1], path, 1);
    trace.complete();
    return log;
}
