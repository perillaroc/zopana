#include "app/sessioncontroller.h"
#include "app/uilanguage.h"
#include "capture/captureservice.h"
#include "ui/actions/playeractions.h"
#include "ui/window/referenceoverlay.h"
#include "framingmetrics.h"
#include "stalltrace.h"
#include "navigationprobe.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QMutex>
#include <QOpenGLFramebufferObject>
#include <QTest>
#include <clocale>
#include <cstdio>
#include <utility>

class ComparisonProbe
{
public:
    static void watch(CaptureService &captures, ReferenceOverlay &overlay, std::function<void(const char *)> trace)
    {
        captures.trace_ = trace;
        overlay.trace_ = trace;
    }
};

class VideoBufferProbe
{
public:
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

namespace {
using namespace FramingMetrics;
using Id = PlayerActions::Id;

void dispatchFor(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, Qt::PreciseTimer, &loop, &QEventLoop::quit);
    loop.exec();
}

// A single monotonic timeline includes the encoder thread and the GUI thread.
struct Timeline {
    QMutex mutex;
    QElapsedTimer clock;
    QJsonArray events;

    Timeline() { clock.start(); }
    qint64 us() const { return clock.nsecsElapsed() / 1000; }

    void mark(const QString &tag, int column = -1, qint64 plan = -1)
    {
        QMutexLocker lock(&mutex);
        QJsonArray row{us(), tag};
        if (column >= 0) row.append(column);
        if (plan >= 0) row.append(plan);
        events.append(row);
    }
};

class Trace final : public QObject
{
public:
    Trace(MainWindow &window, Player &player, StallTrace *stalls = nullptr)
        : player_(player), video_(window.sessionUi().video), actions_(window.sessionUi().actions),
          captures_(*window.findChild<CaptureService *>()), overlay_(*window.findChild<ReferenceOverlay *>()),
          divider_(*window.findChild<QWidget *>("comparisonDivider")),
          navigation_(*window.findChild<FramingPad *>("controlPanPad")), start_(video_.framing()),
          windowSize_(window.size()), painted_(start_), shown_(start_)
    {
        const auto record = [log = log_](const char *tag) { log->mark(QString::fromLatin1(tag)); };
        ComparisonProbe::watch(captures_, overlay_, record);
        stalls_ = stalls;
        if (stalls_) log_->clock = stalls_->clock();
        VideoBufferProbe::watch(video_, [this, record](const char *stage) {
            if (stalls_) stalls_->render(stage);
            record(stage);
        });
        video_.installEventFilter(this);
        connect(&video_, &VideoWidget::aboutToCompose, this, [this] { log_->mark("compose"); });
        connect(&video_, &VideoWidget::frameSwapped, this, [this] {
            log_->mark("swap");
            if (shown_ != painted_) {
                shown_ = painted_;
                log_->mark("viewSwap");
                if (stalls_) stalls_->mark("target");
            }
        });
        connect(&overlay_, &ReferenceOverlay::painted, this, [this](int column) {
            log_->mark(column < 0 ? "wholePaint" : "splitPaint", column);
            paintedColumn_ = column;
            if (stalls_) stalls_->mark(column < 0 ? "wholePaint" : "column", column);
        });
        connect(&player_, &Player::requestSubmitted, this, [this](quint64, quint64, quint64, const QString &op) {
            log_->mark("command " + op);
        });
        connect(actions_.get(Id::CompareFrames), &QAction::changed, this, [this] {
            if (awaitStep_ && captures_.canCompare() && player_.position() > 1) {
                awaitStep_ = false;
                log_->mark("stepReady");
            }
        });
        connect(&captures_, &CaptureService::saved, this, [this](const QString &path, bool worker) {
            log_->mark("saved");
            if (worker && QFileInfo(path).size() > 0) saved_ = path;
        });
        heartbeat_.setTimerType(Qt::PreciseTimer);
        connect(&heartbeat_, &QTimer::timeout, this, [this] { log_->mark("tick"); });
        heartbeat_.start(4);
    }

    ~Trace()
    {
        ComparisonProbe::watch(captures_, overlay_, {});
        VideoBufferProbe::watch(video_, {});
    }

    QJsonObject measure(bool save)
    {
        const auto stamp = player_.playbackIdentity();
        QJsonObject states;
        states["before"] = state();
        actual("fit", start_.displaySize);
        video_.restoreView(2, {.6, .5});
        waitForView();
        actual("offset", start_.displaySize);
        require(player_.position() == 1 && !captures_.hasReference(), "unexpected initial reference or time");
        trigger(Id::PinReferenceFrame, "pin");
        require(captures_.hasReference() && captures_.canCompare(), "could not pin frame A");
        const auto a = video_.bufferRevision();
        awaitStep_ = true;
        trigger(Id::FrameForward, "step");
        require(QTest::qWaitFor([&] { return !awaitStep_; }, 8000) && video_.bufferRevision() > a, "no ready frame B");
        dispatchFor(180);
        const auto b = player_.position();
        states["stepped"] = state();
        trigger(Id::ToggleReferenceFrame, "whole");
        waitForColumn(-1);
        trigger(Id::ToggleReferenceFrame, "live");
        dispatchFor(150);
        const int width = start_.viewportPixels.width();
        trigger(Id::CompareFrames, "split");
        waitForColumn((width + 1) / 2);
        require(captures_.comparing() && divider_.isVisible() && captures_.shownReference()->position == 1,
                "wrong reference image or divider");
        dispatchFor(200);
        states["ready"] = state();
        log_->mark("idle");
        dispatchFor(1000);
        states["idle"] = state();
        log_->mark("drag");
        send(QEvent::MouseButtonPress, .5);
        const auto begin = log_->us();
        for (int i = 1; i <= 80; ++i) {
            const double x = (50 + qMin(i, 80 - i)) / 100.;
            const int target = qRound(x * width);
            if (stalls_) stalls_->input("move", begin + (i - 1) * 16000, target);
            log_->mark("move", target, begin + (i - 1) * 16000);
            send(QEvent::MouseMove, x);
            log_->mark("returned", captures_.comparisonColumn());
            if (stalls_) stalls_->mark("returned");
            require(captures_.comparisonColumn() == target, "incorrect divider position");
            dispatchFor(16);
        }
        waitForColumn((width + 1) / 2);
        send(QEvent::MouseButtonRelease, .5);
        log_->mark("released");
        states["drag"] = state();
        send(QEvent::MouseButtonPress, .5);
        for (double x : {0., 1., 0., .5}) {
            if (stalls_) stalls_->input("edge", log_->us(), qRound(width * x));
            log_->mark("edge", qRound(width * x));
            send(QEvent::MouseMove, x);
            if (stalls_) stalls_->mark("returned");
            waitForColumn(qRound(width * x));
        }
        send(QEvent::MouseButtonRelease, .5);
        log_->mark("edgesDone");
        require(captures_.comparing() && player_.position() == b && player_.paused() && video_.framing() == start_,
                "playback or framing changed during drag");
        if (save) {
            trigger(Id::CaptureViewport, "save");
            require(QTest::qWaitFor([&] { return !saved_.isEmpty(); }, 10000), "worker did not publish PNG");
            log_->mark("copyImage");
            const auto image = captures_.viewportImage();
            log_->mark("copyReady");
            require(!image.isNull() && image.convertToFormat(QImage::Format_ARGB32)
                == QImage(saved_).convertToFormat(QImage::Format_ARGB32), "copy and PNG disagree");
        }
        trigger(Id::ClearReferenceFrame, "clear");
        dispatchFor(150);
        states["closed"] = state();
        require(!captures_.hasReference() && overlay_.pixmap().isNull() && !divider_.isVisible()
            && !QWidget::mouseGrabber() && captures_.findChildren<QFutureWatcherBase *>().isEmpty(), "incomplete clear");
        VideoBufferProbe::allocate(video_, true);
        require(QTest::qWaitFor([&] { return video_.renderedBufferSize() == start_.displaySize / 2; }),
                "cannot render reduced texture");
        actual("half", start_.displaySize / 2);
        VideoBufferProbe::allocate(video_, false);
        require(QTest::qWaitFor([&] { return video_.renderedBufferSize() == start_.displaySize; }),
                "cannot restore full texture");
        require(!navigation_.requests() && !navigation_.reads() && !navigation_.pending() && navigation_.players() == 1
            && stamp == player_.playbackIdentity() && player_.paused() && player_.position() == b,
            "unexpected navigation, player count or media change");
        heartbeat_.stop();
        return {{"states", states}, {"views", views_}, {"events", log_->events}, {"export", save}};
    }

private:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint) painted_ = video_.framing();
        return false;
    }

    void trigger(Id id, const QString &tag)
    {
        auto *action = actions_.get(id);
        require(action->isEnabled(), "command unavailable");
        if (stalls_) stalls_->input(tag.toLatin1().constData(), log_->us());
        log_->mark(tag);
        action->trigger();
        if (stalls_) stalls_->mark("returned");
        log_->mark(tag + "Returned");
    }

    void waitForView()
    {
        require(QTest::qWaitFor([&] { return shown_ == video_.framing(); }), "target view did not swap");
    }

    void waitForColumn(int column)
    {
        require(QTest::qWaitFor([&] { return paintedColumn_ == column; }), "target column did not paint");
    }

    void actual(const QString &tag, QSize expected)
    {
        const auto before = video_.framing();
        const auto focus = video_.viewFocus();
        trigger(Id::ActualPixels, tag);
        const auto target = video_.framing();
        require(target.picture.size() == expected && video_.renderedBufferSize() == expected
            && target.viewportPixels == start_.viewportPixels && video_.window()->size() == windowSize_
            && (video_.viewFocus() - focus).manhattanLength() < 1e-6, "wrong actual size, focus or window");
        waitForView();
        trigger(Id::ActualPixels, tag + "Again");
        require(target == video_.framing(), "repeat changed the view");
        trigger(Id::ResetView, tag + "Reset");
        waitForView();
        require(video_.framing() == start_, "reset did not restore fitted geometry");
        views_[tag] = QJsonObject{{"changed", before != target}, {"resetChanged", target != start_},
            {"scale", target.scale}, {"width", expected.width()}, {"height", expected.height()},
            {"focusX", focus.x()}, {"focusY", focus.y()}};
    }

    void send(QEvent::Type type, double fraction)
    {
        const QPointF point(fraction * video_.width() - divider_.x(), video_.height() / 2.);
        QMouseEvent event(type, point, divider_.mapToGlobal(point),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&divider_, &event);
    }

    QJsonObject state() const
    {
        auto row = resources(player_);
        row["position"] = player_.position();
        row["revision"] = qint64(video_.bufferRevision());
        row["navigation"] = navigation_.counters();
        row["references"] = int(captures_.hasReference());
        row["overlays"] = int(!overlay_.pixmap().isNull());
        row["pending"] = captures_.findChildren<QFutureWatcherBase *>().size();
        row["column"] = captures_.comparing() ? captures_.comparisonColumn() : -1;
        row["timeUs"] = log_->us();
        return row;
    }

    Player &player_;
    VideoWidget &video_;
    PlayerActions &actions_;
    CaptureService &captures_;
    ReferenceOverlay &overlay_;
    QWidget &divider_;
    NavigationProbe navigation_;
    VideoWidget::Framing start_;
    QSize windowSize_;
    VideoWidget::Framing painted_, shown_;
    std::shared_ptr<Timeline> log_ = std::make_shared<Timeline>();
    int paintedColumn_ = -2;
    bool awaitStep_ = false;
    StallTrace *stalls_ = nullptr;
    QTimer heartbeat_;
    QJsonObject views_;
    QString saved_;
};

void run(const QString &path, const QDir &out)
{
    require(!out.exists() && out.mkpath("."), "use a fresh output directory");
    SettingsStore settings(out.filePath("config"));
    HistoryStore history(out.filePath("data"));
    Player player;
    require(player.initialize(), "libmpv unavailable");
    MainWindow window(player);
    SessionController session(player, window, settings, history, settings.load(), UiLanguage::SimplifiedChinese);
    auto &video = window.sessionUi().video;
    window.findChild<CaptureService *>()->setDirectory(out.filePath("images"));
    player.setMuted(true);
    window.resize(960, 640);
    window.show();
    require(QTest::qWaitFor([&] { return video.rendererReady(); }, 8000), "renderer unavailable");
    window.ingestPaths({path}, true);
    require(QTest::qWaitFor([&] {
        return player.videoTransformReady() && video.canCaptureTransform(player.videoTransformVersion())
            && player.position() > 0;
    }, 15000), "video did not start");
    player.setPaused(true);
    require(QTest::qWaitFor([&] { return player.paused() && player.canSetLoopPoint(); }), "pause unavailable");
    auto result = environment(player, video);
    result["media"] = QFileInfo(path).fileName();
    result["decoderThreadSetting"] = stringProperty(player, "vd-lavc-threads");
    result["displayWidth"] = video.framing().displaySize.width();
    result["displayHeight"] = video.framing().displaySize.height();
    require(result["hwdec"] == "no", "unexpected decoder");
    const auto plan = StallTrace::plan();
    auto log = StallTrace::open(out, plan, player, video);
    static_cast<OverlayApplication *>(qApp)->observeOverlays(window, log.get());
    if (!plan.isEmpty()) {
        result["plan"] = plan;
        dispatchFor(2050);
    }
    for (const auto *visit : {"first", "repeat", "noExport"}) {
        player.seek(1);
        require(QTest::qWaitFor([&] { return !player.seekInProgress() && qAbs(player.position() - 1) < .0001; }),
                "cannot pause at common timestamp");
        dispatchFor(350);
        const bool control = QString::fromLatin1(visit) == "noExport";
        if (!plan.isEmpty()) result[QString::fromLatin1(visit) + "Begin"] = StallTrace::boundary(player, log.get());
        if (log) log->mark(visit);
        Trace trace(window, player, log.get());
        result[visit] = trace.measure(!control);
        if (log) log->mark("visitEnd");
        if (!plan.isEmpty()) result[QString::fromLatin1(visit) + "End"] = StallTrace::boundary(player, log.get());
    }
    if (!plan.isEmpty()) dispatchFor(2050);
    if (log) {
        log->finish();
        log.reset();
    }
    window.close();
    player.shutdown();
    QFile file(out.filePath("results.json"));
    const auto payload = QJsonDocument(result).toJson();
    require(file.open(QFile::WriteOnly | QFile::NewOnly) && file.write(payload) == payload.size() && file.flush(),
            "cannot save inspection timings");
}
}

int main(int argc, char **argv)
{
    OverlayApplication app(argc, argv);
    SettingsStore::setApplicationIdentity();
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    std::setlocale(LC_NUMERIC, "C");
    if (argc != 3) return 2;
    try {
        run(app.arguments()[1], QDir(app.arguments()[2]));
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        return 1;
    }
    return 0;
}
