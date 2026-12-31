#include "app/uilanguage.h"
#include "capture/captureservice.h"
#include "ui/controls/controlwindow.h"
#include "ui/controls/framingpad.h"
#include "ui/theme.h"
#include "navigationprobe.h"
#include "ui/mainwindow.h"
#include "ui/dialogs/playbackdialogs.h"
#include "ui/actions/playeractions.h"
#include "playlist/playlistcontroller.h"
#include "app/sessioncontroller.h"
#include "ui/dialogs/settingsdialog.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QOpenGLFramebufferObject>
#include <QPushButton>
#include <QScreen>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSlider>
#include <QTableWidget>
#include <QTabWidget>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>
#include <QWheelEvent>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <stdexcept>

// Use the real retry loop without exhausting the desktop's graphics memory.
class VideoBufferProbe
{
public:
    static void publishDuringRedraw(VideoWidget &video, NavigationProbe &probe)
    {
        // Match the interval between an mpv update event and the next paint.
        const bool ready = video.bufferHasFrame_;
        video.bufferHasFrame_ = false;
        probe.release();
        video.bufferHasFrame_ = ready;
    }

    static QSize replace(VideoWidget &video, bool failAll)
    {
        video.makeCurrent();
        video.bufferForSize_ = {};
        video.prepareVideoBuffer(failAll ? reject : limited);
        const auto size = video.videoBuffer_ ? video.videoBuffer_->size() : QSize{};
        video.doneCurrent();
        video.update();
        return size;
    }

    static auto rejectThumbnails(VideoWidget &video)
    {
        const auto previous = video.navigationAllocator_;
        video.navigationAllocator_ = reject;
        return qScopeGuard([&video, previous] { video.navigationAllocator_ = previous; });
    }

private:
    static std::unique_ptr<QOpenGLFramebufferObject> reject(QSize) { return {}; }
    static std::unique_ptr<QOpenGLFramebufferObject> limited(QSize size)
    {
        if (size.width() > 512 || size.height() > 512) return {};
        return std::make_unique<QOpenGLFramebufferObject>(size);
    }
};

namespace {
using Id = PlayerActions::Id;

constexpr auto viewModifiers = Qt::ControlModifier | Qt::ShiftModifier;
constexpr struct { Id id; Qt::Key key; } viewBindings[] = {
    {Id::SaveView1, Qt::Key_H}, {Id::RecallView1, Qt::Key_J},
    {Id::SaveView2, Qt::Key_K}, {Id::RecallView2, Qt::Key_L},
    {Id::ActualPixels, Qt::Key_Y}, {Id::CompareFrames, Qt::Key_G}
};

void require(bool condition, const char *description)
{
    if (!condition) throw std::runtime_error(description);
    std::printf("PASS %s\n", description);
    std::fflush(stdout);
}

bool until(auto condition, int timeout = 6000)
{
    QElapsedTimer elapsed;
    elapsed.start();
    while (!condition() && elapsed.elapsed() < timeout) QTest::qWait(10);
    return condition();
}

bool near(double actual, double expected, double tolerance = .08)
{
    return std::abs(actual - expected) < tolerance;
}

Player &initialize(Player &player)
{
    require(player.initialize(), "initialize libmpv");
    return player;
}

void dragMove(QWidget *widget, QPointF position)
{
    QMouseEvent event(QEvent::MouseMove, position, widget->mapToGlobal(position.toPoint()),
                      Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &event);
}

class Suite
{
public:
    Suite(const QString &fixtures, const QString &output)
        : fixtures_(fixtures), output_(output), settings_(output + "/config"), history_(output + "/data"),
          window_(initialize(player_)), session_(player_, window_, settings_, history_, settings_.load(), UiLanguage::SimplifiedChinese)
    {
        window_.show();
        activate(&window_);
        require(until([&] { return video_->rendererReady(); }), "main video renderer ready");
        std::printf("Qt %s, %lld active screen(s), effective video DPR %.2f\n", qVersion(),
                    static_cast<long long>(QGuiApplication::screens().size()), video_->devicePixelRatioF());
        for (auto *screen : QGuiApplication::screens()) {
            const auto geometry = screen->geometry();
            std::printf("Screen %s: %dx%d logical, DPR %.2f\n", qPrintable(screen->name()),
                        geometry.width(), geometry.height(), screen->devicePixelRatio());
        }
        player_.setMuted(true);
    }

    void run()
    {
        lifecycle();
        for (const auto mode : {Id::FeatureMode, Id::StandardMode}) playback(mode);
        bufferFallback();
        savedViews();
        framing();
        fullViewPreview();
        window_.close();
        require(until([&] { return !window_.isVisible() && !small_->isVisible(); }), "closing the main player hides the independent control window");
        player_.shutdown();
    }

    void verifyRestart()
    {
        require(!session_.preferences().resetViewOnOpen && action(Id::HoldFullView)->shortcuts().size() == 2,
                "the new process reads the saved bindings and inherits framing on file changes");
        player_.skipNextResume();
        player_.openFile(fixtures_.filePath("../zopana-ui-m2-v1/long-grid.mp4"));
        require(until([&] { return zoom()->isEnabled() && player_.videoRotation() == 90; })
            && video_->zoomScale() == 1 && video_->viewFocus() == QPointF(.5, .5),
            "a new process starts at 1× centered with the saved 90° rotation");
        require(!video_->hasSavedView(VideoWidget::ViewSlot::First) && !video_->hasSavedView(VideoWidget::ViewSlot::Second),
                "saved views do not persist across processes");
        require(!action(Id::UndoSelection)->isEnabled() && !video_->canUndoSelection(),
                "selection undo is never restored across processes");
        require(action(Id::ZoomToSelection)->shortcut() == QKeySequence(Qt::Key_Z)
            && action(Id::UndoSelection)->shortcut() == QKeySequence(Qt::Key_U), "selection shortcut bindings survive restart");
        for (const auto [id, key] : viewBindings)
            require(action(id)->shortcuts() == QList<QKeySequence>{QKeySequence(viewModifiers | key)},
                    "custom view shortcut survives a restart without restoring the saved view");
        window_.close();
        player_.shutdown();
    }

    void verifyClipboard(bool cropped)
    {
        auto *captures = window_.findChild<CaptureService *>();
        auto *clipboard = QApplication::clipboard();
        auto *copy = action(Id::CopyViewport);
        auto *picture = window_.findChild<QMenu *>("captureMenu");
        const QString sentinel = "zopana clipboard regression";
        showSmall();
        tabs()->setCurrentIndex(1);
        require(picture->actions().contains(copy) && !button("controlCopyViewport")
            && copy->shortcuts().isEmpty(), "Copy Current View stays in Screenshots and Copy without a duplicate F7 entry");
        clipboard->setText(sentinel);
        require(clipboard->text() == sentinel, "system clipboard accepts test text before any copy action");
        const auto requireUnavailable = [&](const char *message) {
            copy->trigger();
            require(!copy->isEnabled() && captures->viewportImage().isNull()
                && clipboard->text() == sentinel, message);
        };
        requireUnavailable("an empty player leaves the clipboard untouched");

        activate(&window_);
        window_.resize(820, 680);
        require(queue_->addFiles({fixtures_.filePath("grid.mp4")}, false).size() == 1,
                "a queued file exposes the playlist search");
        action(Id::Playlist)->trigger();
        auto *search = window_.findChild<QLineEdit *>("playlistSearch");
        require(search->isVisible(), "search is visible in the populated playlist");
        search->setFocus();
        search->setText(sentinel);
        search->selectAll();
        clipboard->setText("old text");
        QTest::keyClick(search, Qt::Key_C, Qt::ControlModifier);
        require(clipboard->text() == sentinel, "Ctrl+C still copies selected playlist search text");
        search->clear();
        action(Id::Playlist)->trigger();
        queue_->clear();

        const auto openPaused = [&](const QString &file, quint64 id) {
            player_.openFile(fixtures_.filePath(file), id);
            player_.setInitialPaused(true);
            require(until([&] { return player_.itemId() == id && player_.paused()
                && player_.canSeek() && copy->isEnabled(); }),
                "a paused video enables copy after its first frame");
        };
        if (cropped) {
            player_.openFile(fixtures_.filePath("audio.m4a"));
            require(until([&] { return player_.state() == Player::State::Loaded && player_.canSeek(); }), "load an audio-only clip");
            requireUnavailable("audio playback leaves the clipboard untouched");

            openPaused("grid.mp4", 1);
            const auto oldImage = captures->viewportImage().convertToFormat(QImage::Format_RGB32);
            player_.setRendererReady(false);
            requireUnavailable("renderer recovery disables copy immediately");
            player_.setRendererReady(true);
            require(until([&] { return copy->isEnabled() && !player_.recovering(); }), "copy recovers with a confirmed frame");

            player_.openFile(fixtures_.filePath("portrait.mp4"), 2);
            player_.openFile(fixtures_.filePath("motion-1080.mp4"), 3);
            player_.setInitialPaused(true);
            requireUnavailable("rapid replacement disables copy before the new frame");
            require(until([&] { return player_.itemId() == 3 && player_.paused() && copy->isEnabled(); }),
                "the final replacement can be copied once painted");
            copy->trigger();
            const auto replacement = clipboard->image().convertToFormat(QImage::Format_RGB32);
            require(!replacement.isNull() && replacement != oldImage
                && replacement == captures->viewportImage().convertToFormat(QImage::Format_RGB32),
                "the clipboard holds the replacement's frame instead of the original grid");
            require(replacement.save(output_.filePath("replacement.png")), "retain the frame copied after replacement");
            const auto green = replacement.pixelColor(replacement.width() / 4, replacement.height() / 2);
            require(green.green() > 160 && green.red() < 60 && green.blue() < 60, "the first copy contains the replacement's green color bar");
            clipboard->setText(sentinel);
        }

        openPaused("grid.mp4", 4);
        player_.seek(2.4);
        require(until([&] { return player_.paused() && !player_.seekInProgress() && near(player_.position(), 2.4, .001); }),
                "position the video on a known paused frame");
        if (cropped) {
            action(Id::RotateNext)->trigger();
            requireUnavailable("rotation disables copy until the new angle has painted");
            require(until([&] { return player_.videoRotation() == 90 && copy->isEnabled(); }), "the rotated frame is ready");
            zoom()->setValue(400);
            video_->restoreView(4, {.9, .5});
            require(video_->zoomScale() == 4 && near(video_->viewFocus().x(), .9, .001), "pan the rotated 4x crop to the subtitle");
        }
        const auto clean = captures->viewportImage().convertToFormat(QImage::Format_RGB32);
        require(!clean.isNull(), "capture a paused baseline before adding the subtitle");
        player_.addSubtitle(fixtures_.filePath("external.ass"));
        require(until([&] { return player_.mediaProperty("sid").toLongLong() > 0; }), "select the external ASS track");
        QImage expected;
        const bool visibleSubtitles = until([&] {
            expected = captures->viewportImage().convertToFormat(QImage::Format_RGB32);
            return !expected.isNull() && expected != clean;
        });
        if (!visibleSubtitles) expected.save(output_.filePath("subtitle-not-visible.png"));
        require(visibleSubtitles, "the paused viewport contains visible subtitle pixels");
        require(expected.size() == QSize(qRound(video_->width() * video_->devicePixelRatioF()),
            qRound(video_->height() * video_->devicePixelRatioF())), "the viewport uses physical pixels");
        if (!cropped) {
            const int x = expected.width() / 2;
            require(expected.pixelColor(x, 0) == Qt::black && expected.pixelColor(x, expected.height() - 1) == Qt::black
                && expected.pixelColor(x, expected.height() / 2) != Qt::black, "the fit viewport includes its black bars");
        }

        auto *pad = small_->findChild<FramingPad *>("controlPanPad");
        require(until([&] { return !pad->preview().isNull(); }) && pad->mapOutline().isEmpty() != cropped
            && captures->viewportImage().convertToFormat(QImage::Format_RGB32) == expected,
            "a visible navigator leaves every paused viewport pixel unchanged");
        const auto directory = output_.filePath("screenshots");
        captures->setDirectory(directory);
        QSignalSpy saved(captures, &CaptureService::saved);
        QSignalSpy failed(captures, &CaptureService::failed);
        activate(&window_);
        picture->popup(window_.mapToGlobal(QPoint(20, 30)));
        require(picture->isVisible(), "open Screenshots and Copy");
        QTest::mouseClick(picture, Qt::LeftButton, Qt::NoModifier, picture->actionGeometry(copy).center());
        auto *osd = window_.findChild<QLabel *>("playerOsd");
        const auto copied = clipboard->image().convertToFormat(QImage::Format_RGB32);
        require(copied == expected && osd->text() == QStringLiteral("已复制当前取景"),
            "copy puts the paused viewport in the clipboard and confirms success");
        window_.setOpacity(window_.opacity().withPercent(60));
        copy->trigger();
        require(clipboard->image().convertToFormat(QImage::Format_RGB32) == copied,
            "the translucent window copies exactly the same paused pixels");
        window_.setOpacity(window_.opacity().withPercent(100));
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::processEvents();
        require(captures->lastSaved().isEmpty() && !QDir(directory).exists() && saved.isEmpty() && failed.isEmpty(),
            "copy alone produces no screenshot directory or saved path");

        action(Id::CaptureViewport)->trigger();
        require(until([&] { return !saved.isEmpty(); }) && failed.isEmpty(), "save the same viewport as a PNG");
        const auto lastSaved = captures->lastSaved();
        const auto png = QImage(lastSaved).convertToFormat(QImage::Format_RGB32);
        require(png.size() == copied.size() && png == copied, "clipboard and viewport PNG pixels are identical");
        captures->setDirectory(lastSaved);
        copy->trigger();
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::processEvents();
        require(clipboard->image().convertToFormat(QImage::Format_RGB32) == png
            && captures->lastSaved() == lastSaved && saved.size() == 1 && failed.isEmpty(),
            "copy succeeds with an unusable output directory and preserves the last saved path");
        require(QFile::copy(lastSaved, output_.filePath("viewport.png")) && copied.save(output_.filePath("clipboard.png")),
                "retain matching PNGs for the Windows Paint check");
        std::printf("Viewport: %dx%d pixels\n", copied.width(), copied.height());
        window_.close();
        player_.shutdown();
    }

private:
    QAction *action(Id id) { return actions_->get(id); }
    QToolButton *button(const char *name) { return small_->findChild<QToolButton *>(name); }
    QLabel *label(const char *name) { return small_->findChild<QLabel *>(name); }
    QSlider *zoom() { return small_->findChild<QSlider *>("controlZoomSlider"); }
    QTabWidget *tabs() { return small_->findChild<QTabWidget *>("controlTabs"); }
    QString loopTime(const char *name) { return button(name)->text().section(' ', -1); }
    bool emptyLoop() { return loopTime("controlSetA") == QStringLiteral("—") && loopTime("controlSetB") == QStringLiteral("—"); }

    void activate(QWidget *window)
    {
        window->raise();
        window->activateWindow();
        require(until([&] { return QApplication::activeWindow() == window; }), "expected player window is active");
    }

    void showSmall()
    {
        action(Id::ControlWindowToggle)->setChecked(true);
        require(until([&] { return small_->isVisible(); }), "control window is visible");
        activate(small_);
    }

    void loadVideo()
    {
        ids_ = queue_->addFiles({fixtures_.filePath("../zopana-ui-m2-v1/long-grid.mp4"), fixtures_.filePath("audio.m4a")}, true);
        require(ids_.size() == 2 && until([&] {
            return player_.canSeek() && player_.itemId() == ids_[0] && zoom()->isEnabled() && !player_.paused();
        }), "long grid video starts with zoom and seeking available");
    }

    void lifecycle()
    {
        auto *toggle = action(Id::ControlWindowToggle);
        auto *toolbar = window_.findChild<QToolButton *>("controlWindowButton");
        auto *view = window_.findChild<QMenu *>("windowMenu");
        require(!action(Id::ZoomToSelection)->isEnabled() && !button("controlZoomToSelection")->isEnabled(),
                "selection requires a video frame");
        for (const auto id : {Id::SaveView1, Id::RecallView1, Id::SaveView2, Id::RecallView2})
            require(!action(id)->isEnabled() && action(id)->shortcuts().isEmpty(), "view positions need a frame and start unbound");
        require(!button("controlFullView")->isEnabled() && !action(Id::HoldFullView)->isEnabled(),
                "the hold action and button are disabled before video is available");
        require(small_->isWindow() && !small_->isVisible() && view->actions().contains(toggle) && toolbar->defaultAction() == toggle
            && toggle->shortcut() == QKeySequence(Qt::Key_F7), "independent window, toolbar and View menu share the default F7 action");
        video_->setFocus();
        QTest::keyClick(video_, Qt::Key_F7);
        require(until([&] { return QApplication::activeWindow() == small_; }) && small_->isVisible()
            && toggle->isChecked() && tabs()->currentIndex() == 0 && tabs()->count() == 2, "F7 opens the single window on the playback tab");
        auto *play = button("controlPlayPause");
        require(tabs()->widget(0)->isAncestorOf(play) && play->toolButtonStyle() == Qt::ToolButtonIconOnly
            && !label("controlCurrentTime") && !label("controlDuration"), "the playback tab contains the play icon with no shared time header");
        const auto rowLabels = tabs()->widget(0)->findChildren<QLabel *>("controlRowLabel");
        const QList<QToolButton *> rowButtons{button("controlBackSmall"), button("controlRateLess"), button("controlSetA")};
        bool aligned = rowLabels.size() == rowButtons.size();
        for (qsizetype i = 0; aligned && i < rowLabels.size(); ++i) {
            aligned = qAbs(rowLabels[i]->geometry().center().y() - rowButtons[i]->geometry().center().y()) <= 1
                && rowButtons[i]->height() == 32;
        }
        require(aligned, "seek, speed and loop are aligned in three compact rows");
        require(small_->grab().save(output_.filePath("playback-idle.png")), "save the idle playback layout");
        const int playbackHeight = small_->height();
        tabs()->setCurrentIndex(1);
        require(!play->isVisible() && !zoom()->isEnabled() && !small_->findChild<QCheckBox *>("autoRotateLandscapeCheck"),
                "the picture page leaves automatic rotation to Settings");
        require(until([&] { return small_->height() > playbackHeight; }), "the window fits the taller framing page");
        require(small_->grab().save(output_.filePath("framing-idle.png")), "save the idle framing layout");
        tabs()->setCurrentIndex(0);
        require(until([&] { return small_->height() == playbackHeight; }),
                "returning to Playback restores its compact height");
        const QPoint original = small_->pos();
        small_->move(original + QPoint(-30, 25));
        require(small_->pos() != original && window_.findChildren<ControlWindow *>().size() == 1, "control window moves independently");
        small_->close();
        require(until([&] { return !small_->isVisible() && QApplication::activeWindow() == &window_ && video_->hasFocus(); })
            && !toggle->isChecked(), "closing the control window restores focus to the video");

        auto preferences = session_.preferences();
        preferences.shortcuts["play.toggle"] = QStringList{"F7"};
        require(session_.applyPreferences(preferences) && action(Id::PlayPause)->shortcut() == QKeySequence(Qt::Key_F7)
            && toggle->shortcuts().isEmpty(), "existing custom shortcut wins over the new F7 default");
        preferences.shortcuts.remove("play.toggle");
        preferences.shortcuts["window.controls"] = QStringList{"F8"};
        require(session_.applyPreferences(preferences) && toggle->shortcut() == QKeySequence(Qt::Key_F8), "control window shortcut can be rebound");
        toolbar->click();
        require(until([&] { return QApplication::activeWindow() == small_; }) && small_->isVisible(), "toolbar opens the same window");
        QSignalSpy toggles(toggle, &QAction::triggered);
        auto *focused = QApplication::focusWidget();
        require(focused && focused->window() == small_, "rebound shortcut runs from a focused control");
        QTest::keyClick(focused, Qt::Key_F8);
        require(until([&] { return !small_->isVisible(); }) && toggles.count() == 1, "custom shortcut closes the focused tool window once");
        activate(&window_);
        video_->setFocus();
        QTest::keyClick(video_, Qt::Key_F8);
        require(until([&] { return small_->isVisible(); }) && toggles.count() == 2, "custom shortcut opens the window from the main view once");
        small_->close();
        preferences.shortcuts.remove("window.controls");
        require(session_.applyPreferences(preferences), "restore default shortcut");

        action(Id::Fullscreen)->trigger();
        require(until([&] { return window_.isFullScreen(); }), "main player enters full screen");
        activate(&window_);
        video_->setFocus();
        QTest::keyClick(video_, Qt::Key_F7);
        require(until([&] { return window_.isFullScreen() && small_->isVisible() && QApplication::activeWindow() == small_; }),
            "control window opens above the full-screen player");
        window_.showMinimized();
        require(until([&] { return !small_->isVisible(); }) && toggle->isChecked(), "minimize hides the control window without losing its open state");
        window_.showFullScreen();
        require(until([&] { return small_->isVisible(); }), "restoring the full-screen player restores the control window");
        window_.showNormal();
        const QRect work = window_.screen()->availableGeometry();
        small_->move(work.bottomRight() + QPoint(1600, 1600));
        require(!work.intersects(small_->frameGeometry()), "position tool window outside the work area");
        window_.showMinimized();
        require(until([&] { return !small_->isVisible(); }), "hide off-screen tool with the main window");
        window_.showNormal();
        require(until([&] { return small_->isVisible() && work.contains(small_->frameGeometry()); }), "restore recovers an off-screen window into the available work area");
        small_->close();
    }

    void seekWith(QToolButton *control, int seconds)
    {
        const double target = player_.position() + seconds;
        QTest::mouseClick(control, Qt::LeftButton, Qt::NoModifier, QPoint(12, control->height() / 2));
        require(player_.seekInProgress() && !button("controlSetA")->isEnabled() && !button("controlSetB")->isEnabled(),
                "setting A or B is disabled as soon as a control window seek begins");
        require(until([&] { return !player_.seekInProgress() && button("controlSetA")->isEnabled()
            && player_.paused() && near(player_.position(), target); }), "seek settles on the requested frame without unpausing");
    }

    void playback(Id mode)
    {
        action(mode)->trigger();
        auto preferences = session_.preferences();
        preferences.seekSmallSeconds = 3;
        preferences.seekMediumSeconds = 12;
        preferences.seekLargeSeconds = 45;
        require(session_.applyPreferences(preferences), "apply custom seek steps");
        loadVideo();
        showSmall();
        tabs()->setCurrentIndex(0);

        auto *play = button("controlPlayPause");
        auto *navigation = button("controlNavigationButton");
        require(play->defaultAction() == action(Id::PlayPause) && !play->icon().isNull()
            && !button("controlFrameBackward")->icon().isNull() && !button("controlFrameForward")->icon().isNull()
            && !navigation->icon().isNull() && navigation->menu()->actions().contains(action(Id::UndoSeek)),
            "the transport icons share playback actions and expose chapter navigation and undo");
        play->setFocus(Qt::TabFocusReason);
        QTest::keyClick(play, Qt::Key_Tab);
        require(QApplication::focusWidget() && QApplication::focusWidget() != play
            && QApplication::focusWidget()->window() == small_, "Tab stays in the tool window");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab, Qt::ShiftModifier);
        require(play->hasFocus(), "Shift+Tab returns to the play button");
        QSignalSpy toggles(action(Id::PlayPause), &QAction::triggered);
        auto *osd = window_.findChild<QLabel *>("playerOsd");
        QTest::keyClick(play, Qt::Key_Space);
        require(until([&] { return player_.paused(); }) && toggles.count() == 1, "Space on focused play button pauses exactly once");
        require(osd && osd->isVisible() && osd->text() == QStringLiteral("已暂停"), "pause in the tool window is shown on the main video");

        auto *smallForward = button("controlForwardSmall");
        auto *smallBack = button("controlBackSmall");
        auto *largeForward = button("controlForwardLarge");
        auto *largeBack = button("controlBackLarge");
        require(largeForward->text() == QStringLiteral("+45 秒") && smallForward->text() == QStringLiteral("+3 秒")
            && largeBack->text() == QStringLiteral("−45 秒") && smallBack->text() == QStringLiteral("−3 秒")
            && !largeForward->icon().isNull() && !smallBack->icon().isNull()
            && largeForward->accessibleName().contains("45") && smallForward->toolTip().contains("3")
            && smallBack->popupMode() == QToolButton::MenuButtonPopup && smallForward->popupMode() == QToolButton::MenuButtonPopup
            && smallBack->menu()->actions() == QList<QAction *>{action(Id::BackMedium)}
            && smallForward->menu()->actions() == QList<QAction *>{action(Id::ForwardMedium)}
            && action(Id::ForwardMedium)->toolTip().contains("12"), "four seek buttons and the two medium menus follow preferences");
        seekWith(largeForward, 45);
        seekWith(smallBack, -3);
        const double medium = player_.position() + 12;
        bool opened = false;
        QTimer::singleShot(80, small_, [&] {
            auto *menu = smallForward->menu();
            opened = menu->isVisible() && menu->actionGeometry(action(Id::ForwardMedium)).isValid();
            if (opened) QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(action(Id::ForwardMedium)).center());
        });
        QTest::mouseClick(smallForward, Qt::LeftButton, Qt::NoModifier, QPoint(smallForward->width() - 5, smallForward->height() / 2));
        QTest::qWait(100);
        require(opened && until([&] { return !player_.seekInProgress() && near(player_.position(), medium); }), "medium split menu seeks by the configured step");
        seekWith(largeBack, -45);

        auto *rateMenu = window_.findChild<QMenu *>("rateMenu");
        auto *rateButton = window_.findChild<QToolButton *>("playbackRateButton");
        auto *rateUp = button("controlRateMore");
        auto *rateDown = button("controlRateLess");
        auto *rateReset = button("controlRateReset");
        require(rateButton->menu() == rateMenu && rateMenu->actions().contains(rateUp->defaultAction())
            && rateUp->defaultAction() == action(Id::RateMore) && rateReset->defaultAction() == action(Id::RateReset)
            && !rateUp->icon().isNull() && !rateDown->icon().isNull(), "the plus, minus and rate display share the main speed actions");
        if (mode == Id::FeatureMode) {
            for (int i = 0; i < 8; ++i) rateDown->click();
            require(osd->isVisible() && osd->text() == QStringLiteral("倍速：0.25×"), "rapid button clicks show the minimum rate");
            require(until([&] { return rateReset->text() == QStringLiteral("0.25×"); }), "decreasing rate clamps at 0.25×");
            for (int i = 0; i < 14; ++i) rateUp->click();
            require(osd->isVisible() && osd->text() == QStringLiteral("倍速：3.00×"), "rapid button clicks show the maximum rate");
            require(until([&] { return rateReset->text() == QStringLiteral("3.00×"); }), "increasing rate clamps at 3×");
        }
        rateReset->click();
        require(osd->isVisible() && osd->text() == QStringLiteral("倍速：1.00×"), "rate reset replaces the previous notice");
        require(until([&] { return near(player_.mediaProperty("speed").toDouble(), 1, .001)
            && rateReset->text() == QStringLiteral("1.00×"); }), "clicking the current rate resets it to 1×");
        rateUp->setFocus(Qt::TabFocusReason);
        QTest::keyClick(rateUp, Qt::Key_Space);
        require(until([&] { return rateReset->text() == QStringLiteral("1.25×") && rateButton->text() == rateReset->text()
            && rateMenu->title().contains(rateReset->text()); }) && player_.paused() && toggles.count() == 1,
            "Space on the speed button only adjusts the confirmed rate across both windows");

        auto *loopB = button("controlSetB");
        auto *loopA = button("controlSetA");
        auto *loopClear = button("controlClearLoop");
        require(emptyLoop() && loopA->text().startsWith('A') && loopB->text().startsWith('B')
            && qAbs(loopA->geometry().center().y() - loopB->geometry().center().y()) <= 2
            && qAbs(loopB->geometry().center().y() - loopClear->geometry().center().y()) <= 2
            && !loopClear->icon().isNull()
            && loopA->defaultAction() == action(Id::LoopA) && loopB->defaultAction() == action(Id::LoopB),
            "both endpoint buttons combine their timestamps and set actions in the same row");
        activate(small_);
        loopB->click();
        const double a = player_.position();
        require(until([&] { return loopTime("controlSetA") == PlaybackDialogs::timestamp(a)
            && loopTime("controlSetB") == QStringLiteral("—"); })
            && label("controlLoopNotice")->text().contains(QStringLiteral("请继续设置 B")), "B without A sets A and shows the existing prompt in the small window");
        player_.seek(a + .24);
        require(until([&] { return player_.canSetLoopPoint() && loopB->isEnabled()
            && near(player_.position(), a + .24); }), "prepare a B point less than half a second after A");
        activate(&window_);
        loopB->click();
        require(loopTime("controlSetB") == QStringLiteral("—") && label("controlLoopNotice")->isVisible()
            && label("controlLoopNotice")->text().contains("0.5"), "a short interval is rejected and the visible tool shows the hint");
        activate(small_);
        seekWith(smallForward, 3);
        const double b = player_.position();
        loopB->click();
        require(until([&] { return player_.loopActive() && loopTime("controlSetB") == PlaybackDialogs::timestamp(b)
            && loopB->accessibleDescription().contains(PlaybackDialogs::timestamp(b)); })
            && player_.paused() && near(player_.position(), b, .001) && !label("controlLoopNotice")->isVisible(),
            "valid B shows milliseconds on the endpoint button and preserves the paused frame");
        actions_->refreshIcons();
        require(loopA->accessibleDescription().contains(PlaybackDialogs::timestamp(a))
            && loopB->accessibleDescription().contains(PlaybackDialogs::timestamp(b))
            && rateReset->accessibleDescription().contains(rateReset->text()),
            "refreshing icons and shortcuts preserves the endpoint times and speed in accessible descriptions");
        const auto priorView = video_->framing();
        action(Id::SaveView1)->trigger();
        video_->restoreView(2, {.7, .5});
        action(Id::SaveView2)->trigger();
        QSignalSpy requests(&player_, &Player::requestSubmitted);
        action(Id::RecallView1)->trigger();
        require(video_->framing() == priorView && requests.isEmpty() && player_.paused() && player_.loopActive()
            && loopTime("controlSetA") == PlaybackDialogs::timestamp(a) && loopTime("controlSetB") == PlaybackDialogs::timestamp(b),
            "in both input modes, recalling a paused view leaves both loop points alone");
        require(small_->grab().save(output_.filePath(mode == Id::FeatureMode ? "playback.png" : "playback-standard.png")), "save playback tab evidence");
        play->click();
        require(osd->isVisible() && osd->text() == QStringLiteral("继续播放"), "play replaces the loop notice with the resume action");
        require(until([&] { return !player_.paused() && player_.position() < b - 1; }), "resuming from the small window plays the A–B interval");
        requests.clear();
        action(Id::RecallView2)->trigger();
        const double playingAt = player_.position();
        require(video_->zoomScale() == 2 && requests.isEmpty() && player_.loopActive() && !player_.paused()
            && until([&] { return player_.position() > playingAt; }), "playing recall issues no command and the loop keeps running");
        action(Id::ActualPixels)->trigger();
        require(video_->framing().picture.size() == video_->framing().displaySize && player_.loopActive()
            && !player_.paused() && requests.isEmpty(), "actual pixels preserves playback and the A-B loop");
        action(Id::RecallView1)->trigger();
        video_->clearSavedViews();
        play->click();
        require(until([&] { return player_.paused(); }), "pause again from the small window");
        loopA->click();
        require(until([&] { return loopTime("controlSetB") == QStringLiteral("—") && !player_.loopActive(); }), "setting A again clears the old B");
        loopClear->click();
        require(until([&] { return emptyLoop(); }), "clear removes both endpoint labels");
        small_->close();
    }

    void bufferFallback()
    {
        showSmall();
        tabs()->setCurrentIndex(1);
        activate(&window_);
        video_->setFocus();
        auto *outline = window_.findChild<QWidget *>("viewOutline");
        for (const auto scale : {.1, 1., 8.}) {
            video_->restoreView(scale, {.5, .5});
            if (scale >= 1) video_->panBy({-1e6, -1e6});
            const auto previous = video_->framing();
            require(video_->beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey), "inspect the extreme pan limit");
            const auto rect = video_->fullViewOutline();
            require(scale < 1 ? rect.isEmpty() && !outline->isVisible()
                    : outline->isVisible() && near(rect.width(), 16 / scale, .001) && near(rect.height(), 16 / scale, .001),
                "hide a complete picture or project only the remaining 16-DIP corner");
            if (scale == 8) {
                const auto ink = outline->grab().toImage().convertToFormat(QImage::Format_ARGB32);
                const auto pixels = QTransform::fromScale(ink.devicePixelRatio(), ink.devicePixelRatio());
                const auto visible = pixels.mapRect(rect).toAlignedRect().adjusted(-2, -2, 2, 2).intersected(ink.rect());
                const auto white = [&] {
                    for (int y = visible.top(); y <= visible.bottom(); ++y) {
                        for (int x = visible.left(); x <= visible.right(); ++x) {
                            const auto pixel = ink.pixel(x, y);
                            if (qAlpha(pixel) && qRed(pixel) > 240 && qGreen(pixel) > 240 && qBlue(pixel) > 240) return true;
                        }
                    }
                    return false;
                };
                require(white() && ink.save(output_.filePath("outline-corner.png")), "a two-DIP corner still has a white stroke");
            }
            video_->cancelFullViewPreview();
            require(!outline->isVisible() && previous == video_->framing(), "release restores even an off-screen center");
        }
        video_->resetView();
        const auto initial = video_->framing();
        video_->setZoomScale(2);
        const auto crop = video_->framing();
        auto *pad = small_->findChild<FramingPad *>("controlPanPad");
        NavigationProbe probe(*pad);
        require(until([&] { return !probe.pending() && !pad->preview().isNull(); }),
                "opening the picture page automatically prepares a paused thumbnail");
        auto *captures = window_.findChild<CaptureService *>();
        auto *divider = window_.findChild<QWidget *>("comparisonDivider");
        require(captures->pinReference() && captures->canCompare(), "pin before changing the texture resolution");
        action(Id::CompareFrames)->trigger();
        require(captures->comparing() && divider->isVisible(), "compare with a full texture");
        QTest::mousePress(divider, Qt::LeftButton);
        QSignalSpy invalidated(captures, &CaptureService::referenceInvalidated);
        const auto reduced = VideoBufferProbe::replace(*video_, false);
        require(reduced == initial.displaySize / 2 && !video_->grabFramebuffer().isNull()
            && video_->framing() == crop && !video_->fitOnly() && zoom()->isEnabled(),
            "a smaller texture preserves the requested crop");
        require(until([&] { return invalidated.size() == 1 && !captures->hasReference()
            && !captures->comparing() && divider->isHidden() && !QWidget::mouseGrabber(); }),
            "a reduced texture releases the old full-detail image and active divider once");
        QTest::mouseRelease(divider, Qt::LeftButton);
        button("controlActualPixels")->click();
        auto *message = window_.findChild<QLabel *>("playerOsd");
        require(video_->framing().picture.size() == reduced && message->text().contains("50.00%")
            && message->text().contains(QStringLiteral("降采样"))
            && window_.grab().save(output_.filePath("reduced-pixels.png")),
            "the pixel action reports the half-resolution detail limit");
        video_->setZoomScale(2);
        require(until([&] { return !pad->preview().isNull(); }) && pad->preview().size() == QSize(384, 216)
            && near(pad->mapPicture().width() / pad->mapPicture().height(), 16.0 / 9, .00001)
            && !pad->mapOutline().isEmpty(), "a reduced buffer still supplies the complete 16:9 navigation image");
        tabs()->setCurrentIndex(0);
        {
            const auto failure = VideoBufferProbe::rejectThumbnails(*video_);
            const auto reads = probe.reads();
            const auto failed = probe.failed();
            tabs()->setCurrentIndex(1);
            require(until([&] { return probe.failed() == failed + 1; })
                && pad->preview().isNull() && !pad->mapOutline().isEmpty() && pad->isEnabled(),
                "a failed thumbnail allocation leaves geometry navigation enabled");
            activate(small_);
            tabs()->setFocus();
            const auto interior = pad->rect().adjusted(6, 6, -6, -6);
            const auto unfocused = pad->grab(interior).toImage();
            pad->setFocus(Qt::TabFocusReason);
            require(pad->hasFocus() && !unfocused.isNull() && pad->grab(interior).toImage() == unfocused,
                "keyboard focus outlines the position guide without dimming its interior");
            const auto before = video_->framing();
            const auto press = pad->mapOutline().center().toPoint();
            QTest::mousePress(pad, Qt::LeftButton, Qt::NoModifier, press);
            dragMove(pad, press + QPoint(6, 0));
            QTest::mouseRelease(pad, Qt::LeftButton, Qt::NoModifier, press + QPoint(6, 0));
            QTest::qWait(120);
            require(video_->framing().picture.left() < before.picture.left() && probe.reads() == reads
                && probe.failed() == failed + 1 && small_->grab().save(output_.filePath("navigation-fallback.png")),
                "geometry drag works without retrying a failed read on every movement");
            video_->restoreView(2, {.5, .5});
        }
        tabs()->setCurrentIndex(0);
        tabs()->setCurrentIndex(1);
        require(until([&] { return !pad->preview().isNull(); }), "re-entering after allocation recovery refreshes the map");

        activate(&window_);
        video_->setFocus();
        const auto start = video_->rect().center();
        const auto end = start + QPoint(70, 50);
        const auto draw = [&] {
            video_->setSelectingZoom(true);
            QTest::mousePress(video_, Qt::LeftButton, Qt::NoModifier, start);
            dragMove(video_, end);
            require(outline->isVisible(), "the selection outline is visible");
        };
        draw();
        activate(small_);
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, end);
        require(!video_->selectingZoom() && !outline->isVisible() && video_->framing() == crop,
                "switching windows during a selection cancels the drag");
        activate(&window_);
        video_->setFocus();
        draw();
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, end);
        require(video_->canUndoSelection(), "a reduced texture still supports selection");
        draw();
        require(VideoBufferProbe::replace(*video_, true).isEmpty(), "reject all candidate texture sizes");
        const auto direct = video_->grabFramebuffer();
        require(until([&] { return video_->fitOnly() && !video_->selectingZoom() && !outline->isVisible()
            && !zoom()->isEnabled() && !action(Id::ZoomIn)->isEnabled() && !pad->isEnabled()
            && pad->mapPicture().isEmpty() && pad->preview().isNull() && !probe.pending()
            && !action(Id::SaveView1)->isEnabled()
            && !action(Id::RecallView2)->isEnabled(); }), "the direct renderer clears selection, navigation and saved-view actions");
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, end);
        video_->zoomSteps(4);
        video_->setZoomScale(4);
        video_->panBy({30, 30});
        video_->setSelectingZoom(true);
        require(fitted() && video_->framing() == initial && !video_->selectingZoom() && !video_->canUndoSelection()
            && !video_->beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey) && video_->fullViewOutline().isEmpty(),
            "direct rendering stays at fit and reports no stale crop or outline");
        for (const auto id : {Id::ZoomIn, Id::ZoomOut, Id::ResetView, Id::ZoomToSelection, Id::UndoSelection,
                              Id::HoldFullView, Id::ActualPixels})
            require(!action(id)->isEnabled(), "framing commands are disabled without a video texture");
        require(label("controlZoomValue")->text() == QStringLiteral("1.00×") && !button("controlCenter")->isEnabled()
            && !pad->isEnabled() && window_.findChild<QLabel *>("playerOsd")->text().contains(QStringLiteral("暂不可用")),
            "the controls and notification explain fit-only rendering");
        require(!direct.isNull() && action(Id::CaptureViewport)->isEnabled() && action(Id::CaptureSource)->isEnabled()
            && window_.findChild<CaptureService *>()->viewportImage() == direct
            && direct.save(output_.filePath("direct-fit.png")) && small_->grab().save(output_.filePath("direct-controls.png")),
            "the fitted frame remains available for capture");

        player_.setRendererReady(false);
        player_.setRendererReady(true);
        require(until([&] { return !video_->fitOnly() && player_.paused() && zoom()->isEnabled()
            && action(Id::ZoomToSelection)->isEnabled() && action(Id::ActualPixels)->isEnabled(); })
            && fitted() && !outline->isVisible(),
            "recovery retries allocation for the same video size without a stale outline");
        require(until([&] { return pad->isEnabled() && !pad->preview().isNull() && pad->mapOutline().isEmpty(); }),
                "the recovered renderer supplies a fresh whole image");
        draw();
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, end);
        require(video_->zoomScale() > 1 && video_->canUndoSelection(), "selection works after renderer recovery");
        action(Id::UndoSelection)->trigger();
        require(fitted(), "the first recovered selection can be undone");
        small_->close();
    }

    void savedViews()
    {
        using Slot = VideoWidget::ViewSlot;
        showSmall();
        tabs()->setCurrentIndex(1);
        // Settle the clock after the previous renderer recovery before a menu
        // runs its nested event loop and delivers any delayed position changes.
        player_.seek(4);
        require(until([&] { return player_.paused() && !player_.seekInProgress()
                && near(player_.position(), 4, .001) && video_->canUseSavedViews(); })
            && !video_->recallView(Slot::First) && !video_->recallView(Slot::Second),
            "both positions start empty on a paused video");
        auto *menu = window_.findChild<QMenu *>("pictureMenu");
        auto *actual = action(Id::ActualPixels);
        require(menu->actions().contains(actual) && actual->shortcuts().isEmpty()
            && button("controlActualPixels")->defaultAction() == actual && !actual->icon().isNull(),
            "Actual Pixels is shared by Picture and F7 and initially unbound");
        for (auto [id, name] : {std::pair{Id::SaveView1, "controlSaveView1"}, {Id::RecallView1, "controlRecallView1"},
                                 {Id::SaveView2, "controlSaveView2"}, {Id::RecallView2, "controlRecallView2"}}) {
            require(menu->actions().contains(action(id)) && button(name)->defaultAction() == action(id),
                    "the picture menu and F7 share each view action");
        }
        auto *save = button("controlSaveView1");
        auto *go = button("controlRecallView1");
        auto *saveSecond = button("controlSaveView2");
        auto *secondCard = button("controlRecallView2");
        auto *options = button("controlViewOptions1");
        auto *osd = window_.findChild<QLabel *>("playerOsd");
        require(save->isEnabled() && save->isVisible() && !go->isVisible() && !saveSecond->isVisible()
            && !secondCard->isVisible() && !options->isVisible() && !video_->savedViewGeometry(Slot::First),
                "an empty row has one save button");
        const auto time = player_.position();
        video_->restoreView(2, {.26, .46});
        const auto first = video_->grabFramebuffer();
        save->click();
        require(go->isEnabled() && go->isVisible() && go->isChecked() && !save->isVisible()
            && go->accessibleName().contains(QStringLiteral("左侧 · 2.00×")) && options->isVisible()
            && saveSecond->isVisible() && osd->text() == QStringLiteral("已保存位置 1"),
                "the first save shows a selected location, its menu and a second save button");
        require(!first.isNull() && video_->hasSavedView(Slot::First) && !video_->hasSavedView(Slot::Second),
                "saving a left crop only fills the first position");
        video_->restoreView(2, {.74, .53});
        require(!go->isChecked(), "a matching scale alone does not highlight the wrong position");
        video_->restoreView(8, {.74, .53});
        const auto second = video_->grabFramebuffer();
        action(Id::SaveView2)->trigger();
        require(first != second && video_->hasSavedView(Slot::Second) && secondCard->isVisible() && secondCard->isChecked()
            && !go->isChecked() && !saveSecond->isVisible() && secondCard->accessibleName().contains(QStringLiteral("右侧 · 8.00×")),
            "the shared action saves a different right crop at 8x");
        QSignalSpy recalled(action(Id::RecallView1), &QAction::triggered);
        bool menuShown = false;
        QTimer::singleShot(40, options, [&] {
            menuShown = options->menu()->isVisible();
            options->menu()->close();
        });
        QTest::mouseClick(options, Qt::LeftButton);
        require(until([&] { return menuShown; }) && recalled.isEmpty() && video_->grabFramebuffer() == second,
            "opening and dismissing a card menu does not recall or replace the view");
        require(small_->grab().save(output_.filePath("views.png")), "save F7 with both positions filled");
        QSignalSpy zoomChanges(video_, &VideoWidget::zoomChanged);
        for (int i = 0; i < 3; ++i) {
            require(video_->recallView(Slot::First) && zoom()->value() == 200
                && label("controlZoomValue")->text() == QStringLiteral("2.00×") && video_->grabFramebuffer() == first,
                "recall the first crop pixel for pixel and update the F7 readout");
            require(video_->recallView(Slot::Second) && zoom()->value() == 800
                && label("controlZoomValue")->text() == QStringLiteral("8.00×") && video_->grabFramebuffer() == second,
                "recall the second crop pixel for pixel and update the F7 readout");
        }
        require(zoomChanges.size() == 6, "each recall with a different scale emits a single zoom update");
        require(player_.paused() && player_.position() == time, "switching positions leaves the playback clock alone");
        auto *captures = window_.findChild<CaptureService *>();
        QSignalSpy invalidations(captures, &CaptureService::referenceInvalidated);
        const auto geometry = window_.frameGeometry();
        require(captures->pinReference(), "pin before changing the scale");
        actual->trigger();
        const auto native = video_->framing();
        require(native.picture.size() == native.displaySize && window_.frameGeometry() == geometry
            && video_->viewFocus() == QPointF(.74, .53) && zoom()->value() == qRound(100 * native.scale)
            && label("controlZoomValue")->text() == QStringLiteral("%1×").arg(native.scale, 0, 'f', 2)
            && player_.paused() && player_.position() == time && !captures->hasReference() && invalidations.size() == 1,
            "pixel zoom preserves focus, time and window while invalidating the old crop once");
        require(captures->pinReference(), "pin at actual size");
        button("controlActualPixels")->click();
        require(captures->hasReference() && invalidations.size() == 1 && native == video_->framing()
            && zoomChanges.size() == 7, "the same command preserves reference and exact scale");
        captures->clearReference();
        require(video_->recallView(Slot::First) && video_->grabFramebuffer() == first
            && video_->recallView(Slot::Second) && video_->grabFramebuffer() == second,
            "actual pixels preserves both saved positions");
        require(first.save(output_.filePath("position-1.png")) && second.save(output_.filePath("position-2.png")),
                "save both paused crops");
        video_->resetView();
        options->menu()->actions().first()->trigger();
        require(osd->text() == QStringLiteral("已替换位置 1"), "replacement has distinct feedback");
        action(Id::RecallView2)->trigger();
        require(video_->grabFramebuffer() == second, "replacing one position preserves the other");
        go->click();
        require(fitted() && player_.position() == time && player_.paused(), "F7 recalls without seeking or resuming");
        require(captures->pinReference(), "pin while removing a saved position");
        options->menu()->actions().last()->trigger();
        require(!video_->hasSavedView(Slot::First) && !video_->clearSavedView(Slot::First)
            && save->isVisible() && secondCard->isVisible() && !go->isVisible() && !options->isVisible()
            && !action(Id::RecallView1)->isEnabled() && action(Id::RecallView2)->isEnabled()
            && captures->hasReference(), "removal preserves the other slot and the pinned frame");
        save->click();
        require(captures->hasReference() && go->isChecked(), "saving the empty slot keeps the pinned frame");
        action(Id::RecallView2)->trigger();
        require(video_->grabFramebuffer() == second && !captures->hasReference(),
            "the second command still resolves to its original crop and invalidates a different reference");
        go->click();
        auto *pad = small_->findChild<FramingPad *>("controlPanPad");
        video_->setZoomScale(2);
        QTest::mousePress(pad, Qt::LeftButton, Qt::NoModifier, pad->mapOutline().center().toPoint());
        require(!save->isEnabled() && !go->isEnabled() && !options->isEnabled() && !actual->isEnabled()
            && !video_->clearSavedView(Slot::Second), "block changes while dragging the F7 pad");
        QTest::mouseRelease(pad, Qt::LeftButton);
        require(save->isEnabled() && go->isEnabled(), "release restores the saved view actions");
        video_->setSelectingZoom(true);
        require(!save->isEnabled() && !go->isEnabled() && !actual->isEnabled() && !video_->saveView(Slot::First)
            && !video_->recallView(Slot::Second), "selection blocks both operations");
        video_->setSelectingZoom(false);
        require(video_->beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey)
            && !actual->isEnabled() && !video_->saveView(Slot::First) && !video_->recallView(Slot::Second),
            "never change scale or store the temporary preview");
        video_->cancelFullViewPreview();
        video_->zoomSteps(1);
        require(!actual->isEnabled() && !go->isEnabled() && !video_->canUseSavedViews()
            && until([&] { return video_->canUseSavedViews() && go->isEnabled() && actual->isEnabled(); }),
                "wait for the end of animated zoom");
        const auto normal = window_.size();
        window_.resize(770, 560);
        for (int angle : {90, 180, 270, 0}) {
            action(Id::RotateNext)->trigger();
            require(until([&] { return player_.videoRotation() == angle && action(Id::RecallView2)->isEnabled(); }),
                    "wait for the new orientation before recalling");
            video_->resetView();
            action(Id::RecallView2)->trigger();
            const auto saved = video_->savedViewGeometry(Slot::Second);
            require(saved && saved->focus() == ViewGeometry::rotatedFocus({.74, .53}, angle) && secondCard->isChecked()
                && video_->zoomScale() == 8 && video_->viewFocus() == QPointF(.74, .53),
                    "restore the unrotated content point at every angle in a resized window");
        }
        window_.resize(normal);
        activate(&window_);
        action(Id::Fullscreen)->trigger();
        require(until([&] { return window_.isFullScreen() && video_->canUseSavedViews(); }), "saved views available fullscreen");
        video_->resetView();
        action(Id::RecallView2)->trigger();
        require(video_->zoomScale() == 8 && video_->viewFocus() == QPointF(.74, .53), "fullscreen preserves a saved focus");
        actual->trigger();
        require(window_.isFullScreen() && video_->framing().picture.size() == video_->framing().displaySize
            && video_->viewFocus() == QPointF(.74, .53), "actual pixels recomputes the scale without leaving fullscreen");
        action(Id::Fullscreen)->trigger();
        require(until([&] { return !window_.isFullScreen(); }), "leave fullscreen after recall");
        navigation();
        navigationImages();
        systemPalette();
        video_->clearSavedViews();
        video_->resetView();
        small_->close();
    }

    void systemPalette()
    {
        auto *theme = window_.findChild<Theme::Controller *>();
        const bool previous = theme->highContrast();
        theme->apply(true);
        tabs()->setCurrentIndex(1);
        auto *pin = button("controlPinReferenceFrame");
        require(until([&] { return pin->isEnabled() && video_->canUseSavedViews(); }),
            "the system palette keeps the picture controls available");
        video_->restoreView(2, {.25, .5});
        action(Id::SaveView1)->trigger();
        pin->click();
        auto *card = button("controlRecallView1");
        auto *current = button("controlCurrentFrame");
        require(until([&] {
            const auto bounds = [this](QWidget *widget) { return QRect(widget->mapTo(small_, QPoint()), widget->size()); };
            return current->isVisible() && current->isChecked() && card->isChecked()
                && bounds(pin).bottom() < bounds(current).top() && small_->rect().contains(bounds(current))
                && current->visibleRegion().boundingRect() == current->rect();
        })
            && small_->grab().save(output_.filePath("system-picture.png")), "save the picture page without the dark stylesheet");

        // Use two distinct colors so the check is independent of the user's Windows theme.
        const auto usesRole = [](QWidget *widget, QPalette::ColorRole role, QRect area) {
            auto palette = widget->palette();
            const auto paint = [&](QColor color) {
                palette.setColor(role, color);
                widget->setPalette(palette);
                return widget->grab(area).toImage();
            };
            const auto first = paint(Qt::magenta);
            const auto second = paint(Qt::cyan);
            return !first.isNull() && !second.isNull() && first != second;
        };
        const int half = card->height() / 2;
        require(usesRole(card, QPalette::ButtonText, QRect(3, half + 1, card->width() - 6, half - 5)),
            "the saved magnification uses system button text");
        require(usesRole(current, QPalette::Highlight, QRect(0, 0, current->width(), 4)),
            "the selected frame mode draws a system highlight along its edge");
        auto *pad = small_->findChild<FramingPad *>("controlPanPad");
        pad->setEnabled(false);
        require(usesRole(pad, QPalette::WindowText, pad->rect()), "the unavailable navigator uses system window text");
        pad->setEnabled(true);
        action(Id::ClearReferenceFrame)->trigger();
        tabs()->setCurrentIndex(0);
        theme->apply(previous);
    }

    void navigation()
    {
        showSmall();
        tabs()->setCurrentIndex(1);
        auto *pad = small_->findChild<FramingPad *>("controlPanPad");
        require(pad && pad->isVisible() && !button("controlPanMode") && !button("controlNavigationMode"),
                "the picture page has one navigator without mode switches");
        const auto time = player_.position();
        video_->resetView();
        NavigationProbe probe(*pad);
        require(until([&] { return !probe.pending() && !pad->preview().isNull(); }),
                "the navigator recovers after leaving fullscreen and resizing the video buffer");
        tabs()->setCurrentIndex(0);
        const auto before = probe.reads();
        const auto published = probe.published();
        probe.delayNext();
        require(!probe.pending() && pad->preview().isNull() && probe.players() == 1,
                "the playback page has no pending navigation work or retained image");
        tabs()->setCurrentIndex(1);
        require(until([&] { return pad->height() >= 112 && !pad->mapPicture().isEmpty(); })
            && pad->mapOutline().isEmpty(), "the map shows the fitted whole picture");
        require(until([&] { return probe.delayed(); }), "hold the first readback for an interleaved redraw");
        VideoBufferProbe::publishDuringRedraw(*video_, probe);
        require(!pad->preview().isNull() && !probe.pending() && probe.reads() == before + 1 && probe.published() == published + 1,
                "a same-frame redraw between readback and publish keeps the first paused thumbnail");
        const auto picture = pad->mapPicture();
        const auto corner = picture.topLeft().toPoint() - QPoint(2, 2);
        const auto target = (picture.topLeft() + QPointF(.8 * picture.width(), .5 * picture.height())).toPoint();
        QSignalSpy changed(video_, &VideoWidget::viewChanged);
        QTest::mouseClick(pad, Qt::LeftButton, Qt::NoModifier, corner);
        require(changed.isEmpty() && fitted(), "a map margin click never changes framing");
        QTest::mouseClick(pad, Qt::LeftButton, Qt::NoModifier, target);
        require(changed.size() == 1 && near(video_->viewFocus().x(), .8, .01) && video_->zoomScale() == 1,
                "click to center a detail even when no box is drawn");
        video_->restoreView(2, {.8, .5});
        const auto clipped = pad->mapOutline();
        require(!clipped.isEmpty() && near(clipped.right(), picture.right(), .001), "a clipped box ends at the picture edge");
        const auto prior = video_->framing();
        const auto press = clipped.center().toPoint() + QPoint(3, 0);
        QTest::mouseClick(pad, Qt::LeftButton, Qt::NoModifier, press);
        require(video_->framing() == prior && near(video_->viewFocus().x(), .8, .00001),
                "grabbing the clipped box away from its center does not recenter the main picture");
        QTest::mousePress(pad, Qt::LeftButton, Qt::NoModifier, press);
        require(!action(Id::SaveView1)->isEnabled() && !action(Id::RecallView2)->isEnabled(), "map drag blocks both saved-view operations");
        const auto right = press + QPoint(9, 0);
        dragMove(pad, right);
        require(video_->framing().picture.left() < prior.picture.left() && video_->zoomScale() == 2
            && near(pad->mapOutline().left(), clipped.left() + 9, .0001), "dragging the map box right moves the main picture left");
        const auto edge = right + QPoint(4 * pad->width(), 0);
        dragMove(pad, edge);
        const auto limit = video_->viewGeometry().topLeft();
        dragMove(pad, edge - QPoint(1, 0));
        require(near(video_->viewGeometry().topLeft().x() - limit.x(), video_->viewGeometry().frameSize().width() / picture.width(), .0001),
                "one pixel of reverse motion immediately leaves the pan limit");
        QTest::mouseRelease(pad, Qt::LeftButton, Qt::NoModifier, edge - QPoint(1, 0));

        video_->restoreView(8, {.5, .5});
        video_->panBy({-1e6, -1e6});
        const auto tiny = pad->mapOutline();
        const auto hit = (picture.bottomRight() - QPointF(3, 3)).toPoint();
        const auto atEdge = video_->framing();
        QTest::mousePress(pad, Qt::LeftButton, Qt::NoModifier, hit);
        require(tiny.width() < 2 && !tiny.contains(hit) && pad->mapOutline() == tiny && atEdge == video_->framing(),
                "an enlarged hit area leaves the tiny visible box unchanged");
        dragMove(pad, hit - QPoint(2, 2));
        QTest::mouseRelease(pad, Qt::LeftButton, Qt::NoModifier, hit - QPoint(2, 2));
        require(pad->mapOutline().width() > tiny.width(), "the narrowest corner can be dragged back into view");

        for (int stop = 0; stop < 4; ++stop) {
            activate(small_);
            video_->restoreView(4, {.5, .5});
            const auto center = pad->mapOutline().center().toPoint();
            QTest::mousePress(pad, Qt::LeftButton, Qt::NoModifier, center);
            dragMove(pad, center + QPoint(3, 0));
            const auto last = video_->framing();
            require(!video_->canUseSavedViews() && video_->viewFocus().x() > .5, "move before canceling navigation");
            if (stop == 0) QTest::keyClick(pad, Qt::Key_Escape);
            if (stop == 1) activate(&window_);
            if (stop == 2) { small_->close(); showSmall(); }
            if (stop == 3) { tabs()->setCurrentIndex(0); tabs()->setCurrentIndex(1); }
            require(until([&] { return video_->canUseSavedViews() && QWidget::mouseGrabber() != pad; }),
                    "Escape, deactivation, hide and tab change release the pointer");
            dragMove(pad, center + QPoint(-20, -10));
            QTest::mouseRelease(pad, Qt::LeftButton, Qt::NoModifier, center);
            require(video_->framing() == last, "cancel keeps the last valid position with no stale movement");
        }
        activate(small_);
        action(Id::RecallView2)->trigger();
        const auto saved = pad->mapOutline();
        require(!saved.isEmpty() && video_->zoomScale() == 8 && near(saved.center().x(), picture.left() + .74 * picture.width(), .01),
                "calling a saved position updates the map");
        require(small_->grab().save(output_.filePath("navigation.png")), "save the active navigator");
        pad->setFocus(Qt::TabFocusReason);
        QTest::keyClick(pad, Qt::Key_Right);
        require(pad->mapOutline().left() > saved.left(), "the right arrow moves the observation area right");
        button("controlCenter")->click();
        require(near(pad->mapOutline().center().x(), picture.center().x(), .01), "center moves the map back to the picture center");
        const auto centered = pad->mapOutline();
        video_->panBy({-12, 0});
        const auto moved = pad->mapOutline();
        require(moved.left() > centered.left() && video_->beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey)
            && pad->mapOutline().isEmpty(), "main pan and full preview both update the map");
        video_->cancelFullViewPreview();
        require(pad->mapOutline() == moved, "releasing full preview restores the box");
        QWheelEvent wheel(press, pad->mapToGlobal(press), {}, {0, -120}, Qt::NoButton,
            Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(pad, &wheel);
        require(wheel.isAccepted() && until([&] { return video_->canUseSavedViews() && pad->mapOutline().width() > moved.width(); }),
                "wheel zoom still works over the map");
        tabs()->setCurrentIndex(0);
        require(!pad->isVisible() && pad->preview().isNull() && player_.paused() && player_.position() == time,
                "returning to Playback preserves the paused frame and releases the map");
    }

    void navigationImages()
    {
        auto *pad = small_->findChild<FramingPad *>("controlPanPad");
        NavigationProbe probe(*pad);
        const auto ready = [&] { return !pad->preview().isNull() && !probe.pending(); };
        video_->resetView();
        QTest::qWait(100);
        const auto initial = probe.reads();
        require(initial && !probe.pending() && pad->preview().isNull(), "the playback tab releases the image and cancels work");
        tabs()->setCurrentIndex(1);
        require(until(ready) && probe.reads() == initial + 1, "restore a paused map on the picture tab");
        const auto image = pad->preview();
        const auto color = image.pixelColor(image.width() / 8, image.height() / 20);
        require(image.size() == QSize(384, 216) && color.red() > 180 && color.green() < 100 && color.blue() < 100,
                "the small framebuffer keeps the top-left red corner in its display orientation");
        require(image.save(output_.filePath("map-image.png")), "save the thumbnail without overlays");
        const auto time = player_.position();
        const auto hits = probe.hits();
        action(Id::ActualPixels)->trigger();
        require(video_->framing().picture.size() == video_->framing().displaySize
            && pad->mapOutline().isEmpty(), "a smaller native picture fits the map without a crop");
        for (int i = 0; i < 8; ++i) {
            video_->setZoomScale(2 + i * .5);
            const auto press = pad->mapOutline().center().toPoint();
            QTest::mousePress(pad, Qt::LeftButton, Qt::NoModifier, press);
            for (int j = 1; j <= 10; ++j) dragMove(pad, press + QPoint((i % 2 ? -1 : 1) * j, 0));
            QTest::mouseRelease(pad, Qt::LeftButton, Qt::NoModifier, press + QPoint((i % 2 ? -1 : 1) * 10, 0));
            action(i % 2 ? Id::RecallView2 : Id::RecallView1)->trigger();
            QTest::qWait(25);
        }
        QTest::qWait(200);
        require(probe.reads() == initial + 1 && probe.hits() > hits && pad->preview() == image && player_.position() == time,
                "80 moves, zooms, saved positions and idle time reuse the same paused image");
        require(small_->grab().save(output_.filePath("navigation-paused.png")), "save F7 with the paused picture and box");
        const auto current = probe.reads();
        player_.frameStep();
        require(until([&] { return player_.position() > time && ready() && probe.reads() > current; }),
                "stepping refreshes the paused navigation image");
        QTest::qWait(160);
        require(probe.reads() == current + 1, "a single forward step yields one new thumbnail");
        player_.setPaused(false);
        require(until([&] { return !player_.paused() && pad->preview().isNull(); }), "playing shows only the location diagram");
        const auto playing = probe.reads();
        const auto playingRequests = probe.requests();
        QTest::qWait(400);
        require(probe.reads() == playing && playingRequests == probe.requests()
            && !probe.pending() && !pad->mapOutline().isEmpty(),
                "playback has no periodic readback");
        require(small_->grab().save(output_.filePath("navigation-playing.png")), "save F7 with the playing diagram");
        player_.setPaused(true);
        require(until([&] { return player_.paused() && ready(); }), "a new pause supplies a new preview");
        tabs()->setCurrentIndex(0);
        const auto hidden = probe.reads();
        const auto before = player_.position();
        player_.frameStep();
        require(until([&] { return player_.position() > before; }), "step with the map tab hidden");
        QTest::qWait(150);
        require(probe.reads() == hidden && !probe.pending() && pad->preview().isNull(), "hidden tab cannot refresh");
        tabs()->setCurrentIndex(1);
        require(until(ready) && probe.reads() == hidden + 1, "reopen on the new paused frame");
        small_->close();
        const auto closed = probe.reads();
        player_.seek(time);
        require(until([&] { return !player_.seekInProgress() && near(player_.position(), time, .05); }),
                "restore the paused position with F7 closed");
        QTest::qWait(150);
        require(probe.reads() == closed && !probe.pending() && pad->preview().isNull() && probe.players() == 1,
                "closing F7 releases the thumbnail with no extra playback instance");
        QFile report(output_.filePath("navigation.json"));
        require(probe.accountedFor(), "hidden navigation has no unaccounted requests");
        auto counters = probe.counters();
        counters["readsBefore80Moves"] = qint64(initial + 1);
        counters["readsAfter80Moves"] = qint64(current);
        counters["readsAfterForwardStep"] = qint64(playing);
        counters["readsAfterHiddenStep"] = qint64(hidden);
        counters["readsBeforeHiddenSeek"] = qint64(closed);
        const auto json = QJsonDocument(counters).toJson();
        require(report.open(QIODevice::WriteOnly) && report.write(json) == json.size(), "record navigation counters");
        showSmall();
        tabs()->setCurrentIndex(0);
    }

    void selectDetail()
    {
        auto *menu = window_.findChild<QMenu *>("pictureMenu");
        auto *select = action(Id::ZoomToSelection);
        auto *undo = action(Id::UndoSelection);
        auto *undoButton = button("controlUndoSelection");
        require(menu->actions().contains(undo) && undoButton->defaultAction() == undo && !undo->isEnabled()
            && !undoButton->icon().isNull(), "the picture menu and F7 share the initially disabled selection undo");
        auto *outline = window_.findChild<QWidget *>("viewOutline");
        video_->resetView();
        const auto before = video_->framing();
        const double time = player_.position();
        menu->popup(video_->mapToGlobal(QPoint(20, 20)));
        require(until([&] { return menu->isVisible(); }), "open the picture menu");
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(select).center());
        require(until([&] { return video_->selectingZoom() && !menu->isVisible(); }),
                "select a region from the picture menu");
        const QPoint center(video_->width() / 2, video_->height() / 2);
        const QPoint start(10, center.y() / 2);
        const QPoint end(center.x(), center.y() * 3 / 2);
        QSignalSpy changes(video_, &VideoWidget::viewChanged);
        QTest::mousePress(video_, Qt::LeftButton, Qt::NoModifier, start);
        dragMove(video_, end);
        require(outline->isVisible() && changes.isEmpty() && video_->framing() == before,
                "only the selection outline changes while dragging from the left margin");
        require(video_->parentWidget()->grab(video_->geometry()).save(output_.filePath("selecting.png")),
                "save the selection outline on the rotated picture");
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, end);
        require(changes.size() == 1 && !outline->isVisible() && !select->isChecked()
            && near(video_->zoomScale(), 2, .01) && (video_->viewFocus() - QPointF(.5, .75)).manhattanLength() < .005,
            "release centers the left half of the rotated picture once, excluding the margin");
        require(video_->grabFramebuffer().save(output_.filePath("selected.png")), "save the selected detail");
        const auto first = video_->framing();
        const auto firstFocus = video_->viewFocus();
        const auto selectAround = [&](QPoint point) {
            select->trigger();
            QTest::mousePress(video_, Qt::LeftButton, Qt::NoModifier, point + QPoint(25, 20));
            QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, point - QPoint(25, 20));
        };
        selectAround(center);
        require(video_->zoomScale() == 8 && video_->canUndoSelection(), "a second selection replaces the undo target");
        require(video_->beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey), "temporarily inspect the whole frame");
        video_->cancelFullViewPreview();
        select->trigger();
        QTest::mouseClick(video_, Qt::LeftButton);
        select->trigger();
        video_->cancelInput();
        selectAround(center);
        require(undoButton->isEnabled(), "selection undo is enabled in F7");
        undoButton->click();
        require(!video_->canUndoSelection() && !undo->isEnabled() && video_->framing() == first && video_->viewFocus() == firstFocus,
                "undo returns to the first detail after preview, cancellation, a click and a no-op");
        video_->undoSelection();
        require(video_->framing() == first, "there is no second undo");
        video_->setZoomScale(8);
        const auto oldFocus = video_->viewFocus();
        selectAround(center + QPoint(40, -35));
        require(video_->zoomScale() == 8 && video_->viewFocus() != oldFocus, "at 8x a reverse selection recenters");
        changes.clear();
        selectAround(center);
        require(changes.isEmpty() && player_.paused() && near(player_.position(), time, .001),
                "a centered selection at 8x leaves the view and paused frame untouched");
        undo->trigger();
        require(video_->zoomScale() == 8 && video_->viewFocus() == oldFocus && !video_->canUndoSelection(),
                "undo also restores a same-scale recentering at 8x");
        video_->resetView();

        auto *undoSeek = action(Id::UndoSeek);
        for (bool seekFirst : {true, false}) {
            const auto origin = player_.position();
            player_.seekFrom(origin + 3, origin);
            require(until([&] { return !player_.seekInProgress() && undoSeek->isEnabled()
                && near(player_.position(), origin + 3); }), "record a seek before changing the view");
            action(Id::SaveView1)->trigger();
            selectAround(center);
            action(Id::SaveView2)->trigger();
            const auto selectedView = video_->framing();
            action(Id::ActualPixels)->trigger();
            require(undo->isEnabled() && undoSeek->isEnabled() && video_->framing().picture.size() == video_->framing().displaySize,
                    "actual pixels leaves both independent undo records intact");
            action(Id::RecallView1)->trigger();
            require(fitted() && undo->isEnabled() && undoSeek->isEnabled(), "recall does not consume either undo record");
            action(Id::RecallView2)->trigger();
            require(video_->framing() == selectedView, "return to the selection at the current time");
            require(undo->isEnabled() && undoSeek->isEnabled(), "both independent undo actions are enabled");
            const auto detail = video_->framing();
            const auto returnInTime = [&] {
                undoSeek->trigger();
                require(until([&] { return !player_.seekInProgress() && !undoSeek->isEnabled()
                    && near(player_.position(), origin); }), "undo the seek and return to the paused time");
            };
            if (seekFirst) {
                returnInTime();
                require(undo->isEnabled() && video_->framing() == detail, "seek undo preserves selection undo and framing");
            }
            undo->trigger();
            require(video_->framing() == before && !undo->isEnabled() && undoSeek->isEnabled() != seekFirst
                && near(player_.position(), seekFirst ? origin : origin + 3), "selection undo leaves seek history and time untouched");
            if (!seekFirst) returnInTime();
        }
        selectAround(center);
        QTest::keyClick(video_, Qt::Key_R);
        require(fitted() && undo->isEnabled(), "R still fits the video without consuming selection undo");
        action(Id::RecallView2)->trigger();
        require(!fitted() && undo->isEnabled(), "R retains the saved selection and its independent undo");
        video_->resetView();
    }

    void framing()
    {
        window_.resize(820, 680);
        action(Id::RotateNext)->trigger();
        require(until([&] { return player_.videoRotation() == 90 && zoom()->isEnabled(); }), "rotate the paused frame before framing");
        showSmall();
        tabs()->setCurrentIndex(1);
        const double time = player_.position();
        const auto identity = player_.playbackIdentity();
        auto *pad = small_->findChild<FramingPad *>("controlPanPad");
        auto *select = button("controlZoomToSelection");
        auto *region = action(Id::ZoomToSelection);
        require(select->defaultAction() == region && !select->icon().isNull() && select->isEnabled()
            && window_.findChild<QMenu *>("pictureMenu")->actions().contains(region),
            "the picture menu and F7 share the zoom selection action");
        require(until([&] { return select->isVisible() && select->isEnabled() && video_->canCapture(); }),
                "the selection button is ready");
        QTest::mouseClick(select, Qt::LeftButton);
        require(until([&] { return video_->hasFocus() && video_->selectingZoom(); }),
                "the video has focus after clicking selection in F7");
        require(video_->selectingZoom() && select->isChecked() && video_->cursor().shape() == Qt::CrossCursor,
                "selection remains armed when focus returns from F7");
        QTest::mouseClick(video_, Qt::LeftButton);
        require(!region->isChecked() && !video_->selectingZoom() && video_->cursor().shape() != Qt::CrossCursor,
                "a click consumes the one-shot selection and restores the cursor");
        selectDetail();
        activate(small_);
        button("controlFit")->click();
        require(fitted() && pad->isEnabled() && pad->mapOutline().isEmpty(), "the navigator is available at fit");
        const auto padCenter = pad->rect().center();
        const auto nudge = [&](Qt::Key key) {
            pad->setFocus(Qt::TabFocusReason);
            QTest::keyClick(pad, key);
        };
        const auto moveBothAxes = [&] {
            const auto start = video_->viewGeometry().topLeft();
            nudge(Qt::Key_Right);
            nudge(Qt::Key_Up);
            return video_->viewGeometry().topLeft() == start + QPointF(-1, 1);
        };
        require(moveBothAxes() && video_->zoomScale() == 1, "a focused map nudges both axes at fit");
        button("controlFit")->click();
        const auto wheelPad = [&](QPoint angle, QPoint pixels = {}) {
            QWheelEvent wheel(padCenter, pad->mapToGlobal(padCenter), pixels, angle, Qt::NoButton,
                Qt::NoModifier, Qt::NoScrollPhase, false);
            wheel.setAccepted(false);
            QApplication::sendEvent(pad, &wheel);
            return wheel.isAccepted();
        };
        require(wheelPad({0, 120}) && until([&] { return near(video_->zoomScale(), 1.3225, .0001)
            && zoom()->value() == 132; }), "scrolling the pad zooms from fit and updates the slider");
        require(wheelPad({}, {0, -120}) && until([&] { return near(video_->zoomScale(), 1.15, .0001); }),
            "pixel-based wheel input zooms out on the same pad in standard mode");
        button("controlFit")->click();
        button("controlZoomIn")->click();
        require(until([&] { return near(video_->zoomScale(), 1.15, .0001) && zoom()->value() == 115; }),
                "zoom plus uses the same 15 percent step as the main view");
        button("controlZoomOut")->click();
        require(until([&] { return near(video_->zoomScale(), 1, .0001); }), "zoom minus returns to 1×");
        button("controlZoomOut")->click();
        require(until([&] { return near(video_->zoomScale(), 1 / 1.15, .0001) && zoom()->value() == 87; }),
            "zoom minus continues below fit");
        require(zoom()->minimum() == 10 && zoom()->maximum() == 800, "zoom slider covers 0.1× to 8×");
        zoom()->setValue(10);
        require(video_->zoomScale() == .1 && label("controlZoomValue")->text() == QStringLiteral("0.10×")
            && moveBothAxes(), "the map can nudge even a reduced picture at minimum zoom");
        button("controlCenter")->click();
        require(video_->zoomScale() == .1 && video_->viewFocus() == QPointF(.5, .5), "Center retains 0.1×");
        button("controlFit")->click();
        zoom()->setFocus(Qt::TabFocusReason);
        for (int i = 0; i < 12; ++i) QTest::keyClick(zoom(), Qt::Key_PageUp);
        require(video_->zoomScale() == 4 && video_->viewFocus() == QPointF(.5, .5)
            && label("controlZoomValue")->text() == QStringLiteral("4.00×"), "slider zooms from 1× to 4× around the main viewport center");
        nudge(Qt::Key_Right);
        require(video_->viewFocus().y() < .5, "the right key moves the observation area right after rotation");
        const double startY = video_->viewFocus().y();
        QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier, QString(), true);
        QApplication::sendEvent(pad, &repeat);
        require(video_->viewFocus().y() < startY, "keyboard auto-repeat moves the observation area continuously");
        video_->panBy({2.0 * video_->width(), 0});
        const auto limit = video_->viewGeometry().topLeft();
        nudge(Qt::Key_Left);
        require(video_->viewGeometry().topLeft() == limit, "an outward key at the limit has no effect");
        nudge(Qt::Key_Right);
        require(video_->viewGeometry().topLeft() == limit - QPointF(1, 0), "the reverse key immediately leaves the edge");

        button("controlCenter")->click();
        nudge(Qt::Key_Right);
        const auto beforeDrag = video_->viewFocus();
        ViewGeometry expected;
        expected.setSizes(video_->size(), QSizeF(540, 960));
        expected.setFocus(4, {1 - beforeDrag.y(), beforeDrag.x()});
        const QPointF marker(.55, 212.0 / 540);
        const auto press = pad->mapOutline().center().toPoint();
        const auto delta = ViewGeometry::rotatedFocus(marker, 90) - expected.focus();
        const auto finish = press + QPointF(delta.x() * pad->mapPicture().width(), delta.y() * pad->mapPicture().height());
        QTest::mousePress(pad, Qt::LeftButton, Qt::NoModifier, press);
        require(pad->cursor().shape() == Qt::ClosedHandCursor, "the map grabs the visible box");
        dragMove(pad, finish);
        QMouseEvent release(QEvent::MouseButtonRelease, finish, pad->mapToGlobal(finish), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(pad, &release);
        require((video_->viewFocus() - marker).manhattanLength() < .005, "keyboard and map drag center the rotated marker");
        const QImage frame = video_->grabFramebuffer();
        const QColor color = frame.pixelColor(frame.rect().center());
        require(color.red() > 190 && color.green() > 55 && color.green() < 175 && color.blue() < 125, "center pixel shows the orange fixture marker");
        require(frame.save(output_.filePath("marker-centered.png")) && small_->grab().save(output_.filePath("framing.png")), "save the centered frame and framing controls");
        const auto endedDrag = video_->viewFocus();
        dragMove(pad, press + QPoint(25, 15));
        require(video_->viewFocus() == endedDrag, "motion after mouse release is ignored");
        button("controlCenter")->click();
        require(video_->zoomScale() == 4 && video_->viewFocus() == QPointF(.5, .5) && player_.videoRotation() == 90, "Center retains 4× and the rotation");
        button("controlFit")->click();
        require(video_->zoomScale() == 1 && video_->viewFocus() == QPointF(.5, .5) && player_.videoRotation() == 90
            && player_.paused() && near(player_.position(), time, .001) && player_.playbackIdentity() == identity,
            "Fit keeps the rotation and the same paused frame");

        syncAndCancel();
    }

    void syncAndCancel()
    {
        auto *pad = small_->findChild<FramingPad *>("controlPanPad");
        action(Id::FeatureMode)->trigger();
        activate(&window_);
        video_->setFocus();
        const QPointF origin = video_->rect().center();
        QWheelEvent wheel(origin, video_->mapToGlobal(origin.toPoint()), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(video_, &wheel);
        require(until([&] { return near(video_->zoomScale(), 1.15, .0001) && zoom()->value() == 115; }), "small window follows a wheel zoom in the main view");
        QTest::keyClick(video_, Qt::Key_R);
        require(zoom()->value() == 100 && pad->isEnabled(), "main reset keeps panning available at fit");
        zoom()->setValue(275);
        window_.resize(660, 690);
        require(until([&] { return video_->canPanBy({1, 0}); }), "narrow viewport allows horizontal panning");
        window_.resize(1100, 690);
        require(until([&] { return video_->framing().picture.width() < video_->framing().viewportPixels.width(); })
            && video_->canPanBy({1, 0}) && video_->canPanBy({0, 1}) && zoom()->value() == 275,
            "a picture narrower than the viewport can still pan in both axes");
        window_.resize(720, 690);
        require(until([&] { return video_->canPanBy({1, 0}); }), "narrow viewport keeps horizontal panning");
        const QPoint mainPoint = video_->rect().center();
        QTest::mousePress(video_, Qt::LeftButton, Qt::NoModifier, mainPoint);
        dragMove(video_, mainPoint + QPoint(300, 0));
        require(video_->framing().picture.left() > 0 && video_->canPanBy({1, 0}), "a main-view drag can expose a margin");
        const QPoint edge = mainPoint + QPoint(2 * video_->width(), 0);
        dragMove(video_, edge);
        const auto edgeBox = pad->mapOutline();
        require(!video_->canPanBy({1, 0}) && video_->canPanBy({-1, 0}) && !edgeBox.isEmpty(),
                "main-view drag reaches the visible edge in the navigator");
        const auto reverse = edge - QPoint(6, 0);
        dragMove(video_, reverse);
        require(pad->mapOutline().width() > edgeBox.width(), "reversing a drag moves the picture immediately after overshooting the edge");
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, reverse);

        activate(small_);
        button("controlCenter")->click();
        zoom()->setValue(400);
        pad->setFocus(Qt::TabFocusReason);
        QTest::keyClick(pad, Qt::Key_Right);
        const auto afterNudge = video_->viewFocus();
        activate(&window_);
        video_->setFocus();
        const auto target = player_.position() + session_.preferences().seekSmallSeconds;
        QTest::keyClick(video_, Qt::Key_Right);
        require(!pad->hasFocus() && until([&] { return !player_.seekInProgress() && near(player_.position(), target); })
            && video_->viewFocus() == afterNudge, "right seeks without moving the map after focus returns to the player");

        activate(small_);
        button("controlCenter")->click();
        QTest::mousePress(pad, Qt::LeftButton);
        small_->close();
        showSmall();
        const auto afterHide = video_->viewFocus();
        dragMove(pad, pad->rect().center() + QPoint(30, 25));
        QTest::mouseRelease(pad, Qt::LeftButton);
        require(video_->viewFocus() == afterHide, "hiding cancels an in-progress pad drag");

        tabs()->setCurrentIndex(0);
        button("controlSetA")->click();
        seekWith(button("controlForwardSmall"), 3);
        button("controlSetB")->click();
        require(until([&] { return player_.loopActive() && loopTime("controlSetA") != QStringLiteral("—")
            && loopTime("controlSetB") != QStringLiteral("—"); }), "both loop markers are set before switching media");
        tabs()->setCurrentIndex(1);
        QTest::mousePress(pad, Qt::LeftButton, Qt::NoModifier, pad->mapOutline().center().toPoint());
        require(QWidget::mouseGrabber() == pad, "the map is dragging before the file switch");
        queue_->play(ids_[1]);
        require(QWidget::mouseGrabber() != pad && until([&] { return player_.itemId() == ids_[1] && player_.canSeek(); })
            && !zoom()->isEnabled() && !pad->isEnabled() && emptyLoop(), "switching to audio cancels the gesture and clears framing and loop state");
        require(!button("controlFullView")->isEnabled() && !action(Id::HoldFullView)->isEnabled(),
                "audio leaves both hold-to-fit inputs disabled");
        require(!action(Id::ZoomToSelection)->isEnabled() && !button("controlZoomToSelection")->isEnabled()
            && !action(Id::ActualPixels)->isEnabled() && !button("controlActualPixels")->isEnabled(),
                "audio disables selection and actual pixels in both windows");
        require(!video_->hasSavedView(VideoWidget::ViewSlot::First) && !video_->hasSavedView(VideoWidget::ViewSlot::Second),
                "saved views do not persist across processes");
        require(!action(Id::UndoSelection)->isEnabled() && !video_->canUndoSelection(), "switching files clears selection undo");
        auto *play = button("controlPlayPause");
        require(!play->isVisible(), "the framing tab has no shared playback row");
        tabs()->setCurrentIndex(0);
        require(play->isVisible() && play->isEnabled(), "the playback icon is available for audio");
        play->click();
        require(until([&] { return player_.paused(); }), "audio pauses using the playback tab");
        require(button("controlForwardSmall")->isEnabled() && button("controlRateMore")->isEnabled(), "seek and speed remain available for seekable audio");
        QTest::mouseRelease(pad, Qt::LeftButton);
        queue_->play(ids_[0]);
        require(until([&] { return player_.itemId() == ids_[0] && zoom()->isEnabled() && QWidget::mouseGrabber() != pad; }), "video framing controls recover on the next video");
    }

    bool fitted() const { return video_->zoomScale() == 1 && video_->viewFocus() == QPointF(.5, .5); }

    void bindFramingShortcuts()
    {
        bool editorWorked = false;
        QSignalSpy actual(action(Id::ActualPixels), &QAction::triggered);
        QSignalSpy compare(action(Id::CompareFrames), &QAction::triggered);
        const auto type = [&](QLineEdit *edit) {
            edit->clear();
            edit->setFocus();
            QTest::keyClicks(edit, "wzy");
            for (const auto index : {4, 5}) QTest::keyClick(edit, viewBindings[index].key, viewModifiers);
            return edit->text() == "wzy" && actual.isEmpty() && compare.isEmpty()
                && !video_->fullViewPreviewActive() && !video_->selectingZoom() && video_->zoomScale() == 8;
        };
        QTimer::singleShot(0, &window_, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            qobject_cast<SettingsDialog *>(dialog)->showPage(SettingsPage::Shortcuts);
            auto *filter = dialog->findChild<QLineEdit *>("shortcutFilter");
            filter->setFocus();
            QTest::keyClick(filter, Qt::Key_W);
            const bool filterWorked = filter->text() == "w" && video_->zoomScale() == 8;
            filter->setText(QStringLiteral("按住看全图"));
            auto *table = dialog->findChild<QTableWidget *>("shortcutTable");
            auto *first = dialog->findChild<QKeySequenceEdit *>("shortcutFirst");
            auto *second = dialog->findChild<QKeySequenceEdit *>("shortcutSecond");
            if (table->rowCount() == 1 && first->keySequence().isEmpty()) {
                first->setFocus();
                QTest::keyClick(first, Qt::Key_W);
                second->setFocus();
                QTest::keyClick(second, Qt::Key_J, Qt::ControlModifier);
                dialog->findChild<QPushButton *>("setBindingButton")->click();
                const auto bind = [&](Id id, Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
                    filter->setText(action(id)->text());
                    if (table->rowCount() != 1 || !first->keySequence().isEmpty()) return false;
                    first->setFocus();
                    QTest::keyClick(first, key, modifiers);
                    dialog->findChild<QPushButton *>("setBindingButton")->click();
                    return true;
                };
                bool bound = bind(Id::ZoomToSelection, Qt::Key_Z) && bind(Id::UndoSelection, Qt::Key_U);
                for (const auto [id, key] : viewBindings) bound &= bind(id, key, viewModifiers);
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
                editorWorked = bound && filterWorked && video_->zoomScale() == 8;
                editorWorked &= type(filter);
            }
            dialog->reject();
        });
        action(Id::Settings)->trigger();
        require(editorWorked && action(Id::HoldFullView)->shortcuts() == QList<QKeySequence>{
            QKeySequence(Qt::Key_W), QKeySequence(Qt::CTRL | Qt::Key_J)}, "settings records both bindings and keeps the filter editable");
        bool fileWorked = false;
        QTimer::singleShot(100, &window_, [&] {
            auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            if (auto *edit = dialog->findChild<QLineEdit *>("fileNameEdit")) fileWorked = type(edit);
            dialog->reject();
        });
        action(Id::Open)->trigger();
        require(fileWorked, "the file name editor keeps text and ignores the new video bindings");
    }

    void fullViewPreview()
    {
        const QPointF focus(.525, .432);
        auto *hold = button("controlFullView");
        require(action(Id::HoldFullView)->shortcuts().isEmpty() && action(Id::ResetView)->shortcut() == QKeySequence(Qt::Key_R),
                "hold-to-fit is unbound by default and R is still the one-shot fit");
        player_.seek(30.24);
        player_.setPaused(true);
        require(until([&] { return player_.paused() && !player_.seekInProgress() && near(player_.position(), 30.24, .001); }),
                "settle on one marked frame at 30.24 seconds");
        tabs()->setCurrentIndex(1);
        activate(small_);
        zoom()->setValue(800);
        video_->restoreView(8, focus);
        const auto unchanged = [&] {
            return video_->zoomScale() == 8 && (video_->viewFocus() - focus).manhattanLength() < .00001;
        };
        const auto samePausedFrame = [&] {
            return player_.paused() && near(player_.position(), 30.24, .001) && player_.videoRotation() == 90;
        };
        const auto markerVisible = [this](const QImage &image, double scale, QPointF center) {
            ViewGeometry framing;
            framing.setSizes(video_->size(), QSizeF(540, 960));
            framing.setFocus(scale, {1 - center.y(), center.x()});
            const QPointF point = framing.topLeft() + QPointF((1 - 212.0 / 540) * framing.frameSize().width(),
                                                            .55 * framing.frameSize().height());
            const QPoint pixel(qRound(point.x() * image.width() / video_->width()),
                               qRound(point.y() * image.height() / video_->height()));
            if (!image.rect().contains(pixel)) return false;
            const auto color = image.pixelColor(pixel);
            return color.red() > 190 && color.green() > 55 && color.green() < 175 && color.blue() < 125;
        };
        const auto before = video_->grabFramebuffer();
        require(hold->isEnabled() && samePausedFrame() && markerVisible(before, 8, focus),
                "the off-center orange marker is visible on the rotated 8× crop");
        action(Id::PinReferenceFrame)->trigger();
        auto *reference = action(Id::ToggleReferenceFrame);
        require(reference->isEnabled(), "the paused crop can be compared before a hold");
        require(hold->text() == QStringLiteral("预览全图") && hold->toolTip().contains(QStringLiteral("按住")),
                "the full-frame button explains click and hold");
        const auto *osd = window_.findChild<QLabel *>("playerOsd");
        const auto preview = [&] {
            QTest::mouseClick(hold, Qt::LeftButton);
            require(fitted() && video_->fullViewPreviewActive() && hold->isDown()
                && hold->text() == QStringLiteral("返回原位") && osd->isVisible()
                && osd->text() == QStringLiteral("返回原位置 · 8.00×") && samePausedFrame(),
                "a short click keeps the preview with a clear return action and the original scale");
        };
        QSignalSpy changes(video_, &VideoWidget::viewChanged);
        preview();
        QTest::mouseClick(hold, Qt::LeftButton);
        require(changes.size() == 2 && unchanged() && !hold->isDown() && hold->text() == QStringLiteral("预览全图")
            && video_->grabFramebuffer() == before, "a second click returns exactly once to the paused pixels");
        preview();
        QTest::keyClick(hold, Qt::Key_Escape);
        require(unchanged() && !video_->fullViewPreviewActive(), "Escape returns from a latched preview");
        preview();
        tabs()->setCurrentIndex(0);
        require(unchanged() && !video_->fullViewPreviewActive(), "changing pages returns from a latched preview");
        tabs()->setCurrentIndex(1);
        preview();
        button("controlCenter")->setFocus();
        require(unchanged() && !video_->fullViewPreviewActive(), "moving keyboard focus dismisses the latched preview");
        QTest::mousePress(hold, Qt::LeftButton);
        QEvent lost(QEvent::UngrabMouse);
        QApplication::sendEvent(hold, &lost);
        QTest::mouseRelease(hold, Qt::LeftButton);
        require(unchanged() && !video_->fullViewPreviewActive(), "lost capture and late release cannot latch a preview");
        preview();
        QTest::mouseDClick(hold, Qt::LeftButton);
        QTest::mouseRelease(hold, Qt::LeftButton);
        require(unchanged() && !video_->fullViewPreviewActive(), "the second press of a double click returns only once");
        QTest::mousePress(hold, Qt::LeftButton);
        const auto full = video_->grabFramebuffer();
        require(fitted() && hold->isDown() && zoom()->value() == 100 && markerVisible(full, 1, {.5, .5})
            && samePausedFrame(), "press shows the full rotated picture and keeps the paused frame");
        auto *outline = window_.findChild<QWidget *>("viewOutline");
        const auto bounds = video_->fullViewOutline();
        require(outline && outline->isVisible() && outline->geometry() == video_->geometry()
            && outline->testAttribute(Qt::WA_TransparentForMouseEvents) && !bounds.isEmpty(),
            "the full-view outline sits above the video and lets input through");
        const auto composed = video_->parentWidget()->grab(video_->geometry());
        require(composed.save(output_.filePath("full-view-outline.png")), "save the displayed outline");
        require(!reference->isEnabled() && (!osd->isVisible() || osd->property("kind") != "zoom")
            && near(bounds.width() * 8, video_->width(), .001) && near(bounds.height() * 8, video_->height(), .001),
            "the full view identifies the 8x viewport and hides stale zoom feedback");
        require(before.save(output_.filePath("before-hold.png")) && full.save(output_.filePath("during-hold.png"))
            && small_->grab().save(output_.filePath("hold-control.png")), "save the rotated crop, full picture and held control");
        dragMove(hold, {-8, -8});
        QTest::qWait(360);
        require(fitted(), "pointer motion outside the button keeps the preview until release");
        QTest::mouseRelease(hold, Qt::LeftButton);
        const auto restored = video_->grabFramebuffer();
        require(unchanged() && outline->isHidden() && zoom()->value() == 800 && samePausedFrame() && restored == before
            && restored.save(output_.filePath("after-hold.png")), "mouse release restores the exact paused crop");
        require(reference->isEnabled(), "the original reference survives the temporary view");
        reference->trigger();
        require(reference->isChecked(), "the reference can be displayed again");
        action(Id::ClearReferenceFrame)->trigger();

        bindFramingShortcuts();
        activate(small_);
        hold->setFocus();
        QSignalSpy save(action(Id::SaveView1), &QAction::triggered);
        QTest::keyClick(hold, viewBindings[0].key, viewModifiers);
        require(save.isEmpty() && hold->hasFocus(), "video shortcuts leave a focused F7 control alone");
        activate(&window_);
        video_->setFocus();
        const auto useBinding = [&](int index) {
            const auto [id, key] = viewBindings[index];
            auto *command = action(id);
            QSignalSpy calls(command, &QAction::triggered);
            QTest::keyPress(video_, key, viewModifiers);
            QKeyEvent repeat(QEvent::KeyPress, key, viewModifiers, {}, true);
            QApplication::sendEvent(video_, &repeat);
            QTest::keyRelease(video_, key, viewModifiers);
            require(calls.size() == 1 && !command->autoRepeat() && video_->hasFocus()
                && command->toolTip().contains(command->shortcut().toString(QKeySequence::NativeText)),
                "a configured view shortcut fires once, ignores repeat and retains video focus");
        };
        useBinding(0);
        useBinding(4);
        require(video_->framing().picture.size() == video_->framing().displaySize, "custom key reaches actual pixels");
        action(Id::PinReferenceFrame)->trigger();
        useBinding(5);
        require(action(Id::CompareFrames)->isChecked(), "custom key enters comparison");
        useBinding(5);
        require(!action(Id::CompareFrames)->isChecked(), "custom key exits comparison");
        action(Id::ClearReferenceFrame)->trigger();
        video_->resetView();
        useBinding(2);
        useBinding(1);
        require(unchanged() && samePausedFrame(), "the first custom binding restores the rotated detail");
        button("controlViewOptions1")->menu()->actions().last()->trigger();
        useBinding(3);
        require(fitted() && samePausedFrame() && !action(Id::RecallView1)->isEnabled(),
                "the second binding still restores fit after removing the first position");
        video_->restoreView(8, focus);
        useBinding(0);
        video_->resetView();
        useBinding(1);
        require(unchanged() && samePausedFrame(), "return to the saved detail before selecting");
        QTest::keyClick(video_, Qt::Key_Z);
        require(video_->selectingZoom(), "a configured viewing key arms a one-shot selection");
        QTest::mousePress(video_, Qt::LeftButton);
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, video_->rect().center() + QPoint(80, 70));
        require(!unchanged() && video_->canUndoSelection(), "the bound selection changes the framing");
        QTest::keyClick(video_, Qt::Key_U);
        require(unchanged() && !video_->canUndoSelection(), "the bound undo restores the view");
        QTest::keyPress(video_, Qt::Key_W);
        for (const auto type : {QEvent::KeyRelease, QEvent::KeyPress}) {
            QKeyEvent repeat(type, Qt::Key_W, Qt::NoModifier, "w", true);
            QApplication::sendEvent(video_, &repeat);
        }
        require(fitted() && outline->isVisible() && video_->fullViewOutline() == bounds
                && video_->grabFramebuffer() == full, "holding the configured key shows the same frame through keyboard auto-repeat");
        QTest::keyRelease(video_, Qt::Key_W);
        require(outline->isHidden() && unchanged() && samePausedFrame() && video_->grabFramebuffer() == before,
                "key release restores the exact paused crop");

        action(Id::Playlist)->setChecked(false);
        action(Id::Playlist)->trigger();
        auto *search = window_.findChild<QLineEdit *>("playlistSearch");
        search->setFocus();
        QTest::keyClick(search, Qt::Key_W);
        require(search->text() == "w" && unchanged(), "the playlist search receives a bound letter as text");
        search->clear();
        action(Id::Playlist)->trigger();
        video_->setFocus();

        QTest::keyPress(video_, Qt::Key_W);
        QTest::keyClick(video_, Qt::Key_Minus);
        const double reduced = 8 / 1.15;
        require(until([&] { return near(video_->zoomScale(), reduced, .00001); }), "zoom steps start from the saved 8× framing");
        QTest::keyPress(video_, Qt::Key_J, Qt::ControlModifier);
        QTest::keyRelease(video_, Qt::Key_W);
        require(fitted(), "release of the interrupted key leaves the new hold active");
        QTest::keyRelease(video_, Qt::Key_Control);
        QTest::keyRelease(video_, Qt::Key_J);
        require(near(video_->zoomScale(), reduced, .00001), "the new hold ends when its main key is released");

        video_->restoreView(8, focus);
        QTest::keyPress(video_, Qt::Key_W);
        const auto origin = video_->rect().center();
        QTest::mousePress(video_, Qt::LeftButton, Qt::NoModifier, origin);
        dragMove(video_, origin + QPoint(40, 30));
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, origin + QPoint(40, 30));
        const auto moved = video_->viewFocus();
        QTest::keyRelease(video_, Qt::Key_W);
        require(video_->zoomScale() == 8 && moved != focus && video_->viewFocus() == moved,
                "a main video drag continues from the original zoom and survives the old key release");
        QTest::keyPress(video_, Qt::Key_W);
        QTest::keyClick(video_, Qt::Key_R);
        QTest::keyRelease(video_, Qt::Key_W);
        require(fitted(), "R stays at fit after an interrupted preview");
        video_->restoreView(8, focus);
        QTest::keyPress(video_, Qt::Key_W);
        QTest::keyClick(video_, Qt::Key_K, Qt::AltModifier);
        require(until([&] { return player_.videoRotation() == 180 && zoom()->isEnabled(); }) && unchanged(),
                "rotation restores framing before changing the angle");
        QTest::keyRelease(video_, Qt::Key_W);
        QTest::keyClick(video_, Qt::Key_K, Qt::AltModifier | Qt::ShiftModifier);
        require(until([&] { return player_.videoRotation() == 90 && zoom()->isEnabled(); }) && unchanged(),
                "late release and reverse rotation preserve the original content point");

        activate(small_);
        hold->setFocus();
        QTest::keyPress(hold, Qt::Key_Space);
        require(fitted() && outline->isVisible(), "Space holds the focused control");
        QTest::keyRelease(hold, Qt::Key_Space);
        require(outline->isHidden() && unchanged() && samePausedFrame(), "Space release hides the outline and restores the crop");
        QTest::keyPress(hold, Qt::Key_Space);
        button("controlCenter")->click();
        QTest::keyRelease(hold, Qt::Key_Space);
        require(video_->zoomScale() == 8 && video_->viewFocus() == QPointF(.5, .5),
                "Center keeps the saved 8× zoom and the old release leaves it centered");
        video_->restoreView(8, focus);
        QTest::mousePress(hold, Qt::LeftButton);
        tabs()->setCurrentIndex(0);
        require(!hold->isDown() && unchanged(), "leaving the framing tab ends the hold");
        QTest::mouseRelease(hold, Qt::LeftButton);
        tabs()->setCurrentIndex(1);
        QTest::mousePress(hold, Qt::LeftButton);
        small_->close();
        require(!hold->isDown() && outline->isHidden() && unchanged(), "hiding the control window ends the hold");
        QTest::mouseRelease(hold, Qt::LeftButton);
        showSmall();
        QTest::mousePress(hold, Qt::LeftButton);
        activate(&window_);
        video_->setFocus();
        require(!hold->isDown() && outline->isHidden() && unchanged(), "switching focus ends the mouse hold");
        QTest::keyPress(video_, Qt::Key_W);
        QTest::mouseRelease(hold, Qt::LeftButton);
        require(fitted(), "a late mouse release leaves the viewing shortcut active");
        activate(small_);
        require(unchanged() && outline->isHidden(), "switching focus ends the viewing shortcut hold");
        QTest::keyRelease(video_, Qt::Key_W);

        activate(&window_);
        video_->setFocus();
        player_.setPaused(false);
        require(until([&] { return !player_.paused(); }), "resume the marked clip");
        const auto position = player_.position();
        QTest::keyPress(video_, Qt::Key_W);
        require(until([&] { return player_.position() > position + .2; }) && !player_.paused() && fitted(),
                "playback advances through the held full view");
        QTest::keyRelease(video_, Qt::Key_W);
        require(unchanged() && outline->isHidden() && !player_.paused(), "release restores the crop while playback continues");
        video_->resetView();
        QTest::keyPress(video_, Qt::Key_W);
        require(video_->fullViewPreviewActive() && outline->isHidden(), "no outline for a fully visible picture");
        QTest::keyRelease(video_, Qt::Key_W);
        video_->restoreView(8, focus);

        action(Id::SaveView1)->trigger();
        const auto other = queue_->addFiles({fixtures_.filePath("grid.mp4")}, false).value(0);
        QTest::keyPress(video_, Qt::Key_W);
        queue_->play(other);
        require(until([&] { return player_.itemId() == other && zoom()->isEnabled(); }) && unchanged(),
                "switching clips inherits the pre-preview framing");
        QTest::keyRelease(video_, Qt::Key_W);
        require(unchanged(), "an old shortcut release leaves the new clip alone");
        require(!action(Id::RecallView1)->isEnabled() && !video_->hasSavedView(VideoWidget::ViewSlot::First),
                "inheriting the crop does not copy a saved position");
        action(Id::SaveView2)->trigger();

        auto preferences = session_.preferences();
        preferences.resetViewOnOpen = true;
        preferences.userRotationDeg = 90;
        require(session_.applyPreferences(preferences), "enable Fit on open");
        showSmall();
        QTest::mousePress(hold, Qt::LeftButton);
        queue_->play(ids_[0]);
        require(until([&] { return player_.itemId() == ids_[0] && zoom()->isEnabled(); }) && fitted() && !hold->isDown(),
                "Fit on open resets a clip change during a mouse hold");
        QTest::mouseRelease(hold, Qt::LeftButton);
        require(fitted(), "the old mouse release leaves the new clip at fit");
        require(!action(Id::RecallView2)->isEnabled() && !video_->hasSavedView(VideoWidget::ViewSlot::Second),
                "opening at fit clears saved positions too");

        video_->restoreView(8, focus);
        action(Id::SaveView1)->trigger();
        QTest::mousePress(hold, Qt::LeftButton);
        player_.setRendererReady(false);
        require(!action(Id::RecallView1)->isEnabled() && !action(Id::SaveView2)->isEnabled(),
                "saved views are unavailable during recovery");
        require(unchanged() && !hold->isDown() && !hold->isEnabled(), "renderer recovery clears the preview");
        player_.setRendererReady(true);
        require(until([&] { return hold->isEnabled(); }) && unchanged(), "the recovered renderer shows the saved framing");
        QTest::mouseRelease(hold, Qt::LeftButton);
        video_->resetView();
        action(Id::RecallView1)->trigger();
        require(unchanged(), "renderer recovery preserves the saved position independently of current framing");
        video_->resetView();
        video_->setSelectingZoom(true);
        const auto center = video_->rect().center();
        QTest::mousePress(video_, Qt::LeftButton, Qt::NoModifier, center - QPoint(40, 40));
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, center + QPoint(40, 40));
        require(action(Id::UndoSelection)->isEnabled(), "a selection is available to undo before stopping");
        video_->restoreView(8, focus);
        QTest::mousePress(hold, Qt::LeftButton);
        player_.stop();
        require(!video_->canUndoSelection() && !action(Id::UndoSelection)->isEnabled(), "stopping clears selection undo");
        require(!video_->hasSavedView(VideoWidget::ViewSlot::First) && !video_->hasSavedView(VideoWidget::ViewSlot::Second),
                "stop discards both saved views");
        require(!hold->isDown() && !hold->isEnabled() && unchanged(), "stopping clears the preview and disables the control");
        QTest::mouseRelease(hold, Qt::LeftButton);
        preferences.resetViewOnOpen = false;
        require(session_.applyPreferences(preferences) && unchanged(), "retain the 8× framing before exiting with inheritance enabled");
        queue_->play(ids_[0]);
        require(until([&] { return action(Id::SaveView1)->isEnabled() && player_.itemId() == ids_[0]; })
            && !action(Id::RecallView1)->isEnabled() && !action(Id::RecallView2)->isEnabled(),
            "reopening the same video after stop starts with both positions empty");
        action(Id::SaveView1)->trigger();
        require(action(Id::RecallView1)->isEnabled(), "exit with a filled position to test restart isolation");
    }

    QDir fixtures_, output_;
    SettingsStore settings_;
    HistoryStore history_;
    Player player_;
    MainWindow window_;
    SessionController session_;
    PlayerActions *actions_ = window_.findChild<PlayerActions *>();
    ControlWindow *small_ = window_.findChild<ControlWindow *>();
    PlaylistController *queue_ = window_.findChild<PlaylistController *>();
    VideoWidget *video_ = window_.findChild<VideoWidget *>("videoWidget");
    QList<quint64> ids_;
};
}

int main(int argc, char **argv)
{
    std::setlocale(LC_NUMERIC, "C");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    app.setApplicationName("zopana control window probe");
    const auto arguments = app.arguments();
    const auto mode = arguments.value(3);
    if ((arguments.size() != 3 && (arguments.size() != 4
        || (mode != "--restart" && mode != "--clipboard-fit" && mode != "--clipboard-crop")))
        || !QDir().mkpath(arguments[2])) return 2;
    try {
        Suite suite(arguments[1], arguments[2]);
        if (mode == "--restart") suite.verifyRestart();
        else if (!mode.isEmpty()) suite.verifyClipboard(mode == "--clipboard-crop");
        else suite.run();
        std::puts("COMPLETE control window");
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        return 1;
    }
}
