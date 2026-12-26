#include "app/sessioncontroller.h"
#include "app/uilanguage.h"
#include "ui/actions/playeractions.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QOpenGLFunctions>
#include <QScreen>
#include <QTabWidget>
#include <QTest>
#include <clocale>
#include <cstdio>
#include <stdexcept>
#include <windows.h>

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
