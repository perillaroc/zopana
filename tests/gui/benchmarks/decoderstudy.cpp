#include "decoderprobe.h"
#include "tracewindow.h"
#include "gpumemory.h"
#include "gpuengines.h"

#include <QTimer>

void seekStudy(TraceWindow &trial, DecoderProbe &probe, const QJsonObject &plan);
void switchStudy(TraceWindow &trial, DecoderProbe &probe, const QJsonObject &plan);
void imageStudy(TraceWindow &trial, DecoderProbe &probe, const QJsonObject &plan, const QDir &out);
void fallbackStudy(TraceWindow &trial, DecoderProbe &probe, const QJsonObject &plan, const QDir &out);

namespace {
qint64 processTicks()
{
    FILETIME created{}, exited{}, kernel{}, user{};
    FramingMetrics::require(GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user), "missing CPU time");
    const auto ticks = [](FILETIME f) { return (qint64(f.dwHighDateTime) << 32) + f.dwLowDateTime; };
    return ticks(kernel) + ticks(user);
}

QJsonObject sample(TraceWindow &trial, const DecoderProbe &probe, int index)
{
    auto &player = trial.player;
    PROCESS_MEMORY_COUNTERS_EX pm{sizeof(pm)};
    trial.trace.check(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pm),
                                           sizeof(pm)), "missing working set");
    auto data = FramingMetrics::resources(player);
    trial.trace.check(data.contains("frame-drop-count") && data.contains("decoder-frame-drop-count")
                      && data.contains("privateBytes"), "missing playback counters");
    data["workingSet"] = qint64(pm.WorkingSetSize);
    data["sample"] = index;
    data["decoder"] = probe.current();
    data["position"] = player.position();
    data["generation"] = qint64(player.generation());
    data["epoch"] = qint64(player.playbackIdentity().renderEpoch);
    data["entry"] = player.playbackIdentity().entry;
    const auto viewport = trial.video.framing().viewportPixels;
    const auto size = FramingProbe::storageSize(trial.video);
    const auto rendered = trial.video.renderedBufferSize();
    trial.trace.check(!size.isEmpty() && (!rendered.isValid() || rendered == size), "missing video buffer");
    data["pending"] = !rendered.isValid();
    data["viewportWidthPx"] = viewport.width();
    data["viewportHeightPx"] = viewport.height();
    data["width"] = size.width();
    data["height"] = size.height();
    data["revision"] = qint64(trial.video.bufferRevision());
    data["cpu100ns"] = processTicks();
    data["sampleUs"] = trial.trace.us();
    return data;
}

void stream(TraceWindow &trial, DecoderProbe &probe, const QJsonObject &plan)
{
    const int count = plan["samples"].toInt(), warmup = plan["warmupMs"].toInt();
    auto &player = trial.player;
    auto &trace = trial.trace;
    auto &video = trial.video;
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    trace.check((count == 24 && warmup == 1000) || (count == 120 && warmup == 2000), "wrong steady duration");
    for (int pass = 0; pass < 2; ++pass) {
        player.skipNextResume();
        trial.load(0);
        const auto stamp = player.playbackIdentity();
        auto environment = FramingMetrics::environment(player, video);
        environment["format"] = probe.format();
        environment["pass"] = pass;
        environment["processors"] = int(info.dwNumberOfProcessors);
        const auto buffer = FramingProbe::storageSize(video);
        const auto viewport = video.framing().viewportPixels;
        environment["width"] = buffer.width();
        environment["height"] = buffer.height();
        trace.write("environment", environment);
        std::unique_ptr<GpuMemory> memory;
        std::unique_ptr<GpuEngines> engines;
        if (plan["gpu"].toBool()) {
            memory = std::make_unique<GpuMemory>();
            engines = std::make_unique<GpuEngines>();
        }
        trace.dispatchUntil(trace.us() + 1000LL * warmup);
        trace.check(!player.paused() && player.position() > 0 && player.position() < warmup / 1000. + 2
                    && probe.get("speed").toDouble() == 1, "playback did not start normally");

        QList<qint64> swaps, revisions, beats;
        swaps.reserve(2400);
        revisions.reserve(2400);
        beats.reserve(9000);
        auto revision = video.bufferRevision();
        bool sizesMatch = true;
        QObject watch;
        QObject::connect(&video, &VideoWidget::frameSwapped, &watch, [&] {
            if (video.bufferRevision() == revision || player.playbackIdentity() != stamp
                || !video.canCaptureTransform(player.videoTransformVersion())) return;
            revision = video.bufferRevision();
            swaps << trace.us();
            sizesMatch = sizesMatch && video.renderedBufferSize() == buffer && video.framing().viewportPixels == viewport;
            revisions << qint64(revision);
        });
        QTimer heartbeat;
        QObject::connect(&heartbeat, &QTimer::timeout, &watch, [&] { beats << trace.us(); });
        heartbeat.setTimerType(Qt::PreciseTimer);
        heartbeat.start(4);
        bool pending = false;
        for (int i = 0; i <= count; ++i) {
            if (i) trace.dispatchUntil(trace.us() + 250000);
            trace.check(player.state() == Player::State::Loaded && player.playbackIdentity() == stamp
                        && !player.seekInProgress() && !player.paused(), "continuous playback was interrupted");
            auto row = sample(trial, probe, i);
            pending = row["pending"].toBool();
            row["swaps"] = int(swaps.size());
            if (memory) {
                row["gpuMemory"] = memory->sample();
                row["engines"] = engines->sample(!i);
                row["queryEndUs"] = trace.us();
            }
            trace.write("sample", row);
        }
        heartbeat.stop();
        trace.check(!swaps.isEmpty() && !beats.isEmpty(), "no new pictures or heartbeat");
        // A pending final sample must also be followed by a new, correctly sized frame.
        // This extra observation stays outside CPU, elapsed time and swap statistics.
        const auto measured = swaps.size();
        QJsonArray following;
        if (pending) {
            trace.check(QTest::qWaitFor([&] { return swaps.size() > measured; }, 2000)
                        && player.playbackIdentity() == stamp, "missing frame after last sample");
            following = QJsonArray{swaps[measured], revisions[measured]};
        }
        trace.check(sizesMatch, "changed presentation or frame dimensions");
        QJsonArray frames, ticks;
        for (qsizetype i = 0; i < measured; ++i) frames.append(QJsonArray{swaps[i], revisions[i]});
        for (qint64 beat : beats) ticks.append(beat);
        trace.write("play", {{"pass", pass}, {"swaps", frames}, {"following", following},
                             {"heartbeat", ticks}, {"format", probe.format()}});
    }
}
}

void measureDecoder(PlaybackTrace &trace, const QDir &out, const QStringList &media, const QJsonObject &plan)
{
    const auto mode = plan["mode"].toString();
    const auto request = plan["requested"].toString();
    Player player;
    trace.check(!media.isEmpty() && player.initialize(), "cannot initialize decoder study");
    const auto playlist = mode == "images" ? media.mid(0, 1) : mode == "failure" ? media.mid(0, 2) : media;
    TraceWindow trial(trace, player, out, playlist);
    DecoderProbe probe(player, [&] { return trace.us(); });
    trace.check(probe.get("hwdec") == "no", "the product must still default to software");
    const auto injection = plan["injection"].toString();
    const bool refused = mode == "failure" && injection == "reject";
    if (mode == "failure" && injection == "unsupported")
        trace.check(!mpv_set_property_string(player.handle(), "hwdec-codecs", "vp9"), "codec filter unavailable");
    // Fault injection at the option boundary. Do not attribute this refusal to the driver.
    const auto option = refused ? QJsonObject{{"requested", request}, {"code", MPV_ERROR_PROPERTY_FORMAT},
                                               {"simulated", true}, {"setting", probe.get("hwdec")}}
                                : probe.request(request);
    trace.write("request", option);
    trace.check(refused ? option["setting"] == "no"
                        : option["code"].toInt(-1) == 0 && option["setting"].toString() == request,
                "decoder request rejected");
    if (mode == "stream") stream(trial, probe, plan);
    else if (mode == "seek") seekStudy(trial, probe, plan);
    else if (mode == "switch") switchStudy(trial, probe, plan);
    else if (mode == "images") imageStudy(trial, probe, plan, out);
    else if (mode == "failure") fallbackStudy(trial, probe, plan, out);
    else throw std::runtime_error("unknown decoder study");
    trace.write("decoderEvents", {{"changes", probe.takeEvents()}});
}
