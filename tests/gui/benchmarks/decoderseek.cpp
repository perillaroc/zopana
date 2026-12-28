#include "decoderprobe.h"
#include "framerows.h"
#include "tracewindow.h"

namespace {
using namespace FrameRows;

bool atTime(double a, double b) { return qAbs(a - b) < .00001; }

// Capture a separate reference for every destination before the timed run.
// Read the already presented FBO. Calling grabFramebuffer() here would paint.
QList<QByteArray> references(TraceWindow &trial, const QList<double> &times, int clip, int fps)
{
    auto &player = trial.player;
    QList<QByteArray> rows;
    for (const auto time : times) {
        player.seek(time);
        trial.trace.check(QTest::qWaitFor([&] {
            return !player.seekInProgress() && atTime(player.position(), time) && player.paused();
        }, 10000), "failed reference seek");
        trial.trace.dispatchUntil(trial.trace.us() + 100000);
        if (clip) trial.checkMarker(clip, qRound(time * fps));
        rows.append(displayedRows(trial.video));
        trial.trace.check(!rows.last().isEmpty(), "reference frame read failed");
    }
    for (int i = 1; i < rows.size(); ++i)
        trial.trace.check(maxChannelDifference(rows[i - 1], rows[i]) > 1, "ambiguous reference frames");
    return rows;
}

void measure(TraceWindow &trial, DecoderProbe &probe, const QList<double> &times,
             const QList<int> &order, const QByteArray &goal, bool playing)
{
    auto &player = trial.player;
    auto &video = trial.video;
    auto &trace = trial.trace;
    const auto stamp = player.playbackIdentity();
    const auto target = times.at(order.last());
    const auto pair = probe.current();
    const auto from = player.position();
    const bool rapid = order.size() > 1;
    trace.check(player.paused() != playing && !player.seekInProgress(), "unexpected seek origin");
    qint64 match = 0, applied = 0, resumed = 0, settled = 0, issued = 0, revision = 0;
    int submitted = 0, accepted = 0, after = 0, stale = 0;
    bool final = false, readable = true;
    QJsonArray actions, commands, completions, swaps, requested, progress;
    QObject connections;
    QObject::connect(&player, &Player::seekRequested, &connections, [&](double target) {
        requested.append(QJsonArray{trace.us(), target});
        ++accepted;
    });
    QObject::connect(&player, &Player::requestSubmitted, &connections,
                     [&](quint64 id, quint64 generation, quint64 epoch, const QString &op) {
        if (!op.startsWith("seek ")) return;
        ++submitted;
        // The seek signal is synchronous with submitControl, before a
        // subsequent input can replace the player's target.
        commands.append(QJsonArray{trace.us(), qint64(id), op, player.positionTarget(),
                                   qint64(generation), qint64(epoch), accepted});
    });
    QObject::connect(&player, &Player::seekSettled, &connections, [&](double pos) {
        const auto time = trace.us();
        completions.append(QJsonArray{time, pos});
        if (final) {
            ++after;
            if (!settled) settled = time;
            if (!playing && !atTime(pos, target)) ++stale;
        }
    });
    QObject::connect(&player, &Player::positionChanged, &connections, [&](double pos) {
        if (!final) return;
        const auto observed = trace.us();
        progress.append(QJsonArray{observed, pos, bool(settled)});
        if (atTime(pos, target) && !applied) applied = observed;
        if (playing && match && !resumed && pos > target && pos < target + 1) resumed = observed;
    });
    QObject::connect(&video, &VideoWidget::frameSwapped, &connections, [&] {
        if (!final || player.playbackIdentity() != stamp || !video.canCaptureTransform(player.videoTransformVersion())
            || qint64(video.bufferRevision()) == revision) return;
        const auto shown = trace.us();
        revision = qint64(video.bufferRevision());
        if (match && playing) return;
        const auto pixels = displayedRows(video);
        readable = readable && !pixels.isEmpty() && pixels.size() == goal.size();
        const int difference = readable ? maxChannelDifference(pixels, goal) : -1;
        swaps.append(QJsonArray{shown, revision, difference});
        if (readable && difference <= 1 && !match) match = shown;
        if (match && !playing && difference > 1) ++stale;
    });

    const auto begin = trace.us();
    for (int i = 0; i < order.size(); ++i) {
        final = i == order.size() - 1;
        if (final) revision = qint64(video.bufferRevision());
        issued = trace.us();
        player.seek(times.at(order[i]));
        actions.append(QJsonArray{begin + i * 50000LL, issued, trace.us(), times.at(order[i])});
        if (!final) trace.dispatchUntil(issued + 50000);
    }
    const bool ready = QTest::qWaitFor([&] {
        return !player.seekInProgress() && settled && (playing ? player.position() > target : atTime(player.position(), target));
    }, 12000);
    trace.dispatchUntil(trace.us() + (playing ? 240000 : 180000));
    const auto restart = probe.restartUs();
    const auto destination = player.position();
    QJsonObject report{{"playing", playing}, {"rapid", rapid}, {"from", from}, {"target", target},
                       {"startUs", begin}, {"issuedUs", issued}, {"dispatched", actions},
                       {"accepted", accepted}, {"submitted", submitted}, {"commands", commands},
                       {"requests", requested}, {"progress", progress}, {"epoch", qint64(stamp.renderEpoch)},
                       {"settled", completions}, {"after", after}, {"swaps", swaps}, {"stale", stale},
                       {"decoderBefore", pair}, {"decoderAfter", probe.current()}, {"position", destination},
                       {"entry", stamp.entry}, {"generation", qint64(stamp.generation)}, {"paused", player.paused()},
                       {"ready", ready}, {"pending", player.seekInProgress()}};
    if (submitted && restart >= commands.last().toArray().at(0).toInteger()) report["restartUs"] = restart;
    if (match) report["matchUs"] = match;
    if (applied) report["positionUs"] = applied;
    if (settled) report["settledUs"] = settled;
    if (resumed) report["resumedUs"] = resumed;
    trace.write("seek", report);
    trace.check(readable, "failed to read a presented frame during seek");
    trace.check(ready && stamp == player.playbackIdentity() && accepted == order.size() && submitted >= 1
                && submitted <= accepted && player.paused() != playing && after == 1 && !stale,
                "incomplete, duplicated or obsolete seek");
    if (!playing) trace.check(match && applied && atTime(destination, target)
                              && maxChannelDifference(displayedRows(video), goal) <= 1, "wrong final frame");
}

void prime(TraceWindow &trial, bool playing)
{
    auto &player = trial.player;
    player.setPaused(true);
    trial.waitPaused();
    player.seek(.6);
    trial.trace.check(QTest::qWaitFor([&] {
        return !player.seekInProgress() && atTime(player.position(), .6);
    }, 10000), "failed to position before seeking");
    if (playing) {
        player.setPaused(false);
        trial.trace.check(QTest::qWaitFor([&] { return !player.paused() && player.position() > .6; }, 5000),
                          "playback not advancing");
    }
}
}

void seekStudy(TraceWindow &trial, DecoderProbe &probe, const QJsonObject &plan)
{
    auto &trace = trial.trace;
    auto &player = trial.player;
    const int fps = plan["fps"].toInt(), clip = plan["clip"].toInt();
    QList<double> times;
    for (const auto item : plan["targets"].toArray()) times.append(item.toDouble(-1));
    trace.check(times.size() == 6 && (fps == 30 || fps == 60), "invalid seek table");
    trial.pauseOnLoad();
    trial.load(0);
    trial.waitPaused();
    auto env = FramingMetrics::environment(player, trial.video);
    env["format"] = probe.format();
    trace.write("environment", env);
    const auto rows = references(trial, times, clip, fps);
    for (bool playing : {false, true}) {
        for (int i = 0; i < times.size(); ++i) {
            prime(trial, playing);
            measure(trial, probe, times, {i}, rows[i], playing);
        }
        const QList<int> burst{5, 0, 4, 1, 3, 2, 0, 5, 1, 4};
        prime(trial, playing);
        measure(trial, probe, times, burst, rows[burst.last()], playing);
    }
}
