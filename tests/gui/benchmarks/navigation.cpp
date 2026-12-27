#include "app/sessioncontroller.h"
#include "app/uilanguage.h"
#include "ui/actions/playeractions.h"
#include "framingmetrics.h"
#include "navigationprobe.h"
#include "playbacktrace.h"
#include "playlist/playlistcontroller.h"
#include "stalltrace.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QSet>
#include <QTabWidget>
#include <QTest>
#include <QToolButton>
#include <clocale>
#include <cstdio>

class VideoBufferProbe
{
public:
    static void watch(VideoWidget &video, StallTrace *trace)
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
};

namespace {
using namespace FramingMetrics;

// Use a single initial clip and the same final destination even for the timed
// wait control. Each preconditioning load has its own entry and matching swap.
std::unique_ptr<StallTrace> beforeNavigation(Player &player, MainWindow &window, const QString &path,
                                             const QDir &out, const QJsonObject &plan)
{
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
            if (log) VideoBufferProbe::watch(video, log.get());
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
    if (log) VideoBufferProbe::watch(video, log.get());
    queue.play(ids[1]);
    target.finish(ids[1], path, 1);
    trace.complete();
    return log;
}

void dispatchFor(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, Qt::PreciseTimer, &loop, &QEventLoop::quit);
    loop.exec();
}

class Trace final : public QObject
{
public:
    Trace(Player &player, VideoWidget &video, FramingPad &pad, bool enabled, StallTrace *log = nullptr, bool repeat = false)
        : player_(player), video_(video), pad_(pad), probe_(pad), images_(enabled && player.paused()),
          shown_(video.framing()), painted_(shown_)
    {
        log_ = log;
        initialReads_ = repeat ? probe_.reads() : 0;
        require(enabled || repeat || probe_.useGeometryOnly(), "the map must be inactive at startup");
        require(pad.isVisible() && pad.isEnabled() && !pad.navigation(), "expected a visible pan pad");
        video.installEventFilter(this);
        pad.installEventFilter(this);
        connect(&video, &VideoWidget::frameSwapped, this, [this] {
            if (shown_ == painted_) return;
            shown_ = painted_;
            swaps_.append({us(), paintedFocus_});
            if (log_) log_->mark("target", qRound(paintedFocus_ * 1e6));
        });
        if (log_) clock_ = log_->clock();
        else clock_.start();
    }

    QJsonObject measure()
    {
        prepare();
        waitForView();
        QTest::qWait(250);
        swaps_.clear();
        swaps_.reserve(100);
        inputs_.reserve(100);
        beats_.reserve(1500);
        QJsonObject checkpoints;
        checkpoints["before"] = snapshot();
        QTimer heartbeat;
        heartbeat.setTimerType(Qt::PreciseTimer);
        connect(&heartbeat, &QTimer::timeout, this, [this] { beats_.append(us()); });
        heartbeat.start(4);
        const auto open = us();
        if (log_) log_->input("open", open);
        click("controlNavigationMode");
        if (log_) log_->mark("returned");
        dispatchFor(350);
        require(pad_.navigation() && firstPaint_ >= open && (imagePaint_ >= open) == images_, "map did not paint");
        checkCache(images_);
        const auto key = pad_.preview().cacheKey();
        checkpoints["ready"] = snapshot();
        dispatchFor(1000);
        checkpoints["idle"] = snapshot();
        checkCache(images_);
        const auto box = pad_.mapOutline();
        const auto area = pad_.mapPicture();
        require(!box.isEmpty() && !area.isEmpty(), "map geometry unavailable");
        drag(80, 16);
        waitForView();
        const auto dragSwaps = swaps_.size();
        require(dragSwaps > 1, "no effective changes during drag");
        checkpoints["drag"] = snapshot();
        for (int i = 0; i < 12; ++i) {
            const auto n = swaps_.size();
            const auto target = i % 2 ? .65 : .35;
            if (log_) log_->input("recall", us(), qRound(target * 1e6));
            inputs_.append({us(), i % 2 ? "view2" : "view1", target, -1});
            click(i % 2 ? "controlRecallView2" : "controlRecallView1");
            if (log_) log_->mark("returned");
            waitForView();
            require(swaps_.size() == n + 1 && atFocus(target), "expected one swap at saved focus");
            dispatchFor(25);
        }
        dispatchFor(200);
        checkCache(images_);
        require(key == pad_.preview().cacheKey(), "same frame replaced during interaction");
        checkpoints["recalled"] = snapshot();
        click("controlPanMode");
        dispatchFor(150);
        heartbeat.stop();
        checkCache(false);
        checkpoints["closed"] = snapshot();
        require(probe_.reads() == initialReads_ + quint64(images_) && probe_.requests() == probe_.reads(), "unexpected readback");
        QJsonArray inputs, swaps, beats;
        for (const auto &row : inputs_) inputs.append(QJsonArray{row.time, row.action, row.x, row.plan});
        for (const auto &row : swaps_) swaps.append(QJsonArray{row.time, row.x});
        for (auto tick : beats_) beats.append(tick);
        QJsonObject result{{"openUs", open}, {"mapPaintUs", firstPaint_}, {"saveReturnedUs", saves_},
                           {"mapWidth", area.width()}, {"mapHeight", area.height()}, {"scale", video_.zoomScale()},
                           {"inputs", inputs}, {"swaps", swaps}, {"dragSwaps", dragSwaps},
                           {"heartbeatUs", beats}, {"checkpoints", checkpoints}};
        if (images_) result["imagePaintUs"] = imagePaint_;
        return result;
    }

    QJsonObject stress()
    {
        QJsonArray samples;
        QSet<GLuint> names;
        auto *context = video_.context();
        const auto viewport = video_.framing().viewportPixels;
        const auto stamp = player_.playbackIdentity();
        const auto time = player_.position();
        const auto checkpoint = [&](int round) {
            auto sample = snapshot();
            require(video_.context() == context && video_.framing().viewportPixels == viewport
                && player_.playbackIdentity() == stamp && player_.paused() && player_.position() == time,
                "clip, renderer, playback time or window changed");
            video_.makeCurrent();
            int live = 0;
            for (auto name : names) live += context->functions()->glIsFramebuffer(name) == GL_TRUE;
            video_.doneCurrent();
            require(live == 1, "wrong number of live viewport framebuffers");
            sample["round"] = round;
            sample["liveFramebuffers"] = live;
            return sample;
        };
        for (int i = 1; i <= 96; ++i) {
            prepare();
            click("controlNavigationMode");
            QTest::qWait(100);
            checkCache(images_);
            drag(8, 2);
            click("controlRecallView1");
            require(atFocus(.35), "wrong first view");
            click("controlRecallView2");
            require(atFocus(.65), "wrong second view");
            click("controlPanMode");
            video_.resetView();
            waitForView();
            checkCache(false);
            names.insert(video_.defaultFramebufferObject());
            require(probe_.reads() == (images_ ? i : 0) && probe_.requests() == probe_.reads(),
                    "expected at most one request per visit");
            if (i % 4 == 0) {
                QTest::qWait(150);
                samples.append(checkpoint(i));
            }
        }
        QTest::qWait(3000);
        return {{"samples", samples}, {"settled", checkpoint(96)}};
    }

private:
    bool eventFilter(QObject *target, QEvent *event) override
    {
        if (event->type() != QEvent::Paint) return false;
        if (target == &video_) {
            painted_ = video_.framing();
            paintedFocus_ = video_.viewFocus().x();
        } else if (pad_.navigation()) {
            if (log_) log_->mark(pad_.preview().isNull() ? "map" : "image");
            if (firstPaint_ < 0) firstPaint_ = us();
            if (imagePaint_ < 0 && !pad_.preview().isNull()) imagePaint_ = us();
        }
        return false;
    }

    qint64 us() const { return clock_.nsecsElapsed() / 1000; }

    void click(const char *name)
    {
        auto *button = pad_.window()->findChild<QToolButton *>(name);
        require(button && button->isVisible() && button->isEnabled(), "control unavailable");
        button->click();
    }

    void prepare()
    {
        for (int i : {1, 2}) {
            video_.restoreView(8, {i == 1 ? .35 : .65, .5});
            const auto begin = us();
            click(i == 1 ? "controlSaveView1" : "controlSaveView2");
            saves_.append(us() - begin);
        }
        video_.restoreView(8, {.5, .5});
    }

    void waitForView()
    {
        require(QTest::qWaitFor([&] { return shown_ == video_.framing(); }), "map swap timed out");
    }

    bool atFocus(double x) const
    {
        return video_.zoomScale() == 8 && (video_.viewFocus() - QPointF(x, .5)).manhattanLength() < 1e-8;
    }

    void drag(int count, int ms)
    {
        const auto origin = pad_.mapOutline().center();
        const auto width = pad_.mapPicture().width();
        const auto send = [&](QEvent::Type type, QPointF point) {
            QMouseEvent event(type, point, pad_.mapToGlobal(point),
                              type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                              type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&pad_, &event);
        };
        send(QEvent::MouseButtonPress, origin);
        const auto begin = us();
        for (int i = 1; i <= count; ++i) {
            const double offset = .4 * qMin(i, count - i) / count;
            const auto plan = begin + (i - 1) * ms * 1000;
            if (log_) log_->input("move", plan, qRound((.5 + offset) * 1e6));
            inputs_.append({us(), "move", .5 + offset, plan});
            send(QEvent::MouseMove, origin + QPointF(width * offset, 0));
            if (log_) log_->mark("returned");
            require(atFocus(.5 + offset), "unexpected drag position");
            dispatchFor(ms);
        }
        send(QEvent::MouseButtonRelease, origin);
        require(atFocus(.5), "drag did not return to center");
    }

public:
    void fullView()
    {
        const auto crop = shown_;
        const auto preview = us();
        if (log_) log_->input("preview", preview);
        require(video_.beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey), "preview unavailable");
        if (log_) log_->mark("returned");
        waitForView();
        require(shown_.scale == 1, "not showing full view");
        const auto restore = us() + 200000;
        dispatchFor(200);
        if (log_) log_->input("restore", restore);
        video_.endFullViewPreview(VideoWidget::FullViewInput::ViewingKey);
        if (log_) log_->mark("returned");
        waitForView();
        require(shown_ == crop, "preview did not restore crop");
    }

private:
    void checkCache(bool expected) const
    {
        require(probe_.players() == 1 && probe_.accountedFor() && !probe_.failed() && !probe_.stale()
            && !pad_.preview().isNull() == expected, "unexpected player, pending work or map image");
    }

    QJsonObject snapshot() const
    {
        auto values = resources(player_);
        values["navigation"] = probe_.counters();
        values["position"] = player_.position();
        values["timeUs"] = us();
        return values;
    }

    Player &player_;
    VideoWidget &video_;
    FramingPad &pad_;
    NavigationProbe probe_;
    bool images_;
    VideoWidget::Framing shown_, painted_;
    double paintedFocus_ = 0;
    QElapsedTimer clock_;
    qint64 firstPaint_ = -1, imagePaint_ = -1;
    struct Input { qint64 time; const char *action; double x; qint64 plan; };
    struct Swap { qint64 time; double x; };
    QList<Input> inputs_;
    QList<Swap> swaps_;
    QList<qint64> beats_;
    QJsonArray saves_;
    StallTrace *log_ = nullptr;
    quint64 initialReads_ = 0;
};

void run(const QString &path, const QDir &out, const QString &scenario, bool enabled)
{
    const bool playing = scenario == "4k-playing";
    const bool stress = scenario == "stress";
    require(!out.exists() && out.mkpath("."), "use a fresh output directory");
    SettingsStore settings(out.filePath("config"));
    HistoryStore history(out.filePath("data"));
    Player player;
    require(player.initialize(), "libmpv unavailable");
    MainWindow window(player);
    SessionController session(player, window, settings, history, settings.load(), UiLanguage::SimplifiedChinese);
    auto &video = window.sessionUi().video;
    player.setMuted(true);
    window.resize(960, 640);
    window.show();
    require(QTest::qWaitFor([&] { return video.rendererReady(); }, 8000), "renderer unavailable");
    const auto plan = StallTrace::plan();
    require(!stress || plan.isEmpty(), "stress and stall modes are separate");
    std::unique_ptr<StallTrace> log;
    if (plan.contains("rounds")) log = beforeNavigation(player, window, QDir::fromNativeSeparators(path), out, plan);
    else window.ingestPaths({path}, true);
    require(QTest::qWaitFor([&] {
        return player.videoTransformReady() && video.canCaptureTransform(player.videoTransformVersion())
            && player.position() > 0;
    }, 15000), "video did not start");
    if (!playing) {
        player.setPaused(true);
        require(QTest::qWaitFor([&] { return player.paused() && player.canSetLoopPoint(); }), "pause unavailable");
        player.seek(1);
        require(QTest::qWaitFor([&] { return !player.seekInProgress() && qAbs(player.position() - 1) < .0001; }),
                "cannot pause at the common timestamp");
    }
    window.sessionUi().actions.get(PlayerActions::ControlWindowToggle)->trigger();
    auto *tabs = window.findChild<QTabWidget *>("controlTabs");
    require(tabs && tabs->isVisible(), "control window unavailable");
    tabs->setCurrentIndex(1);
    auto *pad = tabs->findChild<FramingPad *>("controlPanPad");
    require(pad != nullptr, "missing map control");
    QTest::qWait(500);
    const auto settingsValue = stringProperty(player, "vd-lavc-threads");
    auto result = environment(player, video);
    result["media"] = QFileInfo(path).fileName();
    result["scenario"] = scenario;
    result["enabled"] = enabled;
    result["decoderThreadSetting"] = settingsValue;
    result["startPosition"] = player.position();
    require(player.paused() != playing && video.canUseSavedViews() && result["hwdec"] == "no",
            "unexpected initial playback state or decoder");
    if (!plan.contains("rounds")) log = StallTrace::open(out, plan, player, video);
    if (log) {
        static_cast<OverlayApplication *>(qApp)->observeOverlays(window, log.get());
        VideoBufferProbe::watch(video, log.get());
    }
    if (!plan.isEmpty()) dispatchFor(2050);
    const auto visit = [&](bool repeat) {
        const auto label = repeat ? QStringLiteral("repeat") : QStringLiteral("first");
        if (!plan.isEmpty()) result[label + "Begin"] = StallTrace::boundary(player, log.get());
        if (log) log->mark(repeat ? "repeat" : "first");
        Trace trace(player, video, *pad, enabled, log.get(), repeat);
        auto report = stress ? trace.stress() : trace.measure();
        if (!plan.isEmpty()) {
            trace.fullView();
            if (log) log->mark("visitEnd");
            result[label + "End"] = StallTrace::boundary(player, log.get());
        }
        return report;
    };
    result["trace"] = visit(false);
    if (!plan.isEmpty()) {
        result["plan"] = plan;
        video.resetView();
        dispatchFor(350);
        result["repeat"] = visit(true);
    }
    if (!plan.isEmpty()) dispatchFor(2050);
    if (log) {
        log->finish();
        log.reset();
    }
    result["endPosition"] = player.position();
    require(player.paused() != playing && player.state() == Player::State::Loaded
        && (playing ? player.position() > result["startPosition"].toDouble()
                    : player.position() == result["startPosition"].toDouble())
        && settingsValue == stringProperty(player, "vd-lavc-threads"), "playback or decoder changed");
    window.close();
    player.shutdown();
    QFile file(out.filePath("results.json"));
    const auto payload = QJsonDocument(result).toJson();
    require(file.open(QFile::WriteOnly | QFile::NewOnly) && file.write(payload) == payload.size() && file.flush(),
            "cannot save map timings");
}
}

int main(int argc, char **argv)
{
    OverlayApplication app(argc, argv);
    SettingsStore::setApplicationIdentity();
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    std::setlocale(LC_NUMERIC, "C");
    const auto args = app.arguments();
    const QStringList scenarios{"grid-paused", "4k-paused", "4k-playing", "stress"};
    if (args.size() != 5 || !scenarios.contains(args[3]) || (args[4] != "image" && args[4] != "geometry")) {
        std::fputs("Usage: zopana_navigation_trace MEDIA NEW_OUTPUT_DIR grid-paused|4k-paused|4k-playing|stress geometry|image\n", stderr);
        return 2;
    }
    try {
        run(args[1], QDir(args[2]), args[3], args[4] == "image");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        return 1;
    }
    return 0;
}
