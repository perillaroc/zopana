#include "app/uilanguage.h"
#include "app/sessioncontroller.h"
#include "playback/player.h"
#include "settings/historystore.h"
#include "settings/settingsstore.h"
#include "ui/mainwindow.h"
#include "video/videowidget.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QScreen>
#include <QTextStream>
#include <windows.h>
#include <commctrl.h>

namespace {

// Measure the real window without touching its message handling or doing I/O during a drag.
class ResizeTrace final : public QObject
{
public:
    ResizeTrace(MainWindow &window, Player &player)
        : hwnd_(reinterpret_cast<HWND>(window.winId())), player_(player)
    {
        samples_.reserve(32768);
        timer_.start();
        // Qt excludes WM_SIZING from application-wide native event filters.
        if (!SetWindowSubclass(hwnd_, observe, 1, reinterpret_cast<DWORD_PTR>(this)))
            qFatal("Failed to observe the player window");
        watch(window, "window");
        for (const auto *name : {"playerTopBar", "videoSurface", "videoWidget", "controlBar"})
            watch(*window.findChild<QWidget *>(name), name);
        auto &video = window.sessionUi().video;
        connect(&video, &QOpenGLWidget::aboutToResize, this, [this] { record("fboBegin"); });
        connect(&video, &QOpenGLWidget::resized, this, [this] { record("fboEnd"); });
        connect(&video, &QOpenGLWidget::aboutToCompose, this, [this] { record("compose"); });
        connect(&video, &QOpenGLWidget::frameSwapped, this, [this] { record("swap"); });
        connect(&window, &MainWindow::windowSizingChanged, this, [this] { record("policy"); });
    }

    ~ResizeTrace() override { RemoveWindowSubclass(hwnd_, observe, 1); }

    bool save(const QString &path)
    {
        QFile file(path);
        if (!file.open(QFile::WriteOnly | QFile::NewOnly)) return false;
        QTextStream out(&file);
        out << "us,event,x,y,width,height,result\n";
        for (const auto &s : samples_)
            out << s.time << ',' << s.name << ',' << s.rect.x() << ',' << s.rect.y()
                << ',' << s.rect.width() << ',' << s.rect.height() << ',' << s.result << '\n';
        out.flush();
        return out.status() == QTextStream::Ok;
    }

private:
    void watch(QWidget &widget, const char *name)
    {
        labels_.insert(&widget, name);
        widget.installEventFilter(this);
    }

    bool eventFilter(QObject *obj, QEvent *event) override
    {
        if (event->type() == QEvent::Resize)
            record(labels_.value(obj), static_cast<QWidget *>(obj)->geometry());
        return false;
    }

    static LRESULT CALLBACK observe(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
                                    UINT_PTR, DWORD_PTR data)
    {
        auto &trace = *reinterpret_cast<ResizeTrace *>(data);
        switch (message) {
        case WM_ENTERSIZEMOVE:
            trace.record("enter");
            trace.recordDrops();
            break;
        case WM_EXITSIZEMOVE:
            trace.recordDrops();
            trace.record("exit");
            break;
        case WM_SIZING: {
            const auto &r = *reinterpret_cast<RECT *>(lParam);
            trace.record("sizing", {r.left, r.top, r.right - r.left, r.bottom - r.top});
            break;
        }
        case WM_WINDOWPOSCHANGED: {
            RECT r;
            if (GetWindowRect(hwnd, &r))
                trace.record("position", {r.left, r.top, r.right - r.left, r.bottom - r.top});
            break;
        }
        case WM_NCCALCSIZE:
            if (wParam) {
                const auto result = DefSubclassProc(hwnd, message, wParam, lParam);
                const auto &r = reinterpret_cast<NCCALCSIZE_PARAMS *>(lParam)->rgrc[0];
                trace.record("calculate", {r.left, r.top, r.right - r.left, r.bottom - r.top}, result);
                return result;
            }
            break;
        case WM_PAINT: trace.record("paint"); break;
        }
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    void recordDrops()
    {
        // Sample at the boundaries only. Totals at shutdown include startup,
        // playback before the gesture and time after release.
        for (const auto *name : {"frame-drop-count", "decoder-frame-drop-count"}) {
            int64_t value;
            if (mpv_get_property(player_.handle(), name, MPV_FORMAT_INT64, &value) >= 0)
                record(name, {}, value);
        }
    }

    void record(const char *name, QRect rect = {}, LRESULT result = 0)
    {
        samples_.append({timer_.nsecsElapsed() / 1000, name, rect, result});
    }

    struct Sample { qint64 time; const char *name; QRect rect; LRESULT result; };
    HWND hwnd_;
    Player &player_;
    QElapsedTimer timer_;
    QHash<QObject *, const char *> labels_;
    QList<Sample> samples_;
};

void printPlayback(Player &player)
{
    std::printf("position=%.3f paused=%d", player.position(), player.paused());
    for (const auto *name : {"frame-drop-count", "decoder-frame-drop-count"}) {
        int64_t value = 0;
        if (mpv_get_property(player.handle(), name, MPV_FORMAT_INT64, &value) >= 0)
            std::printf(" %s=%lld", name, static_cast<long long>(value));
    }
    std::puts("");
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    SettingsStore::setApplicationIdentity();
    const auto args = app.arguments();
    if (args.size() < 2 || args.size() > 4 || (args.size() == 4 && args[3] != "--paused")) {
        std::fputs("Usage: zopana_resize_trace NEW_OUTPUT_DIR [MEDIA [--paused]]\n", stderr);
        return 2;
    }
    const QDir output(args[1]);
    if (output.exists() || !output.mkpath(".")) return 2;
    SettingsStore settings(output.filePath("config"));
    HistoryStore history(output.filePath("data"));
    Player player;
    if (!player.initialize()) return 2;
    MainWindow window(player);
    SessionController session(player, window, settings, history, settings.load(), UiLanguage::SimplifiedChinese);
    player.setMuted(true);
    window.show();
    if (!window.videoContextValid()) return 2;
    ResizeTrace trace(window, player);
    std::printf("Qt %s DPR %.3f Hz %.3f\n", qVersion(), window.devicePixelRatioF(), window.screen()->refreshRate());
    if (args.size() >= 3) {
        if (args.size() == 4)
            QObject::connect(&player, &Player::playbackAdvanced, &player, [&player] { player.setPaused(true); },
                             Qt::SingleShotConnection);
        window.ingestPaths({args[2]}, true);
    }
    const int status = app.exec();
    printPlayback(player);
    player.shutdown();
    return trace.save(output.filePath("resize.csv")) ? status : 1;
}
