#include "app/uilanguage.h"
#include "sessionreport.h"
#include "app/sessioncontroller.h"
#include "ui/actions/playeractions.h"
#include "ui/playlist/playlisthost.h"
#include "ui/theme.h"
#include "ui/window/topmostcontroller.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QSignalSpy>
#include <windows.h>

namespace {
// A widget can cancel native sizing synchronously inside QWidget::render().
class CancelOnPaint : public QObject
{
public:
    bool cancelled = false;

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (!cancelled && event->type() == QEvent::Paint) {
            cancelled = true;
            const auto handle = static_cast<QWidget *>(object)->winId();
            SendMessageW(reinterpret_cast<HWND>(handle), WM_CANCELMODE, 0, 0);
        }
        return false;
    }
};

HWND previewFor(HWND owner)
{
    struct Search { HWND owner, result; } search{owner, nullptr};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND candidate, LPARAM data) -> BOOL {
        auto &s = *reinterpret_cast<Search *>(data);
        constexpr auto required = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        if (GetWindow(candidate, GW_OWNER) != s.owner || !IsWindowVisible(candidate)
            || (GetWindowLongPtrW(candidate, GWL_EXSTYLE) & required) != required) return TRUE;
        s.result = candidate;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.result;
}

RECT bounds(HWND hwnd)
{
    RECT rect{};
    if (!GetWindowRect(hwnd, &rect)) throw std::runtime_error("missing native window");
    return rect;
}

void checkIcons(Report &r)
{
    QPalette palette;
    palette.setColor(QPalette::ButtonText, Qt::red);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, Qt::blue);
    const auto icon = Theme::icon("play", palette);
    const auto normal = icon.pixmap({18, 18}, 1.0);
    const auto disabled = icon.pixmap({18, 18}, 1.0, QIcon::Disabled);
    const auto dense = icon.pixmap({18, 18}, 2.0);
    const auto larger = icon.pixmap({24, 24}, 1.0);
    r.check("SVG rasters follow mode", !normal.isNull() && normal.toImage() != disabled.toImage());
    r.check("SVG rasters follow pixel density", dense.size() == QSize(36, 36) && dense.devicePixelRatio() == 2,
            {{"physicalWidth", dense.width()}, {"dpr", dense.devicePixelRatio()}});
    r.check("SVG rasters follow size", larger.size() == QSize(24, 24) && icon.pixmap({18, 18}, 1.0).toImage() == normal.toImage(),
            {{"normal", normal.width()}, {"large", larger.width()}});
}

void exercise(Report &r, MainWindow &window, Player &player, const QDir &fixtures)
{
    const auto ui = window.sessionUi();
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    const auto hit = [&](int x, int y) {
        return SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(x, y));
    };
    const auto initial = bounds(hwnd);
    const int l = initial.left + 1, t = initial.top + 1, b = initial.bottom - 2, right = initial.right - 2;
    const int cx = (l + right) / 2, cy = (t + b) / 2;
    r.check("all four native edges", hit(l, cy) == HTLEFT && hit(right, cy) == HTRIGHT
        && hit(cx, t) == HTTOP && hit(cx, b) == HTBOTTOM);
    r.check("all four native corners", hit(l, t) == HTTOPLEFT && hit(right, t) == HTTOPRIGHT
        && hit(l, b) == HTBOTTOMLEFT && hit(right, b) == HTBOTTOMRIGHT);

    double offset = .03125;
    r.require("distinct normal playback timing", mpv_set_property(player.handle(), "video-timing-offset", MPV_FORMAT_DOUBLE, &offset) >= 0);
    const auto timing = [&] {
        double value = -1;
        mpv_get_property(player.handle(), "video-timing-offset", MPV_FORMAT_DOUBLE, &value);
        return value;
    };
    const auto enter = [&] { SendMessageW(hwnd, WM_ENTERSIZEMOVE, 0, 0); };
    const auto exit = [&] { SendMessageW(hwnd, WM_EXITSIZEMOVE, 0, 0); };
    const auto restored = [&] {
        return !previewFor(hwnd) && qRound(window.windowOpacity() * 100) == window.opacity().percent && timing() == offset;
    };
    const auto resize = [&](int width, int height) {
        const auto existing = previewFor(hwnd);
        auto rect = bounds(hwnd);
        rect.right = rect.left + qRound(width * r.dpr);
        rect.bottom = rect.top + qRound(height * r.dpr);
        SendMessageW(hwnd, WM_SIZING, WMSZ_BOTTOMRIGHT, reinterpret_cast<LPARAM>(&rect));
        if (!SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                          SWP_NOACTIVATE | SWP_NOZORDER)) return false;
        return until([&] {
            const auto preview = previewFor(hwnd);
            if (!preview || window.windowOpacity() != 0 || timing() != 0) return false;
            const auto frame = bounds(preview), actual = bounds(hwnd);
            return EqualRect(&actual, &rect) && EqualRect(&frame, &rect) && (!existing || existing == preview);
        }, 1500);
    };

    for (auto policy : {WindowSizePolicy::VideoScale, WindowSizePolicy::FitWorkArea}) {
        window.setWindowSizing(policy, 1.5);
        const auto pos = bounds(hwnd);
        enter();
        SetWindowPos(hwnd, nullptr, pos.left + 4, pos.top + 4, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
        r.check("moving does not use the resize preview", restored() && window.sizePolicy() == policy);
        exit();
        window.resize(window.width() - 8, window.height() - 4);
        r.check("programmatic resize preserves automatic sizing", restored() && window.sizePolicy() == policy);
        const auto focus = GetFocus();
        enter();
        r.require("a live preview follows two sizes before release", resize(820, 524) && resize(788, 504));
        r.check("manual resize keeps the last scale", window.sizePolicy() == WindowSizePolicy::LastGeometry
            && window.lastVideoScale() == 1.5);
        r.check("preview does not take focus", window.isActiveWindow() && GetActiveWindow() == hwnd
            && GetFocus() == focus && GetForegroundWindow() != previewFor(hwnd));
        exit();
        const auto released = bounds(hwnd);
        QTest::qWait(120);
        const auto settled = bounds(hwnd);
        r.check("no follow-up adjustment after release", restored() && EqualRect(&released, &settled));
    }

    window.setOpacity({60, 60});
    ui.topmost.setMode(TopmostMode::Always);
    enter();
    r.require("translucent pinned owner keeps its preference", resize(760, 460) && window.opacity().percent == 60);
    SendMessageW(hwnd, WM_CANCELMODE, 0, 0);
    r.check("cancel restores timing, opacity and pin", until(restored) && (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST));
    exit();
    enter();
    r.require("a new drag works after cancellation", resize(728, 448));
    SendMessageW(hwnd, WM_CAPTURECHANGED, 0, 0);
    r.check("lost capture restores the owner without an exit message", until(restored));
    exit();

    // Windows releases capture before restoring the original bounds on Escape.
    const auto original = bounds(hwnd);
    enter();
    r.require("drag before Escape", resize(648, 380));
    QSignalSpy rollbackFrames(&ui.video, &QOpenGLWidget::frameSwapped);
    SendMessageW(hwnd, WM_CAPTURECHANGED, 0, 0);
    r.check("capture loss leaves the last complete frame visible", previewFor(hwnd) && window.windowOpacity() == 0);
    SetWindowPos(hwnd, nullptr, original.left, original.top, original.right - original.left, original.bottom - original.top,
                 SWP_NOACTIVATE | SWP_NOZORDER);
    exit();
    r.require("Escape returns to the owner after a new frame", until(restored) && !rollbackFrames.isEmpty());
    const auto rolledBack = bounds(hwnd);
    r.check("Escape restores the original rectangle", EqualRect(&rolledBack, &original));

    enter();
    r.require("drag before suspending updates", resize(744, 472));
    window.setUpdatesEnabled(false);
    SendMessageW(hwnd, WM_CAPTURECHANGED, 0, 0);
    const bool recovered = until(restored, 1000);
    window.setUpdatesEnabled(true);
    r.require("a missing swap cannot leave the owner transparent", recovered);
    exit();

    CancelOnPaint cancel;
    enter();
    window.installEventFilter(&cancel);
    auto requested = bounds(hwnd);
    requested.right += 12;
    SendMessageW(hwnd, WM_SIZING, WMSZ_RIGHT, reinterpret_cast<LPARAM>(&requested));
    window.removeEventFilter(&cancel);
    r.check("cancellation in the first render leaves no preview", cancel.cancelled && restored());
    exit();
    ui.topmost.setMode(TopmostMode::Off);

    enter();
    r.require("begin a drag before hiding", resize(804, 480));
    window.hide();
    r.require("hiding the owner clears the preview without a release", restored());
    window.show();
    window.raise();
    window.activateWindow();
    r.require("reactivate after hiding", QTest::qWaitForWindowActive(&window));

    enter();
    r.require("minimum size is usable during the drag", resize(208, 128) && ui.video.height() > 0);
    r.require("grow back from the minimum", resize(944, 560));
    exit();
    ui.host.setVisible(true, false);
    enter();
    r.require("playlist moves between dock and overlay", resize(892, 560) && ui.host.overlayVisible()
        && resize(912, 560) && !ui.host.overlayVisible());
    exit();
    ui.host.setDetached(true);
    window.activateWindow();
    r.require("detached playlist stays visible", until([&] { return ui.host.window()->isVisible() && window.isActiveWindow(); }));
    enter();
    r.check("detached playlist remains separate", resize(808, 480) && ui.host.detached() && ui.host.window()->isVisible());
    exit();
    ui.host.setVisible(false);
    ui.host.setDetached(false);

    enter();
    r.require("drag before maximizing", resize(800, 488));
    window.showMaximized();
    r.require("maximizing ends the preview", until([&] { return window.isMaximized() && restored(); }));
    exit();
    window.showNormal();
    r.require("normal window after maximize", until([&] { return !window.isMaximized() && restored(); }));
    const auto normal = window.geometry();
    ui.actions.get(PlayerActions::Fullscreen)->trigger();
    r.require("immersive fullscreen has no preview", until([&] { return window.isFullScreen() && restored(); }));
    ui.actions.get(PlayerActions::Fullscreen)->trigger();
    r.check("fullscreen restores the window", until([&] { return !window.isFullScreen() && window.geometry() == normal; }));

    player.setMuted(true);
    player.openFile(fixtures.filePath("motion-1080.mp4"));
    r.require("video is playing", until([&] { return player.position() > .1 && ui.video.canCapture(); }));
    enter();
    r.require("drag during playback", resize(824, 516));
    const auto position = player.position();
    QSignalSpy frames(&ui.video, &QOpenGLWidget::frameSwapped);
    r.check("holding a size still allows playback", until([&] {
        return player.position() > position + .25 && frames.size() >= 3 && previewFor(hwnd);
    }, 3000));
    exit();
    const auto kept = window.geometry();
    player.openFile(fixtures.filePath("portrait.mp4"));
    r.check("a different video keeps the released geometry", until([&] {
        return player.path().endsWith("portrait.mp4") && player.position() > .15 && ui.video.canCapture();
    }) && window.geometry() == kept && restored());
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    if (app.arguments().size() != 3) return 2;
    Report report(app.arguments().at(2));
    SettingsStore settings(report.output + "/config");
    HistoryStore history(report.output + "/data");
    Player player;
    if (!player.initialize()) return 2;
    MainWindow window(player);
    SessionController session(player, window, settings, history, settings.load(), UiLanguage::SimplifiedChinese);
    window.show();
    window.raise();
    window.activateWindow();
    report.dpr = window.devicePixelRatioF();
    try {
        report.require("active window", QTest::qWaitForWindowActive(&window));
        checkIcons(report);
        exercise(report, window, player, QDir(app.arguments().at(1)));
        const auto geometry = window.geometry();
        report.require("normal close", window.close());
        const auto saved = settings.load();
        report.check("save released geometry, opacity and policy", saved.mainGeometry == geometry && saved.opacity.percent == 60
            && saved.sizePolicy == WindowSizePolicy::LastGeometry && saved.lastVideoScale == 1.5);
    } catch (const std::exception &error) {
        report.check("aborted", false, {{"reason", error.what()}});
    }
    player.shutdown();
    return report.save() ? 0 : 1;
}
