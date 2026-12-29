#pragma once

#include "framingmetrics.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QJsonDocument>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <cstring>
#include <limits>
#include <memory>

// Opt-in, finite interaction trials only. A second process can sample the
// published prefix even if the GUI thread never returns. Nothing in the paint
// path allocates JSON, accesses mpv properties, or flushes a file.
class StallTrace final : public QObject
{
public:
    static QJsonObject boundary(Player &player, const StallTrace *log)
    {
        const auto id = player.playbackIdentity();
        auto data = FramingMetrics::resources(player);
        data["pid"] = qint64(GetCurrentProcessId());
        data["generation"] = qint64(id.generation);
        data["epoch"] = qint64(id.renderEpoch);
        data["item"] = qint64(id.itemId);
        data["entry"] = id.entry;
        data["paused"] = player.paused();
        data["position"] = player.position();
        for (const auto *name : {"speed", "container-fps"}) {
            double value;
            if (mpv_get_property(player.handle(), name, MPV_FORMAT_DOUBLE, &value) >= 0)
                data[name] = value;
        }
        if (log) data["us"] = log->us();
        return data;
    }

    static QJsonObject plan()
    {
        const auto name = qEnvironmentVariable("ZOPANA_STALL_PLAN");
        if (name.isEmpty()) return {};
        QFile file(name);
        FramingMetrics::require(file.open(QIODevice::ReadOnly), "missing stall plan");
        const auto plan = QJsonDocument::fromJson(file.readAll()).object();
        FramingMetrics::require(plan["record"].isBool(), "invalid stall plan");
        return plan;
    }

    static std::unique_ptr<StallTrace> open(const QDir &out, const QJsonObject &plan, Player &player,
                                            VideoWidget &video, QElapsedTimer clock = {})
    {
        if (!plan["record"].toBool()) return {};
        return std::make_unique<StallTrace>(out, plan, player, video, clock);
    }

    StallTrace(const QDir &out, const QJsonObject &plan, Player &player, VideoWidget &video, QElapsedTimer clock)
        : file_(out.filePath("progress.bin")), delay_(plan["inject"].toString().toLatin1()),
          phases_(plan["phases"].toBool())
    {
        using FramingMetrics::require;
        require(file_.open(QFile::NewOnly | QFile::ReadWrite) && file_.resize(sizeof(Buffer)), "cannot size event log");
        auto *bytes = file_.map(0, sizeof(Buffer));
        require(bytes != nullptr, "cannot map event log");
        buffer_ = new (bytes) Buffer{};
        clock_ = clock;
        if (!clock_.isValid()) clock_.start();
        mark("start");
        connect(&player, &Player::positionChanged, this, [this](double seconds) {
            mark("time", qRound(seconds * 1000));
        });
        connect(&player, &Player::mediaChanged, this, [this](Player::State state) {
            if (state == Player::State::Loaded) mark("loaded");
        });
        connect(&player, &Player::requestSubmitted, this, [this](quint64, quint64 generation, quint64, const QString &op) {
            if (op.startsWith("loadfile ")) mark("submit", int(generation));
        });
        // These siblings can trigger a composition with no new video frame.
        // Retain their visibility changes even when they have no paint event.
        osd_ = video.window()->findChild<QWidget *>("playerOsd");
        outline_ = video.window()->findChild<QWidget *>("viewOutline");
        if (osd_) osd_->installEventFilter(this);
        if (outline_) outline_->installEventFilter(this);
        video.installEventFilter(this);
        connect(&video, &VideoWidget::zoomChanged, this, [this](double scale) {
            mark("zoom", qRound(scale * 1e6));
        });
        connect(&video, &VideoWidget::viewChanged, this, [this] { mark("view"); });
        connect(&video, &QOpenGLWidget::aboutToCompose, this, [this] {
            mark("compose");
            inject("compose");
        });
        connect(&video, &QOpenGLWidget::frameSwapped, this, [this, &video] {
            mark("swap", revision(video));
        });
        heartbeat_.setTimerType(Qt::PreciseTimer);
        connect(&heartbeat_, &QTimer::timeout, this, [this] { mark("tick"); });
        heartbeat_.start(4);
    }

    ~StallTrace() override
    {
        heartbeat_.stop();
        file_.unmap(reinterpret_cast<uchar *>(buffer_));
    }

    bool phases() const { return phases_; }
    const QElapsedTimer &clock() const { return clock_; }
    qint64 us() const { return clock_.nsecsElapsed() / 1000; }

    void mark(const char *name, int value = -1, qint64 planned = -1)
    {
        if (count_ >= capacity || std::strlen(name) >= sizeof(Event::name)) {
            InterlockedIncrement(&buffer_->lost);
            return;
        }
        auto &event = buffer_->events[count_];
        event.us = us();
        event.planned = planned;
        event.input = serial_;
        event.value = value;
        std::memcpy(event.name, name, std::strlen(name) + 1);
        InterlockedExchange(&buffer_->count, ++count_);
    }

    void render(const char *stage)
    {
        if (!phases_ && QByteArrayView(stage).startsWith("nav")) return;
        mark(stage);
        if (QByteArrayView(stage) == "copyBegin") inject("copy");
        if (QByteArrayView(stage) == "navRead" && delay_ == "readback") {
            armed_ = true;
            inject("readback");
        }
    }

    void input(const char *name, qint64 planned, int target = -1)
    {
        if (QByteArrayView(name) == "move" && ++moves_ == 12) {
            armed_ = true;
            inject("dispatch");
        }
        ++serial_;
        mark(name, target, planned);
        inject("handler");
    }

    void finish()
    {
        heartbeat_.stop();
        mark("done");
        FramingMetrics::require(!buffer_->lost && (delay_.isEmpty() || injected_), "lost events or missing injection");
    }

private:
    // Older framing comparison builds have no counter. Their normal
    // measurements do not enable the detailed event recorder.
    template<class Video>
    static int revision(const Video &video)
    {
        if constexpr (requires { video.bufferRevision(); }) return int(video.bufferRevision());
        return -1;
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == osd_ || watched == outline_) {
            const bool notice = watched == osd_;
            switch (event->type()) {
            case QEvent::Show: mark(notice ? "osdShow" : "outlineShow"); break;
            case QEvent::Hide: mark(notice ? "osdHide" : "outlineHide"); break;
            case QEvent::Paint: mark(notice ? "osdPaint" : "outlinePaint"); break;
            default: break;
            }
        } else if (event->type() == QEvent::Paint) {
            inject("wait");
            mark("paint");
        }
        return false;
    }

    void inject(QByteArrayView site)
    {
        if (armed_ && !injected_ && delay_ == site) {
            injected_ = true;
            QThread::msleep(85);
        }
    }

    // Even 256 intervals of two seconds at a 4 ms heartbeat fit along
    // with the load and interaction events. Reject any overrun explicitly.
    static constexpr int capacity = 196608;
    struct Event {
        qint64 us, planned;
        qint32 input, value;
        char name[24];
    };
    static_assert(sizeof(Event) == 48);
    struct Buffer {
        LONG count, lost;
        Event events[capacity];
    };
    static_assert(offsetof(Buffer, events) == 8);

    QFile file_;
    QByteArray delay_;
    QElapsedTimer clock_;
    QTimer heartbeat_;
    QWidget *osd_ = nullptr, *outline_ = nullptr;
    Buffer *buffer_ = nullptr;
    int count_ = 0, serial_ = 0, moves_ = 0;
    bool phases_ = false, armed_ = false, injected_ = false;
};

// A paint filter sees the start of delivery. The reference image also
// announces its column before the separate divider widget is painted.
// Keep both ends so an interval before composition can be localized.
class OverlayApplication : public QApplication
{
public:
    using QApplication::QApplication;

    void observeOverlays(QWidget &window, StallTrace *log)
    {
        if (!log) return;
        outline_ = window.findChild<QWidget *>("viewOutline");
        pad_ = window.findChild<QWidget *>("controlPanPad");
        frame_ = window.findChild<QWidget *>("referenceFrameImage");
        divider_ = window.findChild<QWidget *>("comparisonDivider");
        log_ = log;
    }

    bool notify(QObject *receiver, QEvent *event) override
    {
        if (event->type() != QEvent::Paint || !QThread::isMainThread() || !log_)
            return QApplication::notify(receiver, event);
        const char *end = nullptr;
        if (receiver == outline_) {
            // StallTrace records outlinePaint in the widget's event filter.
            end = "outlineDone";
        } else if (receiver == pad_) {
            log_->mark("padPaint");
            end = "padDone";
        } else if (receiver == frame_) {
            log_->mark("referencePaint");
            end = "referenceDone";
        } else if (receiver == divider_) {
            log_->mark("dividerPaint");
            end = "dividerDone";
        }
        const auto start = end ? threadTimeUs() : -1;
        const bool handled = QApplication::notify(receiver, event);
        if (end && log_) {
            const auto finish = threadTimeUs();
            const auto cpu = start >= 0 && finish >= start ? finish - start : -1;
            log_->mark(end, cpu <= std::numeric_limits<int>::max() ? int(cpu) : -1);
        }
        return handled;
    }

private:
    // Coarse CPU accounting helps separate a multi-second wait from work.
    // Short paints often finish within a single accounting interval.
    static qint64 threadTimeUs()
    {
        FILETIME created, exited, kernel, user;
        if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
            return -1;
        const auto ticks = [](FILETIME t) {
            return (quint64(t.dwHighDateTime) << 32) | t.dwLowDateTime;
        };
        return qint64((ticks(kernel) + ticks(user)) / 10);
    }

    QPointer<StallTrace> log_;
    QPointer<QWidget> outline_, frame_, divider_, pad_;
};
