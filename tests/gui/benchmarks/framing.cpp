#include "app/sessioncontroller.h"
#include "app/uilanguage.h"
#include "ui/actions/playeractions.h"
#include "video/videowidget.h"
#include "framingmetrics.h"
#include "stalltrace.h"

// Compile the same trace on the pre-navigator baseline.
#if __has_include("ui/controls/navigationpreview.h")
#include "navigationprobe.h"
#endif

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QProcess>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWheelEvent>
#include <clocale>
#include <cstdio>
#include <memory>

// Disabled in the paired latency runs. Sampling mpv counters for every input
// and waking the event loop for a heartbeat are deliberately diagnostic only.
class FramingProbe
{
public:
    FramingProbe(VideoWidget &video, const QElapsedTimer &clock, Player &player)
        : video_(video), clock_(clock), player_(player)
    {
        video_.renderTrace_ = [this](const char *name) { mark(name); };
        heartbeat_.setTimerType(Qt::PreciseTimer);
        QObject::connect(&heartbeat_, &QTimer::timeout, &heartbeat_, [this] { tick(); });
        heartbeat_.start(4);
    }

    ~FramingProbe() { video_.renderTrace_ = {}; }

    static void watch(VideoWidget &video, StallTrace &log)
    {
        video.renderTrace_ = [&log](const char *stage) { log.render(stage); };
        QObject::connect(&log, &QObject::destroyed, &video, [&video] { video.renderTrace_ = {}; });
    }

    void mark(const char *name) { events_.append(QJsonArray{us(), name}); }

    qint64 input(const char *action, qint64 planned)
    {
        QJsonObject row{{"action", action}, {"plannedUs", planned}};
        for (const auto *property : {"frame-drop-count", "decoder-frame-drop-count"}) {
            int64_t count;
            if (mpv_get_property(player_.handle(), property, MPV_FORMAT_INT64, &count) >= 0)
                row[property] = qint64(count);
        }
        const auto now = us();
        row["dispatchedUs"] = now;
        schedule_.append(row);
        return now;
    }

    QJsonObject finish()
    {
        heartbeat_.stop();
        tick();
        return {{"events", events_}, {"schedule", schedule_}, {"heartbeatUs", beats_}};
    }

private:
    qint64 us() const { return clock_.nsecsElapsed() / 1000; }
    void tick() { beats_.append(us()); }

    VideoWidget &video_;
    const QElapsedTimer &clock_;
    Player &player_;
    QTimer heartbeat_;
    QJsonArray events_, schedule_, beats_;
};

namespace {

using namespace FramingMetrics;

// Measure delivery through the real QWidget paint handlers, including painter
// teardown. Only the preview study suppresses paint or disconnects the overlay.
class PreviewApplication final : public OverlayApplication
{
public:
    using OverlayApplication::OverlayApplication;
    QWidget *video = nullptr;
    QWidget *outline = nullptr;
    bool skipOutline = false;
    qint64 outlineNs = 0, videoNs = 0;
    int paints = 0;

    bool notify(QObject *receiver, QEvent *event) override
    {
        if (event->type() != QEvent::Paint || (receiver != video && receiver != outline))
            return OverlayApplication::notify(receiver, event);
        const bool overlay = receiver == outline;
        if (overlay) ++paints;
        QElapsedTimer clock;
        clock.start();
        const bool handled = (overlay && skipOutline) || QApplication::notify(receiver, event);
        (overlay ? outlineNs : videoNs) += clock.nsecsElapsed();
        return handled;
    }
};

class OutlinePaints final : public QObject
{
public:
    OutlinePaints(const QElapsedTimer &timer, StallTrace *log) : timer_(timer), log_(log) {}
    QJsonArray times;

private:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint) {
            times.append(timer_.nsecsElapsed() / 1000);
            if (log_) log_->mark("outline");
        }
        return false;
    }
    const QElapsedTimer &timer_;
    StallTrace *log_;
};

// Observe the view at paint time. An unrelated swap of the window or another
// movie frame with the same crop must not count as an interaction response.
class Trace final : public QObject
{
public:
    explicit Trace(VideoWidget &video, Player *diagnostics = nullptr, StallTrace *log = nullptr)
        : video_(video), painted_(video.framing()), shown_(painted_), log_(log)
    {
        inputs_.reserve(128);
        changes_.reserve(256);
        if (log_) timer_ = log_->clock();
        else timer_.start();
        if (diagnostics) probe_ = std::make_unique<FramingProbe>(video_, timer_, *diagnostics);
        video.installEventFilter(this);
        connect(&video, &QOpenGLWidget::aboutToCompose, this, [this] {
            if (probe_) probe_->mark("compose");
            if (painted_ != shown_) composingUs_ = us();
        });
        connect(&video, &QOpenGLWidget::frameSwapped, this, [this] {
            if (probe_) probe_->mark("swap");
            if (shown_ == painted_) return;
            shown_ = painted_;
            changes_.append({us(), shown_, paintUs_, composingUs_});
            if (log_) log_->mark("target", qRound(shown_.scale * 1e6));
        });
    }

    QJsonObject selectDetail(bool recording)
    {
        auto *window = video_.window();
        auto *select = window->findChild<QAction *>("view.zoomToSelection");
        auto *undo = window->findChild<QAction *>("view.undoSelection");
        auto *outline = window->findChild<QWidget *>("viewOutline");
        require(select && undo && outline && select->isEnabled(), "selection unavailable");
        const auto fit = shown_;
        QSignalSpy views(&video_, &VideoWidget::viewChanged);
        OutlinePaints paints(timer_, log_);
        outline->installEventFilter(&paints);
        select->trigger();
        require(select->isChecked(), "selection did not arm");
        const QPoint start(video_.width() * 3 / 10, video_.height() / 4);
        const QPoint distance(video_.width() / 3, video_.height() / 3);
        mouse(QEvent::MouseButtonPress, start);
        const auto moveStart = us();
        for (int i = 1; i <= 36; ++i) {
            mouse(QEvent::MouseMove, start + distance * (double(i) / 36), moveStart + (i - 1) * 16000);
            dispatchFor(16);
        }
        if (recording) dispatchFor(450);
        outline->removeEventFilter(&paints);
        require(outline->isVisible() && !paints.times.isEmpty() && views.isEmpty() && changes_.isEmpty(),
                "expected an outline without a framing change");
        const auto during = views.size();
        mouse(QEvent::MouseButtonRelease, start + distance);
        waitForView();
        const auto crop = shown_;
        require(crop.scale > 1 && views.size() == 1 && changes_.size() == 1
                && undo->isEnabled() && !outline->isVisible(), "expected one committed crop");
        const auto committed = views.size() - during;
        if (recording) dispatchFor(800);
        if (log_) log_->input("preview", us());
        require(video_.beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey), "preview unavailable");
        if (log_) log_->mark("returned");
        waitForView();
        require(shown_ == fit && outline->isVisible(), "preview did not show the original extent");
        dispatchFor(recording ? 950 : 100);
        if (log_) log_->input("restore", us());
        video_.endFullViewPreview(VideoWidget::FullViewInput::ViewingKey);
        if (log_) log_->mark("returned");
        waitForView();
        require(shown_ == crop && !outline->isVisible(), "preview did not restore the selected crop");
        if (recording) dispatchFor(700);
        const auto undoAt = us();
        if (log_) log_->input("undo", undoAt);
        undo->trigger();
        if (log_) log_->mark("returned");
        waitForView();
        require(shown_ == fit && !undo->isEnabled() && changes_.size() == 4 && views.size() == 4,
                "undo did not restore the initial view exactly once");
        QJsonArray inputs, swaps;
        for (const auto &i : inputs_) inputs.append(QJsonArray{i.us, i.action, i.pos.x(), i.pos.y()});
        for (const auto &c : changes_) swaps.append(c.us);
        return {{"inputs", inputs}, {"paintTimesUs", paints.times}, {"swapTimesUs", swaps}, {"undoAtUs", undoAt},
                {"dragChanges", during}, {"releaseChanges", committed},
                {"firstOutlinePaintUs", paints.times.first().toInteger() - inputs_[1].us},
                {"releaseToSwapUs", changes_.first().us - inputs_.last().us},
                {"undoToSwapUs", changes_.last().us - undoAt}};
    }

    QJsonObject previews(PreviewApplication &app, const QString &mode, const QDir &out)
    {
        auto *outline = video_.window()->findChild<QWidget *>("viewOutline");
        require(outline && !outline->isVisible(), "unexpected initial outline");
        if (mode == "hidden") QObject::disconnect(&video_, nullptr, outline, nullptr);
        app.skipOutline = mode == "skip";
        video_.restoreView(8, {.39, .58});
        waitForView();
        const auto crop = shown_;
        const auto before = video_.grabFramebuffer();
        require(!before.isNull() && before.save(out.filePath("before.png")), "cannot save initial crop");
        app.video = &video_;
        app.outline = outline;
        const auto phase = [&](bool entering) {
            app.videoNs = app.outlineNs = app.paints = 0;
            const auto start = us();
            if (entering) require(video_.beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey), "cannot preview");
            else video_.cancelFullViewPreview();
            const auto returned = us();
            waitForView();
            const auto &change = changes_.last();
            require(change.paint >= start && change.us >= change.paint, "missing target paint");
            require(entering ? shown_.scale == 1 : shown_ == crop, "wrong preview state");
            require((app.paints > 0) == (entering && mode != "hidden"), "unexpected overlay activity");
            QJsonObject row{{"returnedUs", returned - start}, {"paintUs", change.paint - start},
                            {"swapUs", change.us - start}, {"outlinePaints", app.paints},
                            {"outlineUs", app.outlineNs / 1000.0}, {"videoUs", app.videoNs / 1000.0}};
            if (change.compose >= change.paint) {
                row["paintToComposeUs"] = change.compose - change.paint;
                row["composeToSwapUs"] = change.us - change.compose;
            }
            return row;
        };
        QJsonArray rounds;
        for (int i = 0; i <= 10; ++i) {
            const auto enter = phase(true);
            dispatchFor(200);
            const auto release = phase(false);
            rounds.append(QJsonObject{{"enter", enter}, {"release", release}});
            dispatchFor(100);
        }
        app.video = app.outline = nullptr;
        const auto after = video_.grabFramebuffer();
        require(before == after && after.save(out.filePath("after.png")), "restored pixels differ");
        return {{"previewMode", mode}, {"rounds", rounds}, {"restored", true}};
    }

    QJsonObject measure()
    {
        const auto center = video_.rect().center();
        constexpr int wheelCount = 8;
        qint64 firstReturned = 0;
        const auto wheelStart = us();
        for (int i = 0; i < wheelCount; ++i) {
            QWheelEvent wheel(center, video_.mapToGlobal(center), {}, {0, 240}, Qt::NoButton,
                              Qt::NoModifier, Qt::NoScrollPhase, false);
            input("wheel", center, wheelStart + i * 25000);
            QApplication::sendEvent(&video_, &wheel);
            if (i == 0) firstReturned = us();
            if (probe_) probe_->mark("returned");
            if (log_) log_->mark("returned");
            dispatchFor(25);
        }
        require(QTest::qWaitFor([&] { return shown_.scale == 8; }), "zoom did not reach 8x");
        const auto zoomEnd = changes_.last().us;

        // Approach the edge from a fixed distance so all mouse positions stay in the window.
        video_.panBy({10. * video_.width(), 0});
        video_.panBy({-.39 * video_.width(), 0});
        waitForView();
        const int firstDrag = changes_.size();
        const QPoint start(video_.width() / 4, center.y());
        mouse(QEvent::MouseButtonPress, start);
        const auto dragStart = us();
        for (int i = 1; i <= 80; ++i) {
            const int offset = (i <= 40 ? i : 80 - i) * video_.width() / 100;
            mouse(QEvent::MouseMove, start + QPoint(offset, 0), dragStart + (i - 1) * 16000);
            dispatchFor(16);
        }
        mouse(QEvent::MouseButtonRelease, start, dragStart + 80 * 16000);
        waitForView();
        const int endDrag = changes_.size();
        require(endDrag - firstDrag >= 2, "insufficient drag samples");
        const auto crop = shown_;
        input("preview", {}, us());
        require(video_.beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey), "preview unavailable");
        const auto previewReturned = us();
        if (probe_) probe_->mark("returned");
        if (log_) log_->mark("returned");
        waitForView();
        const auto restoreAt = us() + 200000;
        QTest::qWait(200);
        input("restore", {}, restoreAt);
        video_.endFullViewPreview(VideoWidget::FullViewInput::ViewingKey);
        const auto restoreReturned = us();
        if (probe_) probe_->mark("returned");
        if (log_) log_->mark("returned");
        waitForView();
        require(shown_ == crop && changes_.size() == endDrag + 2, "preview changed the crop");

        // All offsets are from the same input. A callback can request or even
        // trigger a paint before returning, so keep its timing independent.
        const auto stages = [](qint64 input, qint64 returned, const Change &change) {
            QJsonObject times{{"returned", returned - input}, {"paint", change.paint - input},
                              {"swap", change.us - input}};
            if (change.compose >= change.paint) times["compose"] = change.compose - input;
            return times;
        };
        const QJsonObject timing{
            {"first", stages(inputs_.first().us, firstReturned, changes_.first())},
            {"preview", stages(inputs_.at(inputs_.size() - 2).us, previewReturned, changes_.at(endDrag))},
            {"restore", stages(inputs_.last().us, restoreReturned, changes_.last())}};

        QJsonArray inputs, changes, intervals;
        for (const auto &i : inputs_) inputs.append(QJsonArray{i.us, i.action, i.pos.x(), i.pos.y()});
        for (const auto &c : changes_) {
            const auto &p = c.view.picture;
            changes.append(QJsonArray{c.us, c.view.scale, p.x(), p.y(), p.width(), p.height()});
        }
        for (int i = firstDrag + 1; i < endDrag; ++i)
            intervals.append(changes_[i].us - changes_[i - 1].us);
        QJsonObject result{{"inputs", inputs}, {"changes", changes}, {"dragIntervalsUs", intervals},
                {"stagesUs", timing}, {"firstZoomUs", changes_.first().us - inputs_.first().us},
                {"settledZoomUs", zoomEnd - inputs_[wheelCount - 1].us}};
        if (probe_) result["diagnostics"] = probe_->finish();
        return result;
    }

private:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint) {
            if (probe_) probe_->mark("paint");
            const auto view = video_.framing();
            if (view != painted_) {
                paintUs_ = us();
                composingUs_ = -1;
                painted_ = view;
            }
        }
        return false;
    }

    qint64 us() const { return timer_.nsecsElapsed() / 1000; }
    static void dispatchFor(int ms)
    {
        // Keep dispatching paints and animation timers between input samples.
        QEventLoop loop;
        QTimer::singleShot(ms, Qt::PreciseTimer, &loop, &QEventLoop::quit);
        loop.exec();
    }

    void waitForView()
    {
        require(QTest::qWaitFor([&] { return shown_ == video_.framing(); }), "view swap timed out");
    }

    void input(const char *action, QPoint pos, qint64 planned)
    {
        if (log_) log_->input(action, planned);
        const auto time = probe_ ? probe_->input(action, planned) : us();
        inputs_.append({time, action, pos});
    }

    void mouse(QEvent::Type type, QPoint pos, qint64 planned = -1)
    {
        const bool move = type == QEvent::MouseMove;
        const bool release = type == QEvent::MouseButtonRelease;
        QMouseEvent event(type, pos, video_.mapToGlobal(pos), move ? Qt::NoButton : Qt::LeftButton,
                          release ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        input(move ? "move" : release ? "release" : "press", pos, planned < 0 ? us() : planned);
        QApplication::sendEvent(&video_, &event);
        if (probe_) probe_->mark("returned");
        if (log_) log_->mark("returned");
    }

    struct Input { qint64 us; const char *action; QPoint pos; };
    struct Change { qint64 us; VideoWidget::Framing view; qint64 paint, compose; };
    VideoWidget &video_;
    VideoWidget::Framing painted_, shown_;
    qint64 paintUs_ = 0, composingUs_ = -1;
    QElapsedTimer timer_;
    std::unique_ptr<FramingProbe> probe_;
    StallTrace *log_ = nullptr;
    QList<Input> inputs_;
    QList<Change> changes_;
};

// Use Qt's own widget composition in a separate diagnostic run. Do not
// capture a screen rectangle, which could include another application's pixels.
class WindowRecording
{
public:
    explicit WindowRecording(QWidget &window) : window_(window)
    {
        require(frames_.isValid(), "cannot create temporary frame directory");
        timer_.setTimerType(Qt::PreciseTimer);
        QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
            const auto time = clock_.elapsed();
            const auto name = QString::number(times_.size()) + ".jpg";
            if (!window_.grab().save(frames_.filePath(name), "JPG", 97)) {
                timer_.stop();
                return;
            }
            times_.append(time);
        });
        clock_.start();
        timer_.start(25);
    }

    QJsonArray finish(const QDir &out)
    {
        require(timer_.isActive() && times_.size() > 10, "could not record Qt window frames");
        timer_.stop();
        QByteArray list("ffconcat version 1.0\n");
        for (qsizetype i = 0; i < times_.size(); ++i) {
            list += "file " + QByteArray::number(i) + ".jpg\noption framerate 1000\n";
            if (i + 1 < times_.size()) {
                const auto ms = times_[i + 1].toInteger() - times_[i].toInteger();
                list += "duration " + QByteArray::number(ms / 1000., 'f', 3) + "\n";
            }
        }
        QFile file(frames_.filePath("frames.txt"));
        require(file.open(QFile::WriteOnly) && file.write(list) == list.size() && file.flush(),
                "cannot save window frame timestamps");
        file.close();
        QProcess encoder;
        encoder.setProcessChannelMode(QProcess::ForwardedChannels);
        encoder.setWorkingDirectory(frames_.path());
        encoder.start("ffmpeg", {"-hide_banner", "-nostdin", "-loglevel", "error", "-f", "concat",
            "-safe", "0", "-i", "frames.txt", "-vf", "scale=1280:-2,format=yuv420p", "-an",
            "-c:v", "libx264", "-preset", "veryfast", "-crf", "15", "-fps_mode", "vfr",
            "-movflags", "+faststart", out.absoluteFilePath("window.mp4")});
        require(encoder.waitForFinished(30000) && encoder.exitStatus() == QProcess::NormalExit
                && encoder.exitCode() == 0, "FFmpeg could not encode the recording");
        return times_;
    }

private:
    QWidget &window_;
    QTemporaryDir frames_;
    QJsonArray times_;
    QElapsedTimer clock_;
    QTimer timer_;
};

void run(const QDir &fixtures, const QDir &out, bool playing, bool controls, bool selection, bool record, bool diagnostics, const QString &preview)
{
    require(!out.exists() && out.mkpath("."), "use a new output directory");
    SettingsStore settings(out.filePath("config"));
    HistoryStore history(out.filePath("data"));
    Player player;
    require(player.initialize(), "libmpv initialization failed");
    MainWindow window(player);
    SessionController session(player, window, settings, history, settings.load(), UiLanguage::SimplifiedChinese);
    auto &video = window.sessionUi().video;
    player.setMuted(true);
    window.resize(960, 640);
    window.show();
    require(QTest::qWaitFor([&] { return video.rendererReady(); }, 8000), "OpenGL renderer unavailable");
    const QString media = playing ? "motion-4k.mp4" : "grid.mp4";
    window.ingestPaths({fixtures.filePath(media)}, true);
    require(QTest::qWaitFor([&] {
        return player.videoTransformReady() && video.canCaptureTransform(player.videoTransformVersion())
            && player.position() > 0;
    }, 15000), "video did not start");
    if (!playing) player.setPaused(true);
    if (controls) {
        window.sessionUi().actions.get(PlayerActions::ControlWindowToggle)->trigger();
        auto *tabs = window.findChild<QTabWidget *>("controlTabs");
        require(tabs && tabs->isVisible(), "F7 window did not open");
        tabs->setCurrentIndex(1);
    }
    window.activateWindow();
    video.setFocus();
    QTest::qWait(500);
    require(player.paused() == !playing && video.zoomScale() == 1, "wrong starting view or playback state");

    QJsonObject result = environment(player, video);
    result["media"] = media;
    result["controls"] = controls;
    result["paused"] = player.paused();
    std::unique_ptr<WindowRecording> recorder;
    if (record) {
        recorder = std::make_unique<WindowRecording>(window);
        QTest::qWait(600);
    }
    result["recorded"] = record;
    result["selection"] = selection;
    const auto plan = StallTrace::plan();
    require(plan.isEmpty() || (preview.isEmpty() && !record && !diagnostics), "separate timing modes required");
    auto log = StallTrace::open(out, plan, player, video);
    if (log) {
        static_cast<PreviewApplication *>(qApp)->observeOverlays(window, log.get());
        FramingProbe::watch(video, *log);
    }
    if (!plan.isEmpty()) {
        result["plan"] = plan;
        QTest::qWait(2050);
        result["firstBegin"] = StallTrace::boundary(player, log.get());
        if (log) log->mark("first");
    }
    result["before"] = resources(player);
    result["startPosition"] = player.position();
    if (!preview.isEmpty())
        result["trace"] = Trace(video).previews(*static_cast<PreviewApplication *>(qApp), preview, out);
    else
        result["trace"] = selection ? Trace(video, nullptr, log.get()).selectDetail(record)
                                    : Trace(video, diagnostics ? &player : nullptr, log.get()).measure();
    result["endPosition"] = player.position();
    result["after"] = resources(player);
    if (log) log->mark("visitEnd");
    if (!plan.isEmpty()) result["firstEnd"] = StallTrace::boundary(player, log.get());
#if __has_include("ui/controls/navigationpreview.h")
    auto *pad = window.findChild<FramingPad *>("controlPanPad");
    require(pad && pad->isVisible() == controls, "unexpected picture page visibility");
    NavigationProbe probe(*pad);
    result["navigation"] = probe.counters();
    result["picturePage"] = controls;
    const auto expected = quint64(controls && !playing);
    require(probe.requests() == expected && probe.reads() == expected && probe.published() == expected
        && !pad->preview().isNull() == bool(expected) && probe.accountedFor() && probe.players() == 1,
        "expected one shared thumbnail only for a paused, visible picture page");
#endif
    if (diagnostics || !plan.isEmpty()) {
        video.resetView();
        QTest::qWait(350);
        result["repeatBefore"] = resources(player);
        result["repeatStartPosition"] = player.position();
        if (!plan.isEmpty()) result["repeatBegin"] = StallTrace::boundary(player, log.get());
        if (log) log->mark("repeat");
        result["repeat"] = selection ? Trace(video, nullptr, log.get()).selectDetail(false)
                                     : Trace(video, diagnostics ? &player : nullptr, log.get()).measure();
        result["repeatAfter"] = resources(player);
        result["repeatEndPosition"] = player.position();
        if (!plan.isEmpty()) {
            if (log) log->mark("visitEnd");
            result["repeatEnd"] = StallTrace::boundary(player, log.get());
            QTest::qWait(2050);
        }
        if (log) {
            log->finish();
            log.reset();
        }
    }
    if (record) {
        // Leave a clean frame after the zoom notice from selection undo has faded.
        QTest::qWait(selection ? 1550 : 750);
        result["windowFrameTimesMs"] = recorder->finish(out);
    }
    require(player.state() == Player::State::Loaded && player.paused() == !playing
            && (playing ? player.position() > result["startPosition"].toDouble()
                        : player.position() == result["startPosition"].toDouble()), "playback state changed");
    QFile file(out.filePath("results.json"));
    const auto data = QJsonDocument(result).toJson();
    require(file.open(QFile::WriteOnly | QFile::NewOnly) && file.write(data) == data.size() && file.flush(),
            "cannot write results");
    window.close();
    player.shutdown();
}

} // namespace

int main(int argc, char **argv)
{
    PreviewApplication app(argc, argv);
    SettingsStore::setApplicationIdentity();
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    std::setlocale(LC_NUMERIC, "C");
    const auto args = app.arguments();
    const auto options = args.mid(5);
    const bool selection = options.contains("--selection"), record = options.contains("--record");
    const bool diagnostics = options.contains("--diagnostics");
    QString preview;
    for (const auto &mode : {QString("outline"), QString("skip"), QString("hidden")})
        if (options.contains("--preview-" + mode)) preview = mode;
    if (args.size() < 5 || (args[3] != "grid" && args[3] != "4k") || (args[4] != "hidden" && args[4] != "open")
        || (!preview.isEmpty() && (args[3] != "grid" || selection || record || diagnostics))
        || (diagnostics && (record || selection))
        || options.size() != int(selection) + int(record) + int(diagnostics) + int(!preview.isEmpty())) {
        std::fputs("Usage: zopana_framing_trace FIXTURES NEW_OUTPUT_DIR grid|4k hidden|open [--selection] [--record] | [--diagnostics] | [--preview-outline|--preview-skip|--preview-hidden]\n", stderr);
        return 2;
    }
    try {
        run(QDir(args[1]), QDir(args[2]), args[3] == "4k", args[4] == "open", selection, record, diagnostics, preview);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        return 1;
    }
}
