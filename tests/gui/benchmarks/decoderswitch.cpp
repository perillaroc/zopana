#include "capture/captureservice.h"
#include "decoderprobe.h"
#include "tracewindow.h"
#include "framerows.h"

#include <QEventLoop>
#include <QSet>
#include <QTimer>

QJsonObject switchMemory();

void switchStudy(TraceWindow &trial, DecoderProbe &probe, const QJsonObject &plan)
{
    auto &player = trial.player;
    auto &trace = trial.trace;
    auto &video = trial.video;
    const bool stress = plan["stress"].toBool();
    const bool verifySwap = plan["switchFrames"].toBool();
    trace.check(!stress || !verifySwap, "cannot sample pixels during long switching");
    const auto order = plan["order"].toArray();
    const auto clips = plan["clips"].toArray();
    const bool hasOriginal = !stress && clips.size() == 4;
    trace.check(order.size() == (stress ? 97 : hasOriginal ? 13 : 8) && clips.size() == trial.paths.size(),
                "invalid switch order");
    QByteArray firstRows;
    auto *capture = trial.window.findChild<CaptureService *>();
    trace.check(capture != nullptr, "no capture service");
    trial.pauseOnLoad();
    QSet<quint64> pending;
    quint64 oldSeek = 0;
    int notices = 0;
    QObject connections;
    QObject::connect(&player, &Player::requestSubmitted, &connections, [&](quint64 id, auto, auto, const QString &) {
        pending.insert(id);
    });
    QObject::connect(&player, &Player::requestFinished, &connections, [&](quint64 id, bool current, bool ok) {
        pending.remove(id);
        if (id == oldSeek) {
            trace.write("superseded", {{"request", qint64(id)}, {"current", current}, {"ok", ok},
                                       {"generation", qint64(player.generation())}});
            oldSeek = 0;
        }
    });
    QObject::connect(&player, &Player::commandError, &connections, [&](const QString &) { ++notices; });
    const auto snapshot = [&](const QString &name, int round) {
        auto sample = switchMemory();
        const auto identity = player.playbackIdentity();
        sample["round"] = round;
        sample["entry"] = identity.entry;
        sample["generation"] = qint64(identity.generation);
        sample["epoch"] = qint64(identity.renderEpoch);
        sample["decoder"] = probe.current();
        sample["position"] = player.position();
        sample["paused"] = player.paused();
        sample["pending"] = pending.size();
        sample["errors"] = notices;
        trace.write(name, sample);
        trace.check(pending.isEmpty() && !oldSeek && !notices && !player.seekInProgress() && player.paused()
                    && qAbs(player.position()) < .00001 && video.canCaptureTransform(player.videoTransformVersion())
                    && !capture->hasReference() && !capture->comparing(), "invalid state after waiting");
    };
    for (int round = 0; round < order.size(); ++round) {
        const int index = order.at(round).toInt(-1);
        trace.check(index >= 0 && index < clips.size(), "unknown switch destination");
        const auto start = trace.us();
        if (!stress && round) {
            trace.check(capture->canPinReference() && capture->pinReference(), "cannot pin old clip");
            if (round == 3 || round == 6) {
                QEventLoop submitted;
                QObject::connect(&player, &Player::requestSubmitted, &submitted, [&](quint64 id, auto, auto, const QString &op) {
                    if (!op.startsWith("seek ")) return;
                    oldSeek = id;
                    submitted.quit();
                });
                QTimer::singleShot(1500, &submitted, &QEventLoop::quit);
                player.seek(2.5);
                submitted.exec();
                trace.check(oldSeek && pending.contains(oldSeek) && player.seekInProgress(), "no pending seek to supersede");
                trace.write("interrupted", {{"entry", player.playbackIdentity().entry}, {"pending", pending.size()},
                                            {"generation", qint64(player.generation())}, {"request", qint64(oldSeek)}});
            }
            if (round == 5) {
                player.stop(true);
                trace.check(QTest::qWaitFor([&] {
                    return pending.isEmpty() && probe.get("idle-active") == "yes";
                }, 8000) && !capture->hasReference(), "stop did not finish");
                trace.write("stop", {{"generation", qint64(player.generation())}});
            }
        }
        player.skipNextResume();
        if (verifySwap) trace.captureFirstClip(clips.at(index).toInt());
        trial.load(index);
        trial.waitPaused();
        if (!round) trace.write("environment", FramingMetrics::environment(player, video));
        if (!stress) {
            for (int sample = 0; sample < 2; ++sample) {
                if (sample) trace.dispatchUntil(trace.us() + 180000);
                if (hasOriginal && index == 3) {
                    // No embedded marker in the original. Require the same picture
                    // at PTS zero on both returns, separately from file identity.
                    trace.check(video.renderedBufferSize() == QSize(960, 540), "unexpected 540p texture");
                    const auto current = FrameRows::displayedRows(video);
                    if (firstRows.isEmpty()) firstRows = current;
                    const int difference = FrameRows::maxChannelDifference(firstRows, current);
                    QJsonObject original{{"generation", qint64(player.generation())}, {"sample", sample},
                                         {"entry", player.playbackIdentity().entry}, {"difference", difference},
                                         {"position", player.position()}, {"bytes", current.size()}};
                    if (verifySwap) original["rows"] = QString::fromLatin1(current.toBase64());
                    trace.write("original", original);
                    trace.check(!current.isEmpty() && difference <= 1, "original first frame changed");
                } else {
                    trial.checkMarker(clips.at(index).toInt(), 0);
                }
            }
        } else if (round) {
            trace.dispatchUntil(start + 350000);
        }
        trace.check(QTest::qWaitFor([&] { return pending.isEmpty(); }, 5000)
                    && !oldSeek && !notices && !player.seekInProgress() && player.paused() && qAbs(player.position()) < .00001
                    && !capture->hasReference() && !capture->comparing(), "incomplete switch or obsolete state");
        auto data = probe.format();
        data["round"] = round;
        bool audio = false, subtitles = false;
        for (const auto &track : player.tracks()) {
            if (track.type == "audio" && track.id == data["audio"].toString().toLongLong()) audio = true;
            if (track.type == "sub") subtitles = true;
        }
        data["audioMatched"] = audio;
        data["subtitlePresent"] = subtitles;
        trace.check(audio && !subtitles && data["subtitle"].toString().toLongLong() <= 0,
                    "wrong audio or stale subtitle after loading");
        data["entry"] = player.playbackIdentity().entry;
        data["generation"] = qint64(player.generation());
        data["position"] = player.position();
        data["elapsedUs"] = trace.us() - start;
        data["pending"] = pending.size();
        data["errors"] = notices;
        trace.write("switch", data);
        if (round % 4 == 0) {
            trace.dispatchUntil(trace.us() + 150000);
            snapshot("checkpoint", round);
        }
    }
    trace.dispatchUntil(trace.us() + 3000000);
    snapshot("settle", int(order.size() - 1));
}
