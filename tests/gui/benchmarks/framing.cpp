#include "app/sessioncontroller.h"
#include "app/uilanguage.h"
#include "ui/actions/playeractions.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QOpenGLFunctions>
#include <QScreen>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QWheelEvent>
#include <clocale>
#include <cstdio>
#include <stdexcept>
#include <windows.h>
#include <psapi.h>

namespace {

void require(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

QString stringProperty(Player &player, const char *name)
{
    auto *raw = mpv_get_property_string(player.handle(), name);
    const auto value = QString::fromUtf8(raw);
    mpv_free(raw);
    return value;
}

QJsonObject environment(Player &player, VideoWidget &video)
{
    auto *screen = video.screen();
    const auto pixels = video.framing().viewportPixels;
    video.makeCurrent();
    const auto *renderer = video.context()->functions()->glGetString(GL_RENDERER);
    const QString gpu = QString::fromUtf8(reinterpret_cast<const char *>(renderer));
    video.doneCurrent();
    return {{"qt", qVersion()}, {"mpv", player.runtimeVersion()}, {"hwdec", stringProperty(player, "hwdec-current")},
            {"gpu", gpu}, {"screen", screen->name()}, {"refreshHz", screen->refreshRate()},
            {"windowDpi", int(GetDpiForWindow(reinterpret_cast<HWND>(video.window()->winId())))},
            {"devicePixelRatio", video.devicePixelRatioF()},
            {"viewportWidthPx", pixels.width()}, {"viewportHeightPx", pixels.height()}};
}

QJsonObject resources(Player &player)
{
    QJsonObject values;
    for (const auto *property : {"frame-drop-count", "decoder-frame-drop-count"}) {
        int64_t count;
        if (mpv_get_property(player.handle(), property, MPV_FORMAT_INT64, &count) >= 0)
            values[property] = qint64(count);
    }
    PROCESS_MEMORY_COUNTERS_EX memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory), sizeof(memory)))
        values["privateBytes"] = qint64(memory.PrivateUsage);
    return values;
}

// Observe the view at paint time. An unrelated swap of the window or another
// movie frame with the same crop must not count as an interaction response.
class Trace final : public QObject
{
public:
    explicit Trace(VideoWidget &video) : video_(video), painted_(video.framing()), shown_(painted_)
    {
        inputs_.reserve(128);
        changes_.reserve(256);
        timer_.start();
        video.installEventFilter(this);
        connect(&video, &QOpenGLWidget::frameSwapped, this, [this] {
            if (shown_ == painted_) return;
            shown_ = painted_;
            changes_.append({us(), shown_});
        });
    }

    QJsonObject measure()
    {
        const auto center = video_.rect().center();
        constexpr int wheelCount = 8;
        for (int i = 0; i < wheelCount; ++i) {
            QWheelEvent wheel(center, video_.mapToGlobal(center), {}, {0, 240}, Qt::NoButton,
                              Qt::NoModifier, Qt::NoScrollPhase, false);
            inputs_.append({us(), "wheel", center});
            QApplication::sendEvent(&video_, &wheel);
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
        for (int i = 1; i <= 80; ++i) {
            const int offset = (i <= 40 ? i : 80 - i) * video_.width() / 100;
            mouse(QEvent::MouseMove, start + QPoint(offset, 0));
            dispatchFor(16);
        }
        mouse(QEvent::MouseButtonRelease, start);
        waitForView();
        const int endDrag = changes_.size();
        require(endDrag - firstDrag >= 2, "insufficient drag samples");
        const auto crop = shown_;
        inputs_.append({us(), "preview", {}});
        require(video_.beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey), "preview unavailable");
        waitForView();
        QTest::qWait(200);
        inputs_.append({us(), "restore", {}});
        video_.endFullViewPreview(VideoWidget::FullViewInput::ViewingKey);
        waitForView();
        require(shown_ == crop, "preview changed the crop");

        QJsonArray inputs, changes, intervals;
        for (const auto &i : inputs_) inputs.append(QJsonArray{i.us, i.action, i.pos.x(), i.pos.y()});
        for (const auto &c : changes_) {
            const auto &p = c.view.picture;
            changes.append(QJsonArray{c.us, c.view.scale, p.x(), p.y(), p.width(), p.height()});
        }
        for (int i = firstDrag + 1; i < endDrag; ++i)
            intervals.append(changes_[i].us - changes_[i - 1].us);
        return {{"inputs", inputs}, {"changes", changes}, {"dragIntervalsUs", intervals},
                {"firstZoomUs", changes_.first().us - inputs_.first().us},
                {"settledZoomUs", zoomEnd - inputs_[wheelCount - 1].us}};
    }

private:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint) painted_ = video_.framing();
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

    void mouse(QEvent::Type type, QPoint pos)
    {
        const bool move = type == QEvent::MouseMove;
        const bool release = type == QEvent::MouseButtonRelease;
        QMouseEvent event(type, pos, video_.mapToGlobal(pos), move ? Qt::NoButton : Qt::LeftButton,
                          release ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        inputs_.append({us(), move ? "move" : release ? "release" : "press", pos});
        QApplication::sendEvent(&video_, &event);
    }

    struct Input { qint64 us; const char *action; QPoint pos; };
    struct Change { qint64 us; VideoWidget::Framing view; };
    VideoWidget &video_;
    VideoWidget::Framing painted_, shown_;
    QElapsedTimer timer_;
    QList<Input> inputs_;
    QList<Change> changes_;
};

void run(const QDir &fixtures, const QDir &out, bool playing, bool controls)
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
    result["before"] = resources(player);
    result["startPosition"] = player.position();
    result["trace"] = Trace(video).measure();
    result["endPosition"] = player.position();
    result["after"] = resources(player);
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
    QApplication app(argc, argv);
    SettingsStore::setApplicationIdentity();
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    std::setlocale(LC_NUMERIC, "C");
    const auto args = app.arguments();
    if (args.size() != 5 || (args[3] != "grid" && args[3] != "4k") || (args[4] != "hidden" && args[4] != "open")) {
        std::fputs("Usage: zopana_framing_trace FIXTURES NEW_OUTPUT_DIR grid|4k hidden|open\n", stderr);
        return 2;
    }
    try {
        run(QDir(args[1]), QDir(args[2]), args[3] == "4k", args[4] == "open");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        return 1;
    }
}
