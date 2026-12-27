#include "tracewindow.h"
#include "gpumemory.h"
#include "playbackevents.h"
#include "capture/captureservice.h"
#include "navigationprobe.h"

#include <QFutureWatcher>
#include <QLabel>
#include <QSet>
#include <QTimer>
#include <array>
#include <tlhelp32.h>

class DecoderThreadProbe
{
public:
    static void automatic(Player &player)
    {
        QObject::connect(&player, &Player::mediaChanged, &player, [&player](Player::State state) {
            if (state == Player::State::Loading) player.limitReplayThreads_ = false;
        });
    }

    static int pending(Player &player) { return int(player.requests_.size()); }
};

using FramingMetrics::require;
using FramingMetrics::stringProperty;

// These are cumulative process counters. They cannot identify a file or a
// particular worker. Sample on the observer only, outside the timing callbacks.
static QJsonObject processActivity()
{
    FILETIME created{}, exited{}, kernel{}, user{};
    IO_COUNTERS io{};
    const auto process = GetCurrentProcess();
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user) || !GetProcessIoCounters(process, &io))
        return {}; // A missing sample will invalidate the trial during review.
    const auto micros = [](const FILETIME &time) {
        return qint64((quint64(time.dwHighDateTime) << 32 | time.dwLowDateTime) / 10);
    };
    return {{"cpuUs", micros(kernel) + micros(user)}, {"reads", qint64(io.ReadOperationCount)},
            {"readBytes", qint64(io.ReadTransferCount)}, {"writes", qint64(io.WriteOperationCount)},
            {"writeBytes", qint64(io.WriteTransferCount)}};
}

QJsonObject switchMemory()
{
    const auto process = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX pm{sizeof(pm)};
    DWORD handles = 0;
    require(GetProcessHandleCount(process, &handles) &&
            GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pm), sizeof(pm)),
            "missing process counters");
    QJsonObject data{{"privateBytes", qint64(pm.PrivateUsage)}, {"workingSet", qint64(pm.WorkingSetSize)},
                     {"handles", int(handles)}, {"user", int(GetGuiResources(process, GR_USEROBJECTS))},
                     {"gdi", int(GetGuiResources(process, GR_GDIOBJECTS))}};
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    require(snapshot != INVALID_HANDLE_VALUE, "thread snapshot failed");
    THREADENTRY32 thread{sizeof(thread)};
    int live = 0;
    for (bool ok = Thread32First(snapshot, &thread); ok; ok = Thread32Next(snapshot, &thread)) {
        if (thread.th32OwnerProcessID == GetCurrentProcessId()) ++live;
    }
    CloseHandle(snapshot);
    require(live > 0, "no threads found");
    data["threads"] = live;

    std::array<HANDLE, 256> heaps{};
    const auto count = GetProcessHeaps(DWORD(heaps.size()), heaps.data());
    qint64 allocated = 0, committed = 0;
    int measured = 0;
    for (DWORD i = 0; i < count && i < heaps.size(); ++i) {
        HEAP_SUMMARY summary{sizeof(summary)};
        if (!HeapSummary(heaps[i], 0, &summary)) continue;
        ++measured;
        allocated += summary.cbAllocated;
        committed += summary.cbCommitted;
    }
    data["heapCount"] = int(count);
    data["measuredHeaps"] = measured;
    if (measured) {
        data["heapAllocated"] = allocated;
        data["heapCommitted"] = committed;
    }

    MEMORY_BASIC_INFORMATION region{};
    qint64 priv = 0, mapped = 0, images = 0;
    for (quintptr address = 0; VirtualQuery(reinterpret_cast<const void *>(address), &region, sizeof(region));
         address = quintptr(region.BaseAddress) + region.RegionSize) {
        if (region.State != MEM_COMMIT) continue;
        if (region.Type == MEM_PRIVATE) priv += region.RegionSize;
        if (region.Type == MEM_MAPPED) mapped += region.RegionSize;
        if (region.Type == MEM_IMAGE) images += region.RegionSize;
    }
    data["privateRegions"] = priv;
    data["mappedRegions"] = mapped;
    data["imageRegions"] = images;
    return data;
}

namespace {
void checkpoint(TraceWindow &trial, int round, bool readback, const QSet<GLuint> &names,
                const GpuMemory *gpu)
{
    auto &video = trial.video;
    auto &player = trial.player;
    QImage image;
    if (readback) {
        image = video.grabFramebuffer();
        trial.trace.check(!image.isNull() && image.pixelColor(image.rect().center()) != Qt::black, "blank frame");
    }
    auto data = switchMemory();
    video.makeCurrent();
    int live = 0;
    for (auto name : names) live += video.context()->functions()->glIsFramebuffer(name) == GL_TRUE;
    video.doneCurrent();
    trial.trace.check(live == 1 && names.contains(video.defaultFramebufferObject()), "wrong framebuffer count");
    NavigationProbe nav(*trial.window.findChild<FramingPad *>("controlPanPad"));
    const auto *captures = trial.window.findChild<CaptureService *>();
    const auto *overlay = trial.window.findChild<QLabel *>("referenceFrameImage");
    trial.trace.check(!captures->hasReference() && !captures->comparing() && overlay->pixmap().isNull()
                      && !nav.pending() && !nav.reads() && nav.players() == 1
                      && captures->findChildren<QFutureWatcherBase *>().isEmpty(), "unexpected pending work");
    const auto size = video.renderedBufferSize();
    data["navigation"] = nav.counters();
    data["pending"] = DecoderThreadProbe::pending(player);
    data["round"] = round;
    data["generation"] = qint64(player.generation());
    data["entry"] = player.playbackIdentity().entry;
    data["position"] = player.position();
    data["readback"] = readback;
    data["liveFramebuffers"] = live;
    data["viewport"] = QJsonArray{video.framing().viewportPixels.width(), video.framing().viewportPixels.height()};
    data["texture"] = QJsonArray{size.width(), size.height()};
    data["decoder"] = stringProperty(player, "hwdec-current");
    trial.trace.check(!size.isEmpty() && player.paused() && data["decoder"] == "no", "unexpected paused state");
    if (gpu) data["gpuMemory"] = gpu->sample();
    trial.trace.write("checkpoint", data);
}

void settle(PlaybackTrace &trace, std::unique_ptr<Player> &player, std::unique_ptr<TraceWindow> &trial,
            const QString &release, const GpuMemory *gpu)
{
    const auto record = [&](const char *step, int seconds) {
        auto data = switchMemory();
        if (gpu) data["gpuMemory"] = gpu->sample();
        data["step"] = step;
        data["seconds"] = seconds;
        data["window"] = bool(trial);
        data["player"] = bool(player);
        trace.write("settle", data);
    };
    for (const auto *step : {"pause", "stop", "window", "player"}) {
        record(step, -1);
        if (release == "release") {
            if (QByteArrayView(step) == "stop") {
                player->stop(true);
                trace.check(QTest::qWaitFor([&] {
                    return !DecoderThreadProbe::pending(*player) && stringProperty(*player, "idle-active") == "yes";
                }, 8000), "stop did not complete");
            } else if (QByteArrayView(step) == "window") {
                trial.reset();
            } else if (QByteArrayView(step) == "player") {
                player.reset();
            }
        }
        QElapsedTimer timer;
        timer.start();
        for (const auto seconds : {3, 30, 120}) {
            QTest::qWait(qMax<qint64>(0, seconds * 1000 - timer.elapsed()));
            record(step, seconds);
            if (release == "short") return;
        }
    }
}
}

void measureSwitches(PlaybackTrace &trace, const QDir &out, const QStringList &media, const QJsonObject &plan)
{
    const auto mode = plan["mode"].toString();
    const auto intro = plan["intro"].toString();
    const auto release = plan["release"].toString();
    const int rounds = plan["rounds"].toInt(), dwell = plan["dwellMs"].toInt();
    const int play = plan["playMs"].toInt();
    trace.check(!play || (play >= 300 && play <= 1500 && play < dwell && intro == "none"
                         && (mode == "single" || mode == "reload")), "invalid active playback plan");
    const int cycle = plan.contains("cycle") ? plan["cycle"].toInt() : 2;
    const bool validMedia = plan.contains("cycle")
        ? (mode == "single" || mode == "idle") && cycle >= 2 && cycle <= media.size()
          && cycle % 2 == 0 && rounds % cycle == 0 && media.size() <= 512 && media.size() % 2 == 0
        : media.size() == 2;
    trace.check(validMedia && rounds >= 4 && rounds <= 512 && rounds % 4 == 0 && dwell >= 0 && dwell <= 2000
                && QStringList{"idle", "seek", "reload", "single", "burst"}.contains(mode)
                && QStringList{"none", "manual", "auto"}.contains(intro)
                && QStringList{"short", "hold", "release"}.contains(release), "invalid switch plan");

    auto player = std::make_unique<Player>();
    trace.check(player->initialize(), "cannot initialize libmpv");
    auto trial = std::make_unique<TraceWindow>(trace, *player, out, media);
    auto &video = trial->video;
    if (plan["automatic"].toBool()) DecoderThreadProbe::automatic(*player);
    if (intro == "auto") {
        auto preferences = trial->session.preferences();
        preferences.skipEnabled = preferences.introEnabled = preferences.outroEnabled = true;
        preferences.introSeconds = 4;
        preferences.outroSeconds = 6;
        trace.check(trial->session.applyPreferences(preferences), "cannot enable intro");
    } else {
        trial->pauseOnLoad();
    }
    // Keep this extra client, timer and logging out of the memory measurements.
    const auto timing = plan["timing"].toString();
    std::unique_ptr<PlaybackEvents> events;
    QJsonArray beats;
    std::unique_ptr<QTimer> heartbeat;
    if (!timing.isEmpty()) {
        trace.check((timing == "control" || timing == "events" || timing == "verbose") && release == "short"
                    && !play && (mode == "single" || mode == "reload"), "bad load timing mode");
    }
    if (!timing.isEmpty() && timing != "control") {
        events = std::make_unique<PlaybackEvents>(*player, [clock = trace.clock()] {
            return clock.nsecsElapsed() / 1000;
        }, timing == "verbose" ? PlaybackEvents::Mode::Details : PlaybackEvents::Mode::Timing, processActivity);
        heartbeat = std::make_unique<QTimer>();
        heartbeat->setTimerType(Qt::PreciseTimer);
        QObject::connect(heartbeat.get(), &QTimer::timeout, heartbeat.get(), [&] { beats.append(trace.us()); });
        heartbeat->start(4);
    }
    if (!timing.isEmpty()) {
        const auto start = trace.us();
        QTest::qWait(2200);
        trace.write("warmup", {{"startUs", start}});
    }
    const auto flushTimeline = [&](int round) {
        if (!events) return;
        trace.write("timeline", {{"round", round}, {"pid", qint64(GetCurrentProcessId())},
                                 {"beats", beats}, {"events", events->take()}});
        beats = QJsonArray{};
    };
    std::unique_ptr<GpuMemory> gpu;
    if (plan["gpuMemory"].toBool()) gpu = std::make_unique<GpuMemory>();
    QSet<GLuint> framebuffers;
    int seeks = 0, skips = 0;
    QObject connections;
    QObject::connect(&video, &VideoWidget::frameSwapped, &connections, [&] {
        if (const auto id = video.defaultFramebufferObject()) framebuffers.insert(id);
    });
    QObject::connect(player.get(), &Player::requestSubmitted, &connections, [&](auto, auto, auto, const QString &op) {
        if (op.startsWith("seek ")) ++seeks;
    });
    QObject::connect(player.get(), &Player::startPositionResolved, &connections,
                     [&](auto id, Player::StartPosition why, bool ok) {
        if (id == player->playbackIdentity() && ok && why == Player::StartPosition::SkipIntro) ++skips;
    });
    const auto seek = [&](double seconds) {
        player->seek(seconds);
        trace.check(QTest::qWaitFor([&] {
            return !player->seekInProgress() && qAbs(player->position() - seconds) < .00001;
        }, 7000), "position mismatch");
    };
    for (int round = 0; round <= rounds; ++round) {
        const auto start = trace.us();
        const bool load = !round || (mode != "idle" && mode != "seek");
        const int index = round && (mode == "single" || mode == "burst") ? (round - 1) % cycle : 0;
        if (load) {
            const int before = skips;
            trial->load(index, round && mode == "burst");
            if (intro == "auto") {
                trace.check(QTest::qWaitFor([&] {
                    return skips == before + 1 && !player->seekInProgress() && !player->paused();
                }, 7000), "intro not resolved");
                player->setPaused(true);
            }
            trial->waitPaused();
            if (intro == "manual") seek(4);
        } else if (mode == "seek") {
            seek(5);
            seek(intro == "none" ? 0 : 4);
        }
        if (!round) trace.write("environment", FramingMetrics::environment(*player, video));
        if (play) {
            const auto before = video.bufferRevision();
            const auto begin = trace.us();
            player->setPaused(false);
            QTest::qWait(play);
            player->setPaused(true);
            trial->waitPaused();
            trace.check(video.bufferRevision() > before && player->position() > 0, "playback did not advance");
            trace.write("active", {{"round", round}, {"elapsedUs", trace.us() - begin},
                                   {"frames", qint64(video.bufferRevision() - before)},
                                   {"position", player->position()}, {"entry", player->playbackIdentity().entry}});
        }
        const auto active = trace.us() - start;
        if (round && active < 1000 * dwell) QTest::qWait(dwell - active / 1000);
        const auto elapsed = trace.us() - start;
        int64_t setting = -1;
        trace.check(!mpv_get_property(player->handle(), "vd-lavc-threads", MPV_FORMAT_INT64, &setting)
                    && player->itemId() == trial->ids[index] && !player->seekInProgress() && player->paused(),
                    "unstable checkpoint");
        trace.write("round", {{"round", round}, {"activeUs", active}, {"elapsedUs", elapsed},
                              {"generation", qint64(player->generation())}, {"entry", player->playbackIdentity().entry},
                              {"seeks", seeks}, {"skips", skips}, {"threadSetting", qint64(setting)}});
        if (round % 4 == 0) {
            QTest::qWait(150);
            checkpoint(*trial, round, plan["readback"].toBool(), framebuffers, gpu.get());
            flushTimeline(round);
        }
    }
    // Only the short pause is permitted with a second event client.
    settle(trace, player, trial, release, gpu.get());
    flushTimeline(-1);
}
