#include "app/uilanguage.h"
#include "framerows.h"
#include "decoderprobe.h"
#include "capture/captureservice.h"
#include "ui/mainwindow.h"
#include "ui/actions/playeractions.h"
#include "app/sessioncontroller.h"
#include "ui/dialogs/settingsdialog.h"
#include "ui/playlist/playlisthost.h"
#include "ui/window/videosurface.h"
#include "video/videowidget.h"
#include "navigationprobe.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTableWidget>
#include <QTest>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include <mpv/stream_cb.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {
using Id = PlayerActions::Id;

void check(bool result, const char *description)
{
    if (!result) throw std::runtime_error(description);
    std::printf("PASS %s\n", description);
}

bool until(auto predicate, int timeout = 6000)
{
    QElapsedTimer clock;
    clock.start();
    while (!predicate() && clock.elapsed() < timeout) QTest::qWait(5);
    return predicate();
}

bool near(double actual, double expected)
{
    return std::abs(actual - expected) < .00001;
}

qint64 now()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

double milliseconds(qint64 ticks) { return double(ticks) / 1'000'000; }

constexpr double restartVolume = 67;

struct SettingsWritePause
{
    void arm()
    {
        entered = 0;
        resumed = 0;
        armed = true;
    }

    void beforeWrite()
    {
        if (!armed.exchange(false)) return;
        onGuiThread = QThread::currentThread() == qApp->thread();
        entered = now();
        resume.tryAcquire(1, 8000);
        resumed = now();
    }

    bool active() const { return entered.load() != 0 && resumed.load() == 0; }

    QSemaphore resume;
    std::atomic<bool> armed = false, onGuiThread = false;
    std::atomic<qint64> entered = 0, resumed = 0;
};

Player &initialize(Player &player)
{
    if (!player.initialize()) throw std::runtime_error("initialize libmpv");
    return player;
}

class RestartClock
{
public:
    explicit RestartClock(Player &player, bool observeFrameDrops = false)
        : client_(mpv_create_client(player.handle(), "frame_timing"), &mpv_destroy)
    {
        if (!client_) throw std::runtime_error("create libmpv timing client");
        if (observeFrameDrops && mpv_observe_property(client_.get(), 1, "frame-drop-count", MPV_FORMAT_INT64) < 0)
            throw std::runtime_error("observe dropped video frames");
        listener_ = std::jthread([this](std::stop_token stop) {
            while (!stop.stop_requested()) {
                const auto *event = mpv_wait_event(client_.get(), -1);
                if (event->event_id == MPV_EVENT_PLAYBACK_RESTART) lastRestart_.store(now());
                if (event->event_id == MPV_EVENT_PROPERTY_CHANGE && event->reply_userdata == 1) {
                    const auto *property = static_cast<const mpv_event_property *>(event->data);
                    if (property->format == MPV_FORMAT_INT64)
                        droppedFrames_.store(*static_cast<const int64_t *>(property->data));
                }
            }
        });
    }

    ~RestartClock()
    {
        listener_.request_stop();
        mpv_wakeup(client_.get());
    }

    qint64 lastRestart() const { return lastRestart_.load(); }
    qint64 droppedFrames() const { return droppedFrames_.load(); }

private:
    std::unique_ptr<mpv_handle, decltype(&mpv_destroy)> client_;
    std::atomic<qint64> lastRestart_ = 0;
    std::atomic<qint64> droppedFrames_ = -1;
    std::jthread listener_;
};

qsizetype operationCount(const QSignalSpy &requests, const QString &operation)
{
    return std::ranges::count_if(requests, [&](const auto &request) { return request[3].toString() == operation; });
}

bool obsolete(const QSignalSpy &replies, quint64 id)
{
    return std::ranges::any_of(replies, [id](const auto &reply) {
        return reply[0].toULongLong() == id && !reply[1].toBool();
    });
}

QVector<double> readTimestamps(const QString &path, QVector<qsizetype> *keys = nullptr)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("open ffprobe timestamps");
    QVector<double> result;
    for (const auto &frame : QJsonDocument::fromJson(file.readAll()).object().value("frames").toArray()) {
        bool valid = false;
        const double time = frame.toObject().value("best_effort_timestamp_time").toString().toDouble(&valid);
        if (!valid) throw std::runtime_error("invalid frame timestamp");
        if (keys) {
            const auto key = frame.toObject().value("key_frame").toInt(-1);
            if (key != 0 && key != 1) throw std::runtime_error("missing ffprobe key_frame");
            if (key) keys->append(result.size());
        }
        result.append(time);
    }
    check(!result.isEmpty() && std::ranges::is_sorted(result), "FFprobe frame timestamps are in presentation order");
    return result;
}

double previousFrame(const QVector<double> &frames, double from)
{
    const auto it = std::ranges::find_if(frames, [from](double pts) { return near(pts, from); });
    if (it == frames.cbegin() || it == frames.cend()) throw std::runtime_error("FFprobe missing the requested frame or its predecessor");
    return *(it - 1);
}

using FrameRows::displayedRows;
using FrameRows::maxChannelDifference;

QRect colorMarker(const QImage &image, bool green)
{
    QRect marker;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = image.pixel(x, y);
            const int color = green ? qGreen(pixel) : qBlue(pixel);
            if (color > 160 && color > qRed(pixel) + 80 && color > (green ? qBlue(pixel) : qGreen(pixel)) + 80)
                marker |= QRect(x, y, 1, 1);
        }
    }
    return marker;
}

QRect greenMarker(const QImage &image) { return colorMarker(image, true); }
QRect blueMarker(const QImage &image) { return colorMarker(image, false); }

struct Probe
{
    const QDir fixtures, evidence;
    QString streamFile;
    SettingsStore settings;
    HistoryStore history;
    Player player;
    MainWindow main;
    SessionController session;
    PlayerActions *actions = main.findChild<PlayerActions *>();
    VideoWidget *video = main.findChild<VideoWidget *>("videoWidget");
    QWidget *control = main.findChild<QWidget *>("controlWindow");
    QToolButton *backButton = control->findChild<QToolButton *>("controlFrameBackward");
    QAction *back = actions->get(Id::FrameBackward);
    QSignalSpy requests{&player, &Player::requestSubmitted};
    QSignalSpy replies{&player, &Player::requestFinished};

    Probe(const QString &fixtureDir, const QString &output, std::function<void()> beforeSettingsWrite = {})
        : fixtures(fixtureDir), evidence(output), streamFile(evidence.filePath("cfr.mkv")),
          settings(output + "/config", std::move(beforeSettingsWrite)), history(output + "/data"), main(initialize(player)),
          session(player, main, settings, history, settings.load(), UiLanguage::SimplifiedChinese)
    {
        auto preferences = session.preferences();
        preferences.recordHistory = false;
        preferences.captureDirectory = evidence.filePath("captures");
        check(session.applyPreferences(preferences), "configure an isolated profile and screenshot destination");
        main.resize(1280, 820);
        main.show();
        activate(main);
        check(until([&] { return video->rendererReady(); }), "OpenGL widget is ready");
        std::printf("Qt %s, DPR %.2f\n", qVersion(), video->devicePixelRatioF());
    }

    void activate(QWidget &window)
    {
        window.raise();
        window.activateWindow();
        if (!QTest::qWaitForWindowActive(&window)) throw std::runtime_error("cannot activate probe window");
        if (&window == &main) {
            video->setFocus();
            if (!until([&] { return video->hasFocus() && actions->viewingInputAllowed(); }))
                throw std::runtime_error("focus the main viewing area");
        }
    }

    void openVideo(const QString &path)
    {
        const auto generation = player.generation();
        main.ingestPaths({path}, true);
        check(until([&] { return player.generation() > generation && player.canFrameBackStep() && back->isEnabled()
            && video->canCaptureTransform(player.videoTransformVersion()); }), "seekable video enables the shared action");
        player.setPaused(true);
        check(until([&] { return player.paused(); }), "video paused");
    }

    void at(double time, const char *message)
    {
        const bool matches = until([&] { return player.paused() && !player.seekInProgress() && near(player.position(), time); });
        std::printf("POS %.6f expected %.6f paused=%d\n", player.position(), time, player.paused());
        check(matches, message);
    }

    void prime(double time)
    {
        player.seekFrom(time, time);
        at(time, "independent exact seek");
        QTest::qWait(60);
    }

    void key(QEvent::Type type, Qt::Key key, bool repeat = false)
    {
        QKeyEvent event(type, key, Qt::NoModifier, {}, repeat);
        QApplication::sendEvent(video, &event);
    }

    void clickMenuAction(const char *name, QAction *action)
    {
        auto *menu = main.findChild<QMenu *>(name);
        menu->popup(video->mapToGlobal(QPoint(20, 20)));
        if (!until([&] { return menu->isVisible(); })) throw std::runtime_error("open the player menu");
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(action).center());
    }

    void menuBack() { clickMenuAction("frameMenu", back); }

    void bindShortcut()
    {
        const auto *menu = main.findChild<QMenu *>("frameMenu");
        check(backButton->defaultAction() == back && menu->actions().contains(back), "playback menu and tool button use the same action");
        check(!back->isEnabled() && !backButton->isEnabled() && back->shortcuts().isEmpty()
            && !back->autoRepeat() && actions->get(Id::FrameForward)->shortcut() == QKeySequence(Qt::Key_D),
            "no media disables reverse step and D remains the forward shortcut");

        bool edited = false;
        QTimer::singleShot(0, &main, [&] {
            auto *dialog = main.findChild<SettingsDialog *>("settingsDialog");
            if (!dialog) return;
            auto *table = dialog->findChild<QTableWidget *>("shortcutTable");
            dialog->showPage(SettingsPage::Shortcuts);
            dialog->findChild<QLineEdit *>("shortcutFilter")->setText(back->text());
            if (table->rowCount() == 1 && table->item(0, 1)->data(Qt::UserRole).toString() == back->objectName()) {
                table->setCurrentCell(0, 1);
                dialog->findChild<QKeySequenceEdit *>("shortcutFirst")->setKeySequence(QKeySequence(Qt::Key_Z));
                dialog->findChild<QPushButton *>("setBindingButton")->click();
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
                edited = true;
            }
            dialog->reject();
        });
        actions->get(Id::Settings)->trigger();
        check(edited && back->shortcut() == QKeySequence(Qt::Key_Z)
            && settings.load().shortcuts.value(back->objectName()).toStringList() == QStringList{"Z"},
            "settings exposes and persists a custom viewing shortcut");
        activate(main);
    }

    void compareFrames(const QString &name, DecoderProbe *audit = nullptr)
    {
        openVideo(evidence.filePath(name + ".mkv"));
        if (audit) audit->beginSteps();
        const auto frames = readTimestamps(evidence.filePath(name + "-frames.json"));
        for (double from : {1.2, 4.4, 7.44}) {
            const double target = previousFrame(frames, from);
            prime(from);
            const auto before = video->grabFramebuffer();
            requests.clear();
            menuBack();
            at(target, "reverse step lands on the FFprobe predecessor");
            const auto stepped = video->grabFramebuffer();
            check(operationCount(requests, "frame-back-step ") == 1 && operationCount(requests, "get pause") == 0,
                  "paused menu action submits exactly one direct reverse step");
            prime(target);
            const auto reference = video->grabFramebuffer();
            check(!stepped.isNull() && stepped != before && stepped == reference,
                  "the stepped image equals the independent exact seek image");
            const auto prefix = QString("%1-%2").arg(name).arg(from, 0, 'f', 2);
            check(stepped.save(evidence.filePath(prefix + "-step.png")) &&
                  reference.save(evidence.filePath(prefix + "-seek.png")), "save stepped and reference images");
        }
    }

    void transport()
    {
        openVideo(evidence.filePath("cfr.mkv"));
        prime(.04);
        back->trigger();
        at(0, "the second frame steps to the first");
        const auto first = video->grabFramebuffer();
        for (int attempt = 0; attempt < 2; ++attempt) {
            back->trigger();
            at(0, "the first frame is a stable boundary");
            check(video->grabFramebuffer() == first && back->isEnabled(), "first-frame attempts preserve the picture and release the action");
        }
        activate(main);
        QTest::keyClick(video, Qt::Key_D);
        at(.04, "D still advances one frame from the beginning");

        prime(3);
        player.seek(4.4);
        at(4.4, "manual seek sets up an undo record");
        check(player.canUndoSeek(), "manual seek can be undone before stepping");
        actions->get(Id::ControlWindowToggle)->trigger();
        activate(*control);
        requests.clear();
        QTest::mouseClick(backButton, Qt::LeftButton);
        check(player.frameBackStepInProgress() && !backButton->isEnabled(), "tool button becomes busy during its reverse seek");
        player.frameBackStep();
        at(4.36, "the tool button steps back while paused");
        check(operationCount(requests, "frame-back-step ") == 1, "a second request is ignored while the first is pending");
        check(player.canUndoSeek(), "reverse step leaves the manual seek undo available");
        control->close();
        activate(main);
        auto *forward = actions->get(Id::FrameForward);
        QSignalSpy forwardKeys(forward, &QAction::triggered);
        QTest::keyClick(video, Qt::Key_D);
        check(forwardKeys.size() == 1, "D triggers the shared forward action once after closing the tool window");
        at(4.4, "D goes forward after reversing");
        check(player.canUndoSeek(), "forward step also preserves the undo record");
        actions->get(Id::UndoSeek)->trigger();
        at(3, "undo returns to the original manual seek position after both frame steps");

        player.setPaused(false);
        check(until([&] { return !player.paused() && player.position() > 3.08; }), "video is playing before reverse step");
        QSignalSpy pauseStates(&player, &Player::pausedChanged);
        requests.clear();
        QTest::keyClick(video, Qt::Key_Z);
        check(until([&] { return !player.frameBackStepInProgress() && player.paused(); }), "the custom shortcut pauses playback and leaves it paused after stepping");
        QStringList operations;
        for (const auto &request : requests) operations.append(request[3].toString());
        check(!pauseStates.isEmpty() && operations == QStringList{"set ", "get pause", "frame-back-step ", "get time-pos"},
              "playing reverse step waits for a confirmed pause before issuing the seek");
    }

    void retryAndCancellation()
    {
        openVideo(evidence.filePath("cfr.mkv"));
        prime(4.4);
        check(mpv_request_event(player.handle(), MPV_EVENT_PLAYBACK_RESTART, 0) == 0, "simulate a missing back-step restart event");
        back->trigger();
        check(until([&] { return !player.frameBackStepInProgress() && back->isEnabled(); }, 6500), "a missing restart times out and re-enables the action");
        check(near(player.position(), 4.4), "an unconfirmed step does not publish the requested position");
        check(mpv_request_event(player.handle(), MPV_EVENT_PLAYBACK_RESTART, 1) == 0, "restore playback restart events");
        back->trigger();
        at(4.32, "retry steps backward from the engine's current frame");

        player.setPaused(false);
        check(until([&] { return !player.paused() && player.position() > 4.4; }), "play again before switching with a pause request pending");
        requests.clear();
        back->trigger();
        check(operationCount(requests, "set ") == 1, "reverse step has a pending pause command");
        const auto pauseId = requests.front()[0].toULongLong();
        main.ingestPaths({evidence.filePath("vfr.mkv")}, true);
        check(until([&] { return obsolete(replies, pauseId) && back->isEnabled() && player.position() > .16; })
            && player.position() < 1 && !player.paused() && player.path() == evidence.filePath("vfr.mkv")
            && operationCount(requests, "frame-back-step ") == 0, "switching discards the old pause reply without stepping or pausing the new file");

        player.setPaused(true);
        check(until([&] { return player.paused(); }), "pause before testing a late position reply");
        prime(4.4);
        quint64 positionId = 0;
        const auto switchOnRead = QObject::connect(&player, &Player::requestSubmitted, &main,
            [&](quint64 id, quint64, quint64, const QString &operation) {
                if (operation != "get time-pos" || positionId) return;
                positionId = id;
                main.ingestPaths({evidence.filePath("cfr.mkv")}, true);
            });
        const auto disconnect = qScopeGuard([&] { QObject::disconnect(switchOnRead); });
        back->trigger();
        check(until([&] { return positionId && obsolete(replies, positionId) && back->isEnabled() && player.position() > .16; })
            && player.position() < 1 && !player.paused() && player.path() == evidence.filePath("cfr.mkv"),
            "switching discards a late position reply after the engine completed the reverse seek");

        player.setPaused(true);
        check(until([&] { return player.paused(); }), "pause before testing stop");
        prime(4.4);
        requests.clear();
        back->trigger();
        check(operationCount(requests, "frame-back-step ") == 1, "reverse seek is pending before stop");
        const auto stopId = requests.front()[0].toULongLong();
        player.stop();
        check(until([&] { return obsolete(replies, stopId) && !back->isEnabled(); })
            && !player.seekInProgress() && player.state() == Player::State::Idle && !player.canUndoSeek(),
            "stop clears the pending step and discards the old seek reply");
    }

    void rendererRecovery()
    {
        openVideo(evidence.filePath("cfr.mkv"));
        prime(3);
        player.seek(4.4);
        at(4.4, "manual seek before rebuilding the renderer");
        const auto firstEpoch = player.renderEpoch();
        auto *parent = video->parentWidget();
        const auto geometry = video->geometry();
        QWidget otherWindow;
        otherWindow.resize(geometry.size());
        const auto returnVideo = [&] {
            if (video->parentWidget() == parent) return;
            video->setParent(parent);
            video->setGeometry(geometry);
            video->show();
        };
        const auto guard = qScopeGuard(returnVideo);
        requests.clear();
        back->trigger();
        check(operationCount(requests, "frame-back-step ") == 1, "reverse seek is pending before the OpenGL context is destroyed");
        const auto stepId = requests.front()[0].toULongLong();
        video->setParent(&otherWindow);
        video->setGeometry(otherWindow.rect());
        otherWindow.show();
        video->show();
        check(until([&] { return player.renderEpoch() > firstEpoch && !player.recovering() && back->isEnabled(); }),
              "reparenting rebuilds the real OpenGL context");
        at(4.4, "renderer recovery keeps the pre-step frame and pause state");
        check(obsolete(replies, stepId) && player.canUndoSeek(), "the old step reply is discarded while manual undo survives");
        returnVideo();
        otherWindow.close();
        check(until([&] { return player.renderEpoch() > firstEpoch + 1 && !player.recovering() && back->isEnabled(); }),
              "restored video returns to the main window");
        activate(main);
        back->trigger();
        at(4.36, "reverse stepping works on the rebuilt renderer");
    }

    void unavailableMedia()
    {
        for (const auto &path : {fixtures.filePath("audio.m4a"), evidence.filePath("audio-cover.m4a")}) {
            const auto generation = player.generation();
            main.ingestPaths({path}, true);
            check(until([&] { return player.generation() > generation && player.state() == Player::State::Loaded
                && !player.tracks().isEmpty() && !back->isEnabled(); }), "audio has no reverse-step action");
            if (path.endsWith("audio-cover.m4a"))
                check(until([&] { return video->canCapture() && !backButton->isEnabled(); }), "embedded album art does not enable reversing");
        }
        check(mpv_stream_cb_add_ro(player.handle(), "validationstream", &streamFile,
            [](void *path, char *, mpv_stream_cb_info *info) {
                auto file = std::make_unique<QFile>(*static_cast<const QString *>(path));
                if (!file->open(QIODevice::ReadOnly)) return int(MPV_ERROR_LOADING_FAILED);
                info->cookie = file.release();
                info->read_fn = [](void *data, char *buffer, uint64_t size) -> int64_t {
                    return static_cast<QFile *>(data)->read(buffer, qint64(size));
                };
                info->close_fn = [](void *data) { delete static_cast<QFile *>(data); };
                return 0;
            }) == 0, "register a video stream with no seek callback");
        player.openFile("validationstream://cfr.mkv");
        check(until([&] { return player.state() == Player::State::Loaded && player.videoTransformReady() && video->canCapture(); })
            && !player.seekable() && !back->isEnabled() && !backButton->isEnabled(),
            "a rendered but non-seekable video disables reverse step");
        requests.clear();
        player.frameBackStep();
        check(requests.isEmpty(), "the player also rejects direct reverse stepping on a non-seekable video");
    }

    QImage capture(Id id, QString *path = nullptr)
    {
        QSignalSpy saved(main.findChild<CaptureService *>(), &CaptureService::saved);
        actions->get(id)->trigger();
        check(until([&] { return saved.size() == 1; }), "production capture saves a PNG");
        const auto savedPath = saved.front()[0].toString();
        if (path) *path = savedPath;
        return QImage(savedPath);
    }

    void framing()
    {
        openVideo(evidence.filePath("marker.mkv"));
        actions->get(Id::RotateNext)->trigger();
        check(until([&] { return player.videoRotation() == 90 && back->isEnabled(); }), "90-degree rotation is ready");
        video->setZoomScale(8);
        check(video->zoomScale() == 8, "8× zoom applied");
        prime(1.04);
        back->trigger();
        at(1, "reverse step reaches the green-marker frame");
        const auto source = capture(Id::CaptureSource);
        const auto crop = capture(Id::CaptureViewport);
        check(source.size() == QSize(360, 640) && crop.size() == video->size() * video->devicePixelRatioF(),
              "the rotated source keeps full dimensions and the crop uses viewport pixels");
        const auto sourceMarker = greenMarker(source);
        const auto cropMarker = greenMarker(crop);
        const QPointF target(194, 320);
        const QPointF expectedCrop(crop.width() / 2.0 + (target.x() - source.width() / 2.0) * 8 * crop.height() / source.height(),
                                   crop.height() / 2.0 + (target.y() - source.height() / 2.0) * 8 * crop.height() / source.height());
        std::printf("MARKER source=%d,%d viewport=%d,%d expected viewport=%.2f,%.2f\n",
            sourceMarker.center().x(), sourceMarker.center().y(), cropMarker.center().x(), cropMarker.center().y(), expectedCrop.x(), expectedCrop.y());
        check(sourceMarker.isValid() && (QPointF(sourceMarker.center()) - target).manhattanLength() <= 3
            && cropMarker.isValid() && (QPointF(cropMarker.center()) - expectedCrop).manhattanLength() < 20,
            "both capture modes place the green marker at its expected rotated coordinates");
        prime(1);
        check(source == capture(Id::CaptureSource), "the full-size image exactly matches an independent seek");
        const auto actual = crop.convertToFormat(QImage::Format_RGBA8888);
        const auto reference = capture(Id::CaptureViewport).convertToFormat(QImage::Format_RGBA8888);
        const auto bytes = [](const QImage &image) {
            return QByteArrayView(reinterpret_cast<const char *>(image.constBits()), image.sizeInBytes());
        };
        // GPU interpolation can round a cropped edge to the next 8-bit value.
        const int difference = maxChannelDifference(bytes(actual), bytes(reference));
        std::printf("CROP maximum channel difference from reference: %d\n", difference);
        check(actual.size() == reference.size() && difference <= 1,
              "the cropped image agrees with the independent seek within one 8-bit level");
        actions->get(Id::RotateReset)->trigger();
        check(until([&] { return player.videoRotation() == 0 && back->isEnabled(); }), "restore orientation for timing");
        video->resetView();
    }

    void compareViewport(double expectedDpr, bool clipboard)
    {
        player.setMuted(true);
        auto *captures = main.findChild<CaptureService *>();
        auto *surface = main.findChild<VideoSurface *>();
        auto *divider = main.findChild<QWidget *>("comparisonDivider");
        auto *toggle = actions->get(Id::CompareFrames);
        auto *whole = actions->get(Id::ToggleReferenceFrame);
        auto *pin = actions->get(Id::PinReferenceFrame);
        auto *button = control->findChild<QToolButton *>("controlCompareFrames");
        auto *menu = main.findChild<QMenu *>("referenceFrameMenu");
        auto *notice = main.findChild<QLabel *>("referenceFrameNotice");
        const auto image = [&] { return captures->viewportImage().convertToFormat(QImage::Format_RGB32); };
        const auto stable = [&] {
            QImage first, last;
            const bool ready = until([&] {
                first = last;
                last = image();
                return !last.isNull() && first == last;
            });
            if (!ready) {
                first.save(evidence.filePath("previous.png"));
                last.save(evidence.filePath("latest.png"));
            }
            check(ready, "two consecutive viewport samples agree");
            return last;
        };
        check(divider && divider->isHidden() && !toggle->isEnabled() && toggle->shortcuts().isEmpty()
            && button->defaultAction() == toggle && !button->icon().isNull() && menu->actions().contains(toggle)
            && video->devicePixelRatioF() == expectedDpr, "one unbound comparison action at the requested screen density");
        main.resize(expectedDpr == 1 ? 1001 : 801, 611);
        const auto path = evidence.filePath("../inspection/adjacent.mkv");
        openVideo(path);
        prime(1);
        video->resetView();
        if (expectedDpr == 1) actions->get(Id::ActualPixels)->trigger();
        QTest::qWait(180);
        const auto a = stable();
        const int width = a.width();
        check(a.size() == video->framing().viewportPixels && (expectedDpr != 1 || width == 1001)
            && a.save(evidence.filePath("a.png")), "save the live reference before pinning");
        pin->trigger();
        check(toggle->isEnabled() && captures->hasReference(), "comparison becomes available on a paused frame");
        const auto revision = video->bufferRevision();
        actions->get(Id::FrameForward)->trigger();
        check(!captures->canCompare() && !toggle->isEnabled() && !pin->isEnabled() && !captures->pinReference(),
              "a pending forward step cannot compare or replace the reference with stale pixels");
        at(1.04, "advance to the adjacent B frame");
        check(until([&] { return video->bufferRevision() > revision && pin->isEnabled()
            && toggle->isEnabled() && captures->canCompare(); }),
              "the new buffer and clock are both ready");
        QTest::qWait(180);
        const auto b = stable();
        check(a != b && b.save(evidence.filePath("b.png")), "save the distinct current frame before comparison");
        const auto source = capture(Id::CaptureSource);
        actions->get(Id::ControlWindowToggle)->setChecked(true);
        activate(*control);
        auto *tabs = control->findChild<QTabWidget *>("controlTabs");
        tabs->setCurrentIndex(1);
        auto *pad = control->findChild<FramingPad *>("controlPanPad");
        check(until([&] { return !pad->preview().isNull(); }), "paused navigator is ready before comparison");
        NavigationProbe probe(*pad);
        const auto mapKey = pad->preview().cacheKey();
        const auto reads = probe.reads();
        QTest::mouseClick(button, Qt::LeftButton);
        const auto comparing = [&] {
            return captures->comparing() && toggle->isChecked() && !whole->isChecked()
                && divider->isVisible() && notice->isVisible();
        };
        check(comparing() && captures->comparisonColumn() == (width + 1) / 2 && !pad->preview().isNull()
            && pad->preview().cacheKey() == mapKey && probe.reads() == reads
            && notice->text().contains("00:00:01.000") && notice->text().contains("00:00:01.040")
            && control->grab().save(evidence.filePath("controls.png")), "comparison keeps the validated current-frame thumbnail");
        QTest::mouseClick(button, Qt::LeftButton);
        check(comparing() && button->isChecked(), "choosing the active comparison leaves it open");
        activate(main);
        surface->dismissOsd();
        requests.clear();
        const auto start = video->framing();
        const auto move = [&](double ratio, Qt::MouseButtons buttons = Qt::LeftButton) {
            const QPointF point(ratio * video->width() - divider->x(), divider->height() * .5);
            QMouseEvent drag(QEvent::MouseMove, point, divider->mapToGlobal(point),
                             Qt::NoButton, buttons, Qt::NoModifier);
            QApplication::sendEvent(divider, &drag);
        };
        const auto press = [&] { QTest::mousePress(divider, Qt::LeftButton); };
        press();
        move(-.25);
        check(captures->comparisonColumn() == 0, "drag beyond the left edge");
        move(1.25);
        check(captures->comparisonColumn() == width, "drag beyond the right edge");
        move(.75);
        check(captures->comparisonColumn() == qRound(width * .75), "immediate reversal at the right edge");
        QTest::keyClick(divider, Qt::Key_Escape);
        move(.2);
        check(comparing() && captures->comparisonColumn() == qRound(width * .75), "first Escape ends only the drag");
        QTest::mouseRelease(divider, Qt::LeftButton);
        const int k = captures->comparisonColumn();
        QTest::keyClick(divider, Qt::Key_Left);
        check(captures->comparisonColumn() == k - 1, "focused divider moves left by one physical pixel");
        QTest::keyClick(divider, Qt::Key_Right);
        check(captures->comparisonColumn() == k && player.paused() && near(player.position(), 1.04)
            && video->framing() == start && requests.isEmpty(), "divider keys never seek or change the crop");
        check(probe.reads() == reads && pad->preview().cacheKey() == mapKey && !probe.pending(),
            "moving the divider keeps the same image without any new readback");
        QTest::keyClick(divider, Qt::Key_Escape);
        check(!captures->comparing() && captures->hasReference() && divider->isHidden() && image() == b,
              "second Escape returns to B and retains A");
        toggle->trigger();
        whole->trigger();
        check(!captures->comparing() && whole->isChecked() && image() == a, "whole reference and comparison are exclusive");
        check(pad->preview().isNull(), "showing only the reference drops the live thumbnail");
        toggle->trigger();
        check(comparing() && capture(Id::CaptureSource) == source, "source screenshot still uses B");
        check(pad->preview().isNull() && !probe.pending(), "entering comparison without a current image stays geometry-only");
        for (int endpoint : {0, width}) {
            captures->setComparisonColumn(endpoint);
            QTest::mouseClick(divider, Qt::LeftButton);
            check(captures->comparisonColumn() == endpoint && !QWidget::mouseGrabber(),
                  "clicking an edge handle without moving keeps the exact boundary");
        }
        surface->dismissOsd();
        QJsonArray cases;
        for (int column : {0, 1, qRound(width * .25), (width + 1) / 2, qRound(width * .75), width - 1, width}) {
            captures->setComparisonColumn(column);
            const auto prefix = QString::number(column);
            const auto save = [&](const QImage &im, const QString &suffix) {
                check(!im.isNull() && im.save(evidence.filePath(prefix + "-" + suffix + ".png")), "save separate comparison evidence");
            };
            surface->dismissOsd();
            QTest::qWait(50);
            save(surface->grab(video->geometry()).toImage(), "screen");
            save(image(), "input");
            QString file;
            capture(Id::CaptureViewport, &file);
            check(file.contains("-1.040s-viewport-") && QFile::copy(file, evidence.filePath(prefix + "-viewport.png")),
                "the comparison viewport PNG uses the current time");
            if (clipboard) {
                QElapsedTimer copying;
                copying.start();
                actions->get(Id::CopyViewport)->trigger();
                const auto delivered = copying.nsecsElapsed() / 1000;
                std::printf("COPY column %d actionUs %lld\n", column, static_cast<long long>(delivered));
                save(QApplication::clipboard()->image(), "clipboard");
            }
            cases.append(QJsonObject{{"column",column},{"handleX",divider->x()},{"handleWidth",divider->width()},
                {"noticeBottom",notice->geometry().bottom()},{"a",captures->shownReference()->position},{"b",player.position()}});
        }
        QFile report(evidence.filePath("comparison.json"));
        const auto bytes = QJsonDocument(QJsonObject{{"dpr",expectedDpr},{"width",width},{"height",a.height()},
            {"cases",cases},{"clipboard",clipboard}}).toJson();
        check(report.open(QFile::WriteOnly) && report.write(bytes) == bytes.size() && report.flush(),
              "record all viewport columns and both frame times");
        if (!clipboard) {
            captures->setComparisonColumn(width / 2);
            for (int end = 0; end < 3; ++end) {
                press();
                move(.25);
                if (end == 0) video->setFocus();
                if (end == 1) tabs->setCurrentIndex(0);
                if (end == 2) control->hide();
                move(.75);
                check(comparing() && !QWidget::mouseGrabber() && captures->comparisonColumn() == qRound(.25 * width),
                    "focus loss, a tab switch or closing F7 cancels dragging without changing frames");
                QTest::mouseRelease(divider, Qt::LeftButton);
                tabs->setCurrentIndex(1);
            }
            activate(main);
            actions->get(Id::SaveView1)->trigger();
            actions->get(Id::RecallView1)->trigger();
            check(comparing() && video->framing() == start, "saving or recalling the same framing preserves comparison");
            check(video->beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey)
                && !toggle->isEnabled() && captures->hasReference() && divider->isHidden(), "hold for the full frame exits comparison");
            video->cancelFullViewPreview();
            check(!captures->comparing() && toggle->isEnabled() && video->framing() == start, "releasing does not reopen the divider");
            toggle->trigger();
            press();
            video->setSelectingZoom(true);
            check(!QWidget::mouseGrabber() && divider->isHidden() && captures->hasReference(), "selection disarms the divider");
            video->cancelInput();
            toggle->trigger();
            check(comparing(), "cancelled selection keeps the reference available");
        }
        pin->trigger();
        check(!captures->comparing() && !whole->isChecked() && divider->isHidden() && image() == b,
              "repinning while comparing returns to live B");
        whole->trigger();
        check(image() == b, "the replacement contains no columns from A");
        actions->get(Id::ClearReferenceFrame)->trigger();
        check(!toggle->isEnabled() && !captures->hasReference(), "clearing releases comparison state");
        control->hide();
        if (!clipboard && expectedDpr == 1) comparisonLifetime(path);
    }

    void comparisonLifetime(const QString &path)
    {
        auto *captures = main.findChild<CaptureService *>();
        auto *toggle = actions->get(Id::CompareFrames);
        auto *divider = main.findChild<QWidget *>("comparisonDivider");
        auto *layer = main.findChild<QLabel *>("referenceFrameImage");
        const auto cleared = [&] {
            return !captures->hasReference() && !toggle->isEnabled() && !toggle->isChecked()
                && divider->isHidden() && layer->isHidden() && layer->pixmap().isNull() && !QWidget::mouseGrabber();
        };
        const auto enter = [&] {
            check(until([&] { return toggle->isEnabled(); }), "current frame can be compared again");
            const auto before = video->framing();
            toggle->trigger();
            if (!captures->comparing() || !divider->isVisible()) {
                std::fprintf(stderr, "Before %dx%d, after %dx%d, pinned=%d ready=%d comparing=%d visible=%d\n",
                    before.viewportPixels.width(), before.viewportPixels.height(), video->framing().viewportPixels.width(),
                    video->framing().viewportPixels.height(), int(captures->hasReference()), int(captures->canCompare()),
                    int(captures->comparing()), int(divider->isVisible()));
            }
            check(captures->comparing() && divider->isVisible(), "enter a fresh comparison");
        };
        const auto pinAndEnter = [&] {
            check(until([&] { return player.paused() && !player.frameStepInProgress() && captures->canPinReference(); })
                && captures->pinReference(), "pin a ready paused frame");
            enter();
        };
        activate(main);
        pinAndEnter();
        const QPoint start(76, 120), end(120, 150);
        const auto initial = video->framing();
        QTest::mouseClick(video, Qt::LeftButton, Qt::NoModifier, start);
        check(captures->comparing() && video->framing() == initial && player.paused(),
              "a click outside the divider leaves the comparison unchanged");
        QTest::mouseDClick(video, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, start);
        check(!captures->comparing() && !toggle->isEnabled() && captures->hasReference()
            && until([&] { return !player.paused() && player.position() > 1.12; }), "playing closes the divider but keeps A");
        auto *hint = control->findChild<QLabel *>("controlFrameHint");
        check(hint && !hint->isHidden() && hint->text() == QStringLiteral("暂停后可对比"),
              "the retained pin explains why comparison is unavailable during playback");
        player.setPaused(true);
        enter();
        player.seek(1.04);
        check(!toggle->isEnabled() && !captures->comparing() && captures->hasReference(), "a pending seek cannot compare");
        at(1.04, "seek settles before re-entering");
        enter();
        actions->get(Id::FrameBackward)->trigger();
        check(!captures->comparing() && !toggle->isEnabled(), "backward step returns to live");
        at(1, "step back to A");
        enter();
        actions->get(Id::FrameForward)->trigger();
        check(!captures->comparing() && !toggle->isEnabled(), "forward step returns to live");
        at(1.04, "step forward to B");
        enter();
        QSignalSpy invalidated(captures, &CaptureService::referenceInvalidated);
        actions->get(Id::FeatureMode)->trigger();
        QTest::mousePress(video, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, end);
        check(cleared() && invalidated.size() == 1, "an off-divider picture drag clears the old frame exactly once");
        pinAndEnter();
        actions->get(Id::StandardMode)->trigger();
        QSignalSpy volume(video, &VideoWidget::volumeStepsRequested);
        QWheelEvent wheel(start, video->mapToGlobal(start), {}, {0, -120}, Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(video, &wheel);
        check(volume.size() == 1 && captures->comparing(), "the regular mouse wheel still changes volume");
        QSignalSpy windowMoves(video, &VideoWidget::windowMoveRequested);
        QTest::mousePress(video, Qt::LeftButton, Qt::NoModifier, start);
        QMouseEvent move(QEvent::MouseMove, end, video->mapToGlobal(end), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(video, &move);
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, end);
        check(windowMoves.size() == 1 && captures->comparing() && invalidated.size() == 1,
              "a plain drag in regular mode moves the window without altering the view");
        QTest::mousePress(video, Qt::LeftButton, Qt::ControlModifier, start);
        QTest::mouseRelease(video, Qt::LeftButton, Qt::ControlModifier, end);
        check(cleared() && invalidated.size() == 2, "Ctrl-drag still pans in standard mode");
        pinAndEnter();
        const auto before = video->framing();
        main.resize(main.width() - 44, main.height());
        check(until([&] { return video->framing() != before && cleared(); }), "resize drops the old overlay");
        pinAndEnter();
        QSignalSpy swaps(video, &VideoWidget::frameSwapped);
        actions->get(Id::Fullscreen)->trigger();
        check(until([&] { return main.isFullScreen() && cleared() && !swaps.isEmpty()
            && video->size() == main.screen()->geometry().size(); }), "entering full screen discards the old projection");
        pinAndEnter();
        QTest::keyClick(video, Qt::Key_Escape);
        check(main.isFullScreen() && !captures->comparing() && captures->hasReference(), "Escape closes comparison before fullscreen");
        enter();
        swaps.clear();
        actions->get(Id::Fullscreen)->trigger();
        check(until([&] { return !main.isFullScreen() && cleared() && !swaps.isEmpty(); }),
              "restoring the window drops the fullscreen reference");
        const auto normalSize = main.size();
        main.resize(260, 230);
        check(until([&] { return video->width() == 260; }), "narrow comparison window");
        pinAndEnter();
        auto *notice = main.findChild<QLabel *>("referenceFrameNotice");
        check(video->geometry().contains(notice->geometry()) && notice->text().count("00:00:01.040") == 2
            && notice->accessibleName().contains(QStringLiteral("参考帧"))
            && !main.findChild<QLabel *>("playerOsd")->isVisible()
            && main.grab().save(evidence.filePath("narrow-comparison.png")),
            "small windows retain both timestamps and full accessible labels");
        main.resize(normalSize);
        check(until([&] { return cleared() && video->width() == normalSize.width(); }), "restore the inspection window");
        auto &host = main.sessionUi().host;
        host.setDetached(false);
        pinAndEnter();
        host.setVisible(true, false);
        check(until([&] { return !host.overlayVisible() && video->width() < normalSize.width() && cleared(); }),
              "docking the playlist invalidates a different physical viewport");
        actions->get(Id::ActualPixels)->trigger();
        check(video->framing().picture.size() == video->framing().displaySize,
              "actual size uses the remaining area beside the playlist");
        pinAndEnter();
        host.setVisible(false);
        check(until([&] { return cleared() && video->width() == normalSize.width(); }),
              "closing the dock clears the old projection");
        pinAndEnter();
        pendingComparisonCapture(*captures);
        check(cleared(), "the old layer stays empty after the delayed capture and rotation");
        pinAndEnter();
        const auto generation = player.generation();
        player.openFile(path);
        check(cleared() && player.generation() > generation, "reopening the same path cannot restore the previous image");
        check(until([&] { return player.canSeek(); }), "same-size video loaded");
        player.setPaused(true);
        pinAndEnter();
        const auto epoch = player.renderEpoch();
        player.setRendererReady(false);
        check(cleared() && player.renderEpoch() != epoch, "renderer loss clears the divider and reference immediately");
        player.setRendererReady(true);
        check(until([&] { return !player.recovering() && captures->canPinReference(); }) && cleared(),
              "renderer recovery does not resurrect old pixels");
        pinAndEnter();
        QTest::mousePress(divider, Qt::LeftButton);
        player.stop();
        check(cleared(), "stop releases an active divider grab");
    }

    void pendingComparisonCapture(CaptureService &captures)
    {
        auto *pool = QThreadPool::globalInstance();
        const int limit = pool->maxThreadCount();
        pool->setMaxThreadCount(1);
        QSemaphore entered, release;
        auto blocker = QtConcurrent::run([&] { entered.release(); release.acquire(); });
        auto cleanup = qScopeGuard([&] { release.release(); blocker.waitForFinished(); pool->setMaxThreadCount(limit); });
        check(entered.tryAcquire(1, 2000), "delay the comparison PNG worker");
        const auto pending = evidence.filePath("delayed");
        captures.setDirectory(pending);
        QSignalSpy saved(&captures, &CaptureService::saved);
        const auto old = video->framing();
        const auto version = player.videoTransformVersion();
        captures.viewport();
        auto *layer = main.findChild<QLabel *>("referenceFrameImage");
        layer->update();
        actions->get(Id::RotateNext)->trigger();
        check(until([&] { return player.videoRotation() == 90 && captures.canPinReference(); })
            && !captures.hasReference() && layer->isHidden() && layer->pixmap().isNull(),
            "rotation rejects the old queued paint before the PNG completes");
        release.release();
        blocker.waitForFinished();
        pool->setMaxThreadCount(limit);
        cleanup.dismiss();
        check(pool->waitForDone(5000) && until([&] { return QDir(pending).entryList(QDir::Files | QDir::Hidden).isEmpty(); })
            && saved.isEmpty(), "no stale PNG or success notification after rotation");
        const QJsonObject identity{{"generation",qint64(player.generation())},{"epoch",qint64(player.renderEpoch())},
            {"oldTransform",qint64(version)},{"currentTransform",qint64(player.videoTransformVersion())},
            {"oldPicture",QJsonArray{old.picture.x(),old.picture.y(),old.picture.width(),old.picture.height()}},
            {"order",QJsonArray{"request","rotate","complete"}},{"saved",saved.size()}};
        QFile log(evidence.filePath("late-comparison.json"));
        check(log.open(QFile::WriteOnly) && log.write(QJsonDocument(identity).toJson()) > 0, "save the delayed comparison identity");
    }

    void referenceComparison(bool verifyClipboard)
    {
        auto *captures = main.findChild<CaptureService *>();
        auto *pin = actions->get(Id::PinReferenceFrame);
        auto *toggle = actions->get(Id::ToggleReferenceFrame);
        auto *clear = actions->get(Id::ClearReferenceFrame);
        auto *picture = main.findChild<QMenu *>("referenceFrameMenu");
        auto *layer = main.findChild<QLabel *>("referenceFrameImage");
        auto *notice = main.findChild<QLabel *>("referenceFrameNotice");
        auto *pinButton = control->findChild<QToolButton *>("controlPinReferenceFrame");
        auto *toggleButton = control->findChild<QToolButton *>("controlToggleReferenceFrame");
        auto *clearButton = control->findChild<QToolButton *>("controlClearReferenceFrame");
        auto *current = control->findChild<QToolButton *>("controlCurrentFrame");
        auto *split = control->findChild<QToolButton *>("controlCompareFrames");
        auto *stamp = control->findChild<QLabel *>("controlPinnedTime");
        auto *thumbnail = control->findChild<QLabel *>("controlPinnedThumbnail");
        check(current && split && stamp && thumbnail, "the picture page has a reference summary and three display modes");
        const auto visible = [&] { return layer->isVisible() && notice->isVisible(); };
        const auto noReference = [&] {
            return !captures->hasReference() && !toggle->isEnabled() && !clear->isEnabled()
                && !visible() && layer->pixmap().isNull() && thumbnail->pixmap().isNull() && stamp->text().isEmpty()
                && !current->isVisible() && !toggleButton->isVisible() && !clearButton->isVisible() && !split->isVisible();
        };
        check(!pin->isEnabled() && noReference(), "reference operations are disabled without video");
        check(pinButton->defaultAction() == pin && toggleButton->defaultAction() == toggle
            && clearButton->defaultAction() == clear && picture->actions().contains(pin)
            && picture->actions().contains(toggle) && picture->actions().contains(clear),
            "the Picture menu and framing tab share all three reference actions");
        for (auto *button : {pinButton, toggleButton, clearButton})
            check(button->toolButtonStyle() != Qt::ToolButtonIconOnly && !button->text().isEmpty()
                && button->accessibleName() == button->text(), "the reference controls expose their visible labels");

        openVideo(evidence.filePath("marker.mkv"));
        actions->get(Id::RotateNext)->trigger();
        check(until([&] { return player.videoRotation() == 90 && pin->isEnabled(); }), "the rotated video can be pinned");
        const auto rgb = [](const QImage &image) { return image.convertToFormat(QImage::Format_RGB32); };
        const auto viewport = [&] { return rgb(captures->viewportImage()); };
        video->resetView();
        prime(1.04);
        const auto fit = viewport();
        actions->get(Id::SaveView2)->trigger();
        video->restoreView(8, {.505, .46});
        prime(.96);
        player.seek(1);
        at(1, "seek to the green marker and establish an undo point");
        actions->get(Id::SaveView1)->trigger();
        // A redraw after a seek can change a few channel values by one before
        // the map ever opens. Compare identical settled frames pixel for pixel.
        QTest::qWait(180);
        const auto green = viewport();
        check(greenMarker(green).isValid() && green.size() == video->framing().viewportPixels
            && video->zoomScale() == 8 && player.canUndoSeek(), "the 90-degree 8× crop contains the green marker");
        actions->get(Id::ControlWindowToggle)->setChecked(true);
        activate(*control);
        control->findChild<QTabWidget *>("controlTabs")->setCurrentIndex(1);
        auto *pad = control->findChild<FramingPad *>("controlPanPad");
        const bool hasMarker = until([&] { return greenMarker(pad->preview()).isValid(); });
        if (!hasMarker) {
            std::fprintf(stderr, "Navigation visible %d, enabled %d, paused %d/%d, ready %d/%d, %s",
                int(pad->isVisible()), int(pad->isEnabled()), int(player.paused()),
                int(player.pauseTarget()), int(!video->renderedBufferSize().isEmpty()), int(video->canCaptureTransform(player.videoTransformVersion())),
                QJsonDocument(NavigationProbe(*pad).counters()).toJson().constData());
            control->grab().save(evidence.filePath("navigator-missing.png"));
            pad->preview().save(evidence.filePath("navigator-unexpected.png"));
        }
        check(hasMarker && pad->preview().save(evidence.filePath("green-map.png")), "the navigator shows the green marker");
        check(!pad->mapOutline().isEmpty(), "the navigator outlines the current crop");
        const auto withMap = viewport();
        if (withMap != green) {
            green.save(evidence.filePath("green-without-map.png"));
            withMap.save(evidence.filePath("green-with-map.png"));
            std::fprintf(stderr, "Viewport sizes %dx%d, %dx%d, marker %d, %d: %d, %d\n",
                green.width(), green.height(), withMap.width(), withMap.height(), greenMarker(green).left(),
                greenMarker(green).top(), greenMarker(withMap).left(), greenMarker(withMap).top());
        }
        check(withMap == green, "the navigator does not appear in the viewport");
        check(noReference() && pinButton->isVisible() && !captures->pinnedReference(),
            "before pinning, reference management and display modes are hidden");
        QTest::mouseClick(pinButton, Qt::LeftButton);
        check(toggleButton->isEnabled() && clearButton->isEnabled() && !visible() && current->isChecked()
            && !toggleButton->isChecked() && !split->isChecked() && stamp->text() == "00:00:01.000"
            && thumbnail->isVisible() && !thumbnail->pixmap().isNull() && !captures->shownReference()
            && captures->pinnedReference() && rgb(captures->pinnedReference()->image) == green,
            "pinning keeps live video visible with a time and thumbnail from the pinned frame");
        const auto thumbnailKey = thumbnail->pixmap().cacheKey();
        QTest::mouseClick(current, Qt::LeftButton);
        check(current->isChecked() && !visible(), "clicking Current again does not change modes");

        activate(main);
        const auto playback = player.playbackIdentity();
        const auto beforeToggle = requests.size();
        clickMenuAction("referenceFrameMenu", toggle);
        check(visible() && notice->text().contains("00:00:01.000")
            && toggleButton->isChecked() && !current->isChecked() && toggleButton->accessibleName() == QStringLiteral("参考帧")
            && rgb(layer->grab().toImage()) == green, "the Picture menu shows the exact reference pixels with a separate time label");
        check(pad->preview().isNull() && !pad->mapOutline().isEmpty(),
            "showing a reference hides the live thumbnail but retains the geometry");
        QTest::mouseClick(toggleButton, Qt::LeftButton);
        check(visible() && toggleButton->isChecked() && thumbnail->pixmap().cacheKey() == thumbnailKey,
            "a second click on Reference keeps the pinned pixels and the same thumbnail");
        check(playback == player.playbackIdentity() && player.paused() && near(player.position(), 1)
            && player.canUndoSeek() && requests.size() == beforeToggle, "toggling the reference queues no playback operation");

        activate(*control);
        QTest::mouseClick(control->findChild<QToolButton *>("controlReferenceFrameForward"), Qt::LeftButton);
        check(!visible() && !toggleButton->isChecked() && toggle->isEnabled() && current->isChecked()
            && stamp->text() == "00:00:01.000" && thumbnail->pixmap().cacheKey() == thumbnailKey,
            "the framing-tab forward step returns to live and retains the reference");
        at(1.04, "forward step reaches the blue-marker frame");
        const auto blue = viewport();
        check(!blue.isNull() && blue != green && !greenMarker(blue).isValid(),
            "the next frame differs from the pinned green-marker frame");

        check(until([&] { return blueMarker(pad->preview()).isValid() && !greenMarker(pad->preview()).isValid(); })
            && pad->preview().save(evidence.filePath("blue-map.png")),
            "the navigator replaces the green marker with the blue one after a single step");
        const auto beforeRecall = requests.size();
        actions->get(Id::RecallView1)->trigger();
        check(requests.size() == beforeRecall && viewport() == blue && player.paused() && near(player.position(), 1.04)
            && toggle->isEnabled(), "recall after a step shows the new marker and preserves the unchanged reference");

        // Keep testing the reference lifecycle even if the desktop denies clipboard access.
        QStringList clipboardFailures;
        const auto checkOutputs = [&](const QImage &expected, const QString &name, const QString &time) {
            check(!expected.isNull() && viewport() == expected, "the image supplied to Copy matches the expected pixels");
            QString file;
            const auto screenshot = rgb(capture(Id::CaptureViewport, &file));
            check(screenshot == expected && QFileInfo(file).fileName().contains('-' + time + "s-viewport-"),
                "viewport PNG matches the shown frame, with its time in the filename");
            check(QFile::copy(file, evidence.filePath(name + "-viewport.png")), "retain viewport PNG");
            if (!verifyClipboard) return;
            if (video->selectingZoom() || video->fullViewPreviewActive())
                actions->get(Id::CopyViewport)->trigger();
            else
                QTest::mouseClick(control->findChild<QToolButton *>("controlCopyViewport"), Qt::LeftButton);
            const auto clipboard = rgb(QApplication::clipboard()->image());
            if (clipboard.isNull()) clipboardFailures << name + " (no image)";
            else {
                check(clipboard.save(evidence.filePath(name + "-clipboard.png")), "retain clipboard PNG");
                if (clipboard != expected) clipboardFailures << name + " (wrong pixels)";
            }
        };
        const auto cleanBlue = viewport();
        control->findChild<QTabWidget *>("controlTabs")->setCurrentIndex(0);
        check(viewport() == cleanBlue && cleanBlue == blue && pad->preview().isNull(), "closing navigation keeps the live pixels");
        control->findChild<QTabWidget *>("controlTabs")->setCurrentIndex(1);
        check(until([&] { return !pad->preview().isNull(); }), "restore navigation before checking PNG and clipboard");
        checkOutputs(blue, "live", "1.040");
        const auto liveSource = capture(Id::CaptureSource);
        QTest::mouseClick(toggleButton, Qt::LeftButton);
        check(visible() && viewport() == green && near(player.position(), 1.04) && player.paused(),
            "the pinned green view can be compared against the blue frame without moving playback");
        QTest::mouseClick(current, Qt::LeftButton);
        check(!visible() && current->isChecked() && viewport() == blue, "Current returns to blue without discarding green");
        QTest::mouseClick(toggleButton, Qt::LeftButton);
        main.findChild<VideoSurface *>()->dismissOsd();
        check(main.grab().save(evidence.filePath("reference-window.png"))
            && control->grab().save(evidence.filePath("reference-controls.png")), "retain the reference display and controls");
        checkOutputs(green, "reference", "1.000");
        check(capture(Id::CaptureSource) == liveSource && liveSource.size() == QSize(360, 640),
            "the full-frame screenshot still comes from the current live frame");

        auto *outline = main.findChild<QWidget *>("viewOutline");
        const auto start = video->rect().center();
        const auto end = start + QPoint(120, 90);
        const auto beginSelection = [&] {
            activate(main);
            actions->get(Id::ZoomToSelection)->trigger();
            QTest::mousePress(video, Qt::LeftButton, Qt::NoModifier, start);
            QMouseEvent move(QEvent::MouseMove, end, video->mapToGlobal(end), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(video, &move);
            check(outline->isVisible() && video->selectingZoom() && captures->hasReference(),
                "dragging an outline preserves the pinned frame");
        };
        beginSelection();
        check(visible() && main.grab().save(evidence.filePath("selection-on-reference.png")),
            "the reference and selection are visible together");
        checkOutputs(green, "selected-reference", "1.000");
        check(capture(Id::CaptureSource) == liveSource && outline->isVisible(),
            "a selection on a reference does not affect the current full-frame PNG");
        QTest::keyClick(video, Qt::Key_Escape);
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, end);
        check(!outline->isVisible() && visible() && viewport() == green,
            "canceling a selection leaves the pinned frame on screen");
        activate(*control);
        QTest::mouseClick(control->findChild<QToolButton *>("controlReferenceFrameBackward"), Qt::LeftButton);
        check(!visible() && toggle->isEnabled(), "the framing-tab backward step also returns to live");
        at(1, "backward step returns to the original green frame");
        check(greenMarker(viewport()) == greenMarker(green) && player.canUndoSeek(), "reverse step restores the marker without replacing the undo point");
        toggle->trigger();
        actions->get(Id::UndoSeek)->trigger();
        check(!visible() && toggle->isEnabled(), "undo returns to live while keeping the reference available");
        at(.96, "undo reaches the position recorded before fixing the reference");
        toggle->trigger();
        player.seek(1.04);
        check(!visible() && toggle->isEnabled(), "a manual seek returns to live and keeps the reference");
        at(1.04, "manual seek returns to the blue marker");

        toggle->trigger();
        video->setVideoTransform(std::nullopt);
        check(!captures->pinReference() && viewport() == green && visible(),
            "an unavailable live capture leaves the shown reference in place");
        video->setVideoTransform(player.videoTransformVersion());
        check(until([&] { return video->canCaptureTransform(player.videoTransformVersion()); }), "live output becomes available for replacement");
        QTest::mouseClick(pinButton, Qt::LeftButton);
        check(visible() && viewport() == blue && notice->text().contains("00:00:01.040")
            && stamp->text() == "00:00:01.040" && !thumbnail->pixmap().isNull() && thumbnail->pixmap().cacheKey() != thumbnailKey,
            "pinning over a reference replaces it with the actual live frame");

        auto *hold = control->findChild<QToolButton *>("controlFullView");
        QTest::mousePress(hold, Qt::LeftButton);
        check(!visible() && !toggle->isEnabled() && video->zoomScale() == 1, "hold to fit starts from live video");
        checkOutputs(fit, "full-preview", "1.040");
        check(outline->isVisible() && capture(Id::CaptureSource) == liveSource && video->fullViewPreviewActive(),
            "the preview outline is absent from both kinds of PNG");
        QTest::qWait(360);
        QTest::mouseRelease(hold, Qt::LeftButton);
        check(!visible() && toggle->isEnabled() && video->zoomScale() == 8,
            "releasing hold to fit restores the crop and keeps the reference");
        toggle->trigger();
        video->restoreView(video->zoomScale(), video->viewFocus());
        check(visible() && viewport() == blue, "an unchanged view preserves the pinned reference");

        toggle->trigger();
        const auto crop = video->framing();
        beginSelection();
        checkOutputs(blue, "selected-live", "1.040");
        check(outline->isVisible() && viewport() == blue && video->framing() == crop,
            "capturing the live selection excludes the visible outline");
        QTest::mouseRelease(video, Qt::LeftButton, Qt::NoModifier, end);
        check(noReference() && !outline->isVisible() && video->framing() != crop && video->canUndoSelection(),
            "committing a new crop invalidates the pinned frame");
        const auto selected = viewport();
        check(selected != blue, "the committed crop moves the marker");
        checkOutputs(selected, "committed", "1.040");
        check(capture(Id::CaptureSource) == liveSource, "selection changes only the viewport PNG");
        actions->get(Id::UndoSelection)->trigger();
        check(noReference() && video->framing() == crop && viewport() == blue && !video->canUndoSelection(),
            "selection undo restores the pixels without resurrecting the reference");
        pin->trigger();
        toggle->trigger();
        check(visible() && viewport() == blue, "explicit repinning works after selection undo");
        QSignalSpy invalidated(captures, &CaptureService::referenceInvalidated);
        actions->get(Id::SaveView1)->trigger();
        actions->get(Id::RecallView1)->trigger();
        check(visible() && viewport() == blue && invalidated.isEmpty(), "saving or recalling the same view retains a shown reference");
        actions->get(Id::RecallView2)->trigger();
        check(noReference() && invalidated.size() == 1 && viewport() == fit, "changing the visible crop invalidates the reference once");
        actions->get(Id::RecallView1)->trigger();
        check(noReference() && viewport() == blue && invalidated.size() == 1, "recalling the crop shows the current frame only");
        pin->trigger();
        toggle->trigger();
        player.setPaused(false);
        check(until([&] { return !player.paused() && player.position() > 1.16; }) && visible() && viewport() == blue,
            "live playback advances while the pinned frame remains visible");
        toggle->trigger();
        check(!visible() && !player.paused() && viewport() != blue, "returning to live shows the advancing video");
        player.setPaused(true);
        check(until([&] { return player.paused(); }), "pause for framing and lifecycle checks");

        const auto pinAndShow = [&] {
            check(until([&] { return pin->isEnabled(); }), "live frame available before pinning");
            pin->trigger();
            toggle->trigger();
            check(visible(), "show the pinned frame before the next operation");
        };
        toggle->trigger();
        actions->get(Id::ZoomOut)->trigger();
        check(until([&] { return noReference() && near(video->zoomScale(), 8 / 1.15); })
            && main.findChild<QLabel *>("playerOsd")->text().contains(QStringLiteral("重新固定")),
            "a zoom change discards the reference and shows a repin hint");
        pinAndShow();
        const auto beforePan = video->framing();
        video->panBy({35, 28});
        check(video->framing() != beforePan && noReference(), "a visible pan discards the reference");
        pinAndShow();
        const auto beforeResize = video->framing().viewportPixels;
        main.resize(main.width() - 100, main.height());
        check(until([&] { return video->framing().viewportPixels != beforeResize && noReference(); }),
            "a physical viewport resize discards the reference");
        pinAndShow();
        actions->get(Id::RotateNext)->trigger();
        check(until([&] { return player.videoRotation() == 180 && noReference(); }), "a confirmed rotation discards the reference");

        pinAndShow();
        player.openFile(fixtures.filePath("grid.mp4"));
        player.openFile(fixtures.filePath("portrait.mp4"));
        check(noReference() && !pin->isEnabled(), "rapid file replacement releases the old reference immediately");
        check(until([&] { return player.path() == fixtures.filePath("portrait.mp4") && pin->isEnabled(); })
            && noReference(), "the replacement file starts without a reference");
        pinAndShow();
        const auto epoch = player.renderEpoch();
        auto *parent = video->parentWidget();
        const auto geometry = video->geometry();
        QWidget otherWindow;
        video->setParent(&otherWindow);
        const bool clearedOnRebuild = player.renderEpoch() > epoch && noReference() && !pin->isEnabled();
        video->setParent(parent);
        video->setGeometry(geometry);
        video->lower();
        video->show();
        check(clearedOnRebuild, "destroying the OpenGL context releases the reference");
        check(until([&] { return pin->isEnabled(); }) && noReference(), "the recovered renderer starts without a reference");
        pinAndShow();
        QTest::mouseClick(clearButton, Qt::LeftButton);
        check(noReference() && pin->isEnabled(), "clearing from the framing tab returns to live and releases the image");
        pinAndShow();
        player.stop();
        check(noReference() && !pin->isEnabled(), "stopping releases the reference and disables the controls");
        if (!verifyClipboard) {
            navigationLifetime();
            return;
        }
        if (!clipboardFailures.isEmpty())
            std::fprintf(stderr, "Clipboard failures: %s\n", qPrintable(clipboardFailures.join(", ")));
        check(clipboardFailures.isEmpty(), "clipboard matches both live and reference frames");
    }

    void navigationLifetime()
    {
        auto *pad = control->findChild<FramingPad *>("controlPanPad");
        auto *tabs = control->findChild<QTabWidget *>("controlTabs");
        auto *captures = main.findChild<CaptureService *>();
        NavigationProbe probe(*pad);
        actions->get(Id::ControlWindowToggle)->setChecked(true);
        tabs->setCurrentIndex(1);
        openVideo(evidence.filePath("marker.mkv"));
        actions->get(Id::RotateReset)->trigger();
        check(until([&] { return player.videoRotation() == 0 && pad->isEnabled(); }), "start navigator races unrotated");
        video->restoreView(2, {.5, .5});
        prime(1);
        check(until([&] { return greenMarker(pad->preview()).isValid(); }), "start on the visible green frame");

        const auto hold = [&] {
            check(until([&] { return pad->isEnabled() && !pad->preview().isNull() && !probe.pending(); }),
                  "start with one valid cached image and no outstanding work");
            tabs->setCurrentIndex(0);
            probe.delayNext();
            tabs->setCurrentIndex(1);
            const bool held = until([&] { return probe.delayed(); });
            check(held && pad->preview().isNull() && probe.pending() == 1, "delay a real readback before the queued publish");
        };
        int rejected = 0;
        const auto rejectLate = [&](const char *message) {
            check(until([&] { return !pad->preview().isNull() && probe.pending() == 1; }),
                  "the newer navigator image arrived first");
            const auto current = pad->preview();
            const auto identity = current.cacheKey();
            const auto stale = probe.stale(), published = probe.published();
            probe.release();
            check(probe.stale() == stale + 1 && probe.published() == published && !probe.pending()
                && current == pad->preview() && identity == pad->preview().cacheKey(), message);
            ++rejected;
        };
        const auto stale = probe.stale();
        hold();
        player.seek(1.04);
        at(1.04, "the next seek resolves to the blue marker");
        rejectLate("a late green frame cannot overwrite a newer seek");
        check(blueMarker(pad->preview()).isValid() && !greenMarker(pad->preview()).isValid(),
              "the late marker never reappears");
        prime(1);
        check(until([&] { return greenMarker(pad->preview()).isValid(); }), "recover the original marker before rotation");
        for (int angle : {90, 180, 270, 0}) {
            hold();
            const auto reads = probe.reads();
            actions->get(Id::RotateNext)->trigger();
            check(until([&] { return player.videoRotation() == angle && pad->isEnabled(); }), "wait for the target angle");
            rejectLate("a late image from the previous direction is rejected");
            const auto image = pad->preview();
            QTest::qWait(250);
            check(probe.reads() == reads + 1 && image.cacheKey() == pad->preview().cacheKey() && !probe.pending(),
                  "a delayed redraw at the same angle and PTS never creates a second image");
            const auto marker = greenMarker(image);
            const auto p = ViewGeometry::rotatedFocus({.5, 166.0 / 360}, angle);
            check(marker.isValid() && std::abs(marker.center().x() - p.x() * image.width()) < 2
                && std::abs(marker.center().y() - p.y() * image.height()) < 2
                && (image.width() > image.height()) == (angle % 180 == 0)
                && image.save(evidence.filePath(QString("map-%1.png").arg(angle))),
                "the navigator marker agrees with the rotated display, including portrait bounds");
        }

        hold();
        tabs->setCurrentIndex(0);
        tabs->setCurrentIndex(1);
        rejectLate("a late image from the previous tab visit is rejected even at the same PTS");

        hold();
        check(captures->pinReference() && captures->canCompare(), "pin before a late map reply");
        captures->toggleComparison();
        const auto beforeSplit = probe.stale(), shown = probe.published();
        probe.release();
        check(captures->comparing() && pad->preview().isNull() && !probe.pending()
            && probe.published() == shown && probe.stale() == beforeSplit + 1,
            "a late map reply cannot publish during comparison");
        ++rejected;
        captures->clearReference();
        hold();
        check(captures->pinReference(), "pin while navigation is pending");
        captures->toggleReference();
        check(captures->shownReference() && pad->preview().isNull(), "a reference suppresses the incoming live preview");
        const auto published = probe.published(), beforeReference = probe.stale();
        probe.release();
        check(pad->preview().isNull() && !probe.pending() && probe.published() == published && probe.stale() == beforeReference + 1,
              "no late live result is shown over a reference");
        ++rejected;
        captures->clearReference();
        check(until([&] { return !pad->preview().isNull(); }), "return to the current image after a reference");

        hold();
        player.openFile(fixtures.filePath("portrait.mp4"));
        player.openFile(fixtures.filePath("grid.mp4"));
        player.setInitialPaused(true);
        check(until([&] { return player.path() == fixtures.filePath("grid.mp4") && player.paused() && pad->isEnabled(); }),
              "rapid media replacement commits only the last clip");
        rejectLate("a late marker from another clip cannot cover the new grid");
        const auto grid = pad->preview();
        const auto red = grid.pixelColor(grid.width() / 8, grid.height() / 20);
        check(red.red() > 180 && red.green() < 100, "the new grid is visible in the correct orientation");

        hold();
        const auto epoch = player.renderEpoch();
        auto *parent = video->parentWidget();
        const auto geometry = video->geometry();
        QWidget other;
        video->setParent(&other);
        video->setParent(parent);
        video->setGeometry(geometry);
        video->lower();
        video->show();
        check(until([&] { return player.renderEpoch() > epoch && !player.recovering() && pad->isEnabled(); }),
              "a real context rebuild restores navigation");
        rejectLate("an old OpenGL context cannot publish after renderer recovery");
        check(rejected == 10 && probe.stale() >= stale + rejected && probe.players() == 1,
              "all ten forced late replies were rejected by one playback instance");
        player.stop();
        check(until([&] { return pad->preview().isNull() && !probe.pending() && !pad->isEnabled(); }),
              "stop releases the map and all requests");
        QFile report(evidence.filePath("navigation-races.json"));
        check(probe.accountedFor(), "every navigation request finished exactly once");
        auto counters = probe.counters();
        counters["rejectedTestReplies"] = rejected;
        const auto json = QJsonDocument(counters).toJson();
        check(report.open(QIODevice::WriteOnly) && report.write(json) == json.size(), "record delayed reply counters");
    }

    void renderTimeout()
    {
        openVideo(fixtures.filePath("motion-4k.mp4"));
        activate(main);
        const auto frames = readTimestamps(evidence.filePath("4k-frames.json"));
        constexpr double from = 1.266667;
        const double target = previousFrame(frames, from);
        prime(target);
        const auto expected = displayedRows(*video);
        prime(from);
        check(maxChannelDifference(displayedRows(*video), expected) > 1, "the 4K start and target frames are distinct");

        RestartClock clock(player, true);
        check(until([&] { return clock.droppedFrames() >= 0; }), "read the video output drop counter");
        bool shown = false;
        const auto connection = QObject::connect(video, &QOpenGLWidget::frameSwapped, &main, [&] {
            if (!shown) shown = maxChannelDifference(displayedRows(*video), expected) <= 1;
        });
        const auto disconnect = qScopeGuard([&] { QObject::disconnect(connection); });
        requests.clear();
        const auto before = clock.droppedFrames();
        const auto pressed = now();
        key(QEvent::KeyPress, Qt::Key_Z);
        key(QEvent::KeyRelease, Qt::Key_Z);

        // Keep the GUI blocked past the deadline for the frame and any redraw.
        std::this_thread::sleep_for(std::chrono::milliseconds(950));
        const auto dropped = clock.droppedFrames();
        std::printf("4K render stall %.1f ms, dropped frames %lld -> %lld\n", milliseconds(now() - pressed),
            static_cast<long long>(before), static_cast<long long>(dropped));
        check(clock.lastRestart() > pressed && dropped > before, "a render deadline expires while the GUI is blocked");

        check(until([&] { return shown && !player.seekInProgress(); }) && near(player.position(), target) && player.paused()
            && operationCount(requests, "frame-back-step ") == 1 && operationCount(requests, "seek ") == 0,
            "the window presents the target after the timeout without another seek");
        check(maxChannelDifference(displayedRows(*video), expected) <= 1, "the paused viewport retains the recovered target frame");
    }

    void slowSettings(SettingsWritePause &write)
    {
        openVideo(fixtures.filePath("motion-4k.mp4"));
        activate(main);
        const auto frames = readTimestamps(evidence.filePath("4k-frames.json"));
        constexpr double from = 1.266667;
        const double target = previousFrame(frames, from);
        prime(target);
        const auto expected = displayedRows(*video);
        prime(from);
        check(maxChannelDifference(displayedRows(*video), expected) > 1, "the 4K start and target frames are distinct");

        session.saveWindows();
        SettingsStore reader(evidence.filePath("config"));
        const auto initialVolume = reader.load().volume;
        const auto release = qScopeGuard([&] { write.resume.release(); });
        write.arm();
        player.setVolume(35);
        check(until([&] { return write.entered.load() != 0; }) && write.active() && !write.onGuiThread.load(),
            "the delayed settings write reaches the disk pause on a worker");

        QTimer::singleShot(0, &main, [&] { QTest::keyClick(video, Qt::Key_F7); });
        check(until([&] { return control->isVisible(); }) && write.active(),
            "the window responds to F7 during the slow settings write");
        actions->get(Id::ControlWindowToggle)->setChecked(false);
        activate(main);

        qint64 shown = 0;
        const auto connection = QObject::connect(video, &QOpenGLWidget::frameSwapped, &main, [&] {
            if (!shown && maxChannelDifference(displayedRows(*video), expected) <= 1) shown = now();
        });
        const auto disconnect = qScopeGuard([&] { QObject::disconnect(connection); });
        requests.clear();
        const auto pressed = now();
        key(QEvent::KeyPress, Qt::Key_Z);
        key(QEvent::KeyRelease, Qt::Key_Z);
        check(until([&] { return shown && !player.seekInProgress() && near(player.position(), target); }) && write.active()
            && player.paused() && operationCount(requests, "frame-back-step ") == 1 && operationCount(requests, "seek ") == 0,
            "one backward step displays the correct paused 4K frame before the settings write resumes");
        std::printf("4K %.6f -> %.6f, displayed in %.1f ms during the settings write\n", from, target, milliseconds(shown - pressed));

        player.setVolume(46);
        player.setVolume(57);
        QTest::qWait(900);
        check(write.active() && reader.load().volume == initialVolume, "new settings wait behind the active write");
        write.resume.release();
        check(until([&] { return reader.load().volume == 57; }), "the latest queued settings reach disk while the window is open");
        std::printf("First settings write held for %.1f ms\n", milliseconds(write.resumed.load() - write.entered.load()));

        write.arm();
        player.setVolume(74);
        check(until([&] { return write.entered.load() != 0; }) && write.active() && !write.onGuiThread.load(),
            "an older background write is in progress before closing");
        player.setAudioPreferences(restartVolume, true);
        const std::jthread releaseOnClose([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            write.resume.release();
        });
        check(main.close() && write.resumed.load() != 0, "normal close waits for the active write");
        const auto saved = reader.load();
        check(saved.volume == restartVolume && saved.muted, "normal close persists the newest volume and mute state");
    }

    void time4K(bool study = false, const QString &media = {}, DecoderProbe *audit = nullptr)
    {
        openVideo(media.isEmpty() ? fixtures.filePath("motion-4k.mp4") : media);
        if (audit) audit->beginSteps();
        auto *hwdec = mpv_get_property_string(player.handle(), "hwdec-current");
        const auto decoder = QString::fromUtf8(hwdec);
        mpv_free(hwdec);
        if (audit) check(!decoder.isEmpty(), "the decoder study has a confirmed initial path");
        else check(decoder == "no", "4K comparison uses software decoding");
        activate(main);
        const auto viewport = video->size() * video->devicePixelRatioF();
        video->makeCurrent();
        const auto *renderer = video->context()->functions()->glGetString(GL_RENDERER);
        std::printf("4K viewport %dx%d pixels, %.2f Hz, GL %s\n", viewport.width(), viewport.height(),
            main.screen()->refreshRate(), reinterpret_cast<const char *>(renderer));
        video->doneCurrent();
        QVector<qsizetype> keys;
        const auto frames = readTimestamps(evidence.filePath("4k-frames.json"), &keys);
        check(!keys.isEmpty() && keys.first() == 0, "4K frame table includes the initial keyframe");
        const auto frameIndex = [&](double time) {
            const auto it = std::ranges::find_if(frames, [=](double pts) { return near(pts, time); });
            if (it == frames.end()) throw std::runtime_error("timestamp missing from ffprobe frame table");
            return it - frames.begin();
        };
        const auto distance = [&](qsizetype index) {
            return index - *std::prev(std::upper_bound(keys.cbegin(), keys.cend(), index));
        };
        RestartClock clock(player);
        const auto start = now();
        QJsonArray timings;
        const auto step = [&](double from, double target, const QByteArray &expected, const QString &scenario) {
            const bool forward = target > from;
            const auto beforeDecoder = audit ? audit->current() : QString();
            check(near(player.position(), from), "step starts on the expected frame");
            const auto initial = displayedRows(*video);
            check(!initial.isEmpty() && initial.size() == expected.size() && maxChannelDifference(initial, expected) > 1,
                  "sampled framebuffer rows distinguish adjacent 4K frames");
            bool readable = true;
            qint64 shown = 0, positionUpdated = 0;
            const auto position = QObject::connect(&player, &Player::positionChanged, &main, [&](double seconds) {
                if (!positionUpdated && near(seconds, target)) positionUpdated = now();
            });
            const auto disconnectPosition = qScopeGuard([&] { QObject::disconnect(position); });
            const auto connection = QObject::connect(video, &QOpenGLWidget::frameSwapped, &main, [&] {
                if (shown) return;
                const auto swapped = now();
                const auto actual = displayedRows(*video);
                readable = readable && actual.size() == expected.size();
                if (maxChannelDifference(actual, expected) <= 1) shown = swapped;
            });
            const auto disconnect = qScopeGuard([&] { QObject::disconnect(connection); });
            requests.clear();
            const auto pressed = now();
            const auto shortcut = forward ? Qt::Key_D : Qt::Key_Z;
            key(QEvent::KeyPress, shortcut);
            key(QEvent::KeyRelease, shortcut);
            const bool reached = until([&] {
                return shown && (forward || clock.lastRestart() > pressed) && !player.seekInProgress()
                    && player.paused() && near(player.position(), target);
            });
            const auto commands = operationCount(requests, forward ? "frame-step " : "frame-back-step ");
            if (!reached || commands != 1) {
                for (auto *name : {"time-pos", "video-pts", "audio-pts", "estimated-frame-number", "pause"}) {
                    auto *value = mpv_get_property_string(player.handle(), name);
                    std::fprintf(stderr, "mpv %s = %s\n", name, value ? value : "unavailable");
                    mpv_free(value);
                }
                std::fprintf(stderr, "Expected %.6f -> %.6f, position %.9f, matched %d, difference %d, paused %d, commands %lld\n",
                    from, target, player.position(), int(shown != 0), maxChannelDifference(displayedRows(*video), expected),
                    int(player.paused()), static_cast<long long>(commands));
            }
            check(readable, "all framebuffer samples through the matching swap were readable");
            check(reached && commands == 1,
                "one shortcut shows the independent 4K reference frame and stays paused");
            // A forward step can advance the decoder without starting a seek.
            const auto engine = clock.lastRestart();
            std::printf("4K %s %.6f -> %.6f, key to swap %.3f ms\n",
                        qPrintable(scenario), from, player.position(), milliseconds(shown - pressed));
            const auto reads = operationCount(requests, "get time-pos");
            check(positionUpdated >= pressed && (!forward || reads <= 1), "application time updated with at most one forward fallback read");
            const auto fromIndex = frameIndex(from), targetIndex = frameIndex(target);
            check(targetIndex - fromIndex == (forward ? 1 : -1), "matched adjacent presentation frames");
            QJsonObject sample{{"scenario", scenario}, {"from", from}, {"target", target}, {"confirmed", player.position()},
                {"fromFrame", fromIndex}, {"targetFrame", targetIndex}, {"fromKeyDistance", distance(fromIndex)},
                {"targetKeyDistance", distance(targetIndex)}, {"keyToPositionMs", milliseconds(positionUpdated - pressed)},
                {"commands", qint64(commands)}, {"paused", player.paused()}, {"hwdec", decoder},
                {"qt", qVersion()}, {"mpv", player.runtimeVersion()}, {"refresh", main.screen()->refreshRate()},
                {"dpr", video->devicePixelRatioF()},
                {"viewportWidthPx", viewport.width()}, {"viewportHeightPx", viewport.height()},
                {"positionReads", int(reads)},
                {"keyMs", milliseconds(pressed - start)}, {"swapMs", milliseconds(shown - start)},
                {"keyToSwapMs", milliseconds(shown - pressed)}};
            if (engine > pressed) {
                sample["restartMs"] = milliseconds(engine - start);
                sample["keyToRestartMs"] = milliseconds(engine - pressed);
            }
            if (audit) {
                sample["decoderBefore"] = beforeDecoder;
                sample["decoderAfter"] = audit->current();
                sample["entry"] = player.playbackIdentity().entry;
                sample["generation"] = qint64(player.generation());
            }
            timings.append(sample);
        };
        const auto afterSeek = [&](double from) {
            const double target = previousFrame(frames, from);
            prime(target);
            const auto expected = displayedRows(*video);
            prime(from);
            step(from, target, expected, "after-seek");
        };
        const bool highRate = audit && frames.size() == 2400;
        if (highRate) {
            check(keys.size() >= 4 && near(frames[1], 1. / 60) && keys.last() + 1 < frames.size(),
                  "60 fps study has usable keyframes and neighbors");
            for (const auto index : {keys.at(1), keys.at(keys.size() / 2), keys.last()}) {
                afterSeek(frames[index]);
                afterSeek(frames[index + 1]);
            }
        } else {
            for (double from : {1.266667, 4.733333, 8.833333, 11.566667, 13.766667, 16.333333})
                afterSeek(from);
        }
        if (study) {
            QVector<qsizetype> eligible;
            for (auto index : keys)
                if (index >= 2 && index + 2 < frames.size()) eligible.append(index);
            check(eligible.size() >= 2, "two real 4K keyframes have two neighbors on each side");
            for (const auto index : {eligible[eligible.size() / 3], eligible[2 * eligible.size() / 3]}) {
                const auto it = frames.cbegin() + index;
                std::printf("4K keyframe %lld at %.6f s\n", static_cast<long long>(index), *it);
                for (int i = -1; i <= 2; ++i) afterSeek(it[i]);
                QList<QByteArray> rows;
                for (int i = -2; i <= 2; ++i) {
                    prime(it[i]);
                    rows.append(displayedRows(*video));
                }
                // No intervening seeks, so timing includes the preceding step's decoder state.
                for (int i = 2; i > -2; --i) step(it[i], it[i - 1], rows[i + 1], "backward");
                for (int i = -2; i < 2; ++i) step(it[i], it[i + 1], rows[i + 3], "forward");
            }
        }
        QFile log(evidence.filePath("4k-timings.json"));
        const auto data = QJsonDocument(timings).toJson();
        check(log.open(QIODevice::WriteOnly) && log.write(data) == data.size() && log.flush(), "write 4K timing samples");

        const auto heldFrom = highRate ? frames.at(530) : 8.833333;
        const auto heldTarget = highRate ? frames.at(529) : 8.8;
        prime(heldFrom);
        const auto before = displayedRows(*video);
        requests.clear();
        key(QEvent::KeyPress, Qt::Key_Z);
        for (int repeat = 0; repeat < 24; ++repeat) {
            QTest::qWait(40);
            key(QEvent::KeyPress, Qt::Key_Z, true);
        }
        key(QEvent::KeyRelease, Qt::Key_Z);
        at(heldTarget, "holding and releasing the custom key produces one reverse step");
        QTest::qWait(250);
        check(near(player.position(), heldTarget) && operationCount(requests, "frame-back-step ") == 1,
              "holding past engine completion does not queue another step");
        QTest::keyClick(video, Qt::Key_D);
        at(heldFrom, "D advances to the original 4K frame once");
        QTest::qWait(100);
        check(maxChannelDifference(displayedRows(*video), before) <= 1 && operationCount(requests, "frame-step ") == 1,
              "the 4K image returns to the original without additional stepping");
    }
};
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    app.setApplicationName("zopana");
    std::setlocale(LC_NUMERIC, "C");
    const auto args = app.arguments();
    const bool reference = args.size() == 4 && (args[3] == "--reference" || args[3] == "--reference-images");
    const bool renderTimeout = args.size() == 4 && args[3] == "--render-timeout";
    const bool slowSettings = args.size() == 4 && args[3] == "--slow-settings";
    const bool readSettings = args.size() == 4 && args[3] == "--read-slow-settings";
    const bool study = (args.size() == 4 || args.size() == 5) && args[3] == "--study";
    const bool decoderStudy = args.size() == 6 && args[3] == "--study-decoder";
    const bool cadence = args.size() == 5 && args[3] == "--cadence";
    const bool compare = (args.size() == 5 || args.size() == 6) && args[3] == "--compare";
    if (!reference && !compare && !renderTimeout && !slowSettings && !readSettings && !study
        && !decoderStudy && !cadence && args.size() != 3) return 2;
    try {
        if (slowSettings) {
            SettingsWritePause write;
            Probe probe(args[1], args[2], [&] { write.beforeWrite(); });
            probe.bindShortcut();
            probe.slowSettings(write);
            std::puts("COMPLETE slow settings");
            return 0;
        }
        Probe probe(args[1], args[2]);
        if (compare) {
            probe.compareViewport(args[4].toDouble(), args.value(5) == "--clipboard");
            std::puts("COMPLETE sliding comparison");
            return 0;
        }
        if (readSettings) {
            check(probe.player.volumeTarget() == restartVolume && probe.player.muteTarget(),
                "a new player process restores the last volume and mute state");
            check(probe.main.close(), "the restarted window closes normally");
            std::puts("COMPLETE settings restart");
            return 0;
        }
        if (reference) {
            probe.referenceComparison(args[3] == "--reference");
            std::puts("COMPLETE reference comparison");
            return 0;
        }
        probe.bindShortcut();
        if (decoderStudy || cadence) {
            probe.player.setMuted(true);
            const auto start = now();
            DecoderProbe audit(probe.player, [start] { return (now() - start) / 1000; });
            check(audit.get("hwdec") == "no", "study starts from the software default");
            auto info = audit.request(args[4]);
            check(info["code"].toInt(-1) == 0 && info["setting"].toString() == args[4], "study decoder request accepted");
            if (cadence) {
                for (const auto &name : {QString("cfr"), QString("vfr")}) {
                    probe.compareFrames(name, &audit);
                    info[name] = audit.endSteps();
                }
            } else {
                probe.time4K(true, args[5], &audit);
                info["format"] = audit.endSteps();
            }
            info["changes"] = audit.takeEvents();
            QFile report(QDir(args[2]).filePath("decoder.json"));
            const auto bytes = QJsonDocument(info).toJson();
            check(report.open(QFile::WriteOnly | QFile::NewOnly) && report.write(bytes) == bytes.size() && report.flush(),
                  "decoder evidence saved");
            std::puts("COMPLETE decoder study");
            return 0;
        }
        if (study) {
            probe.player.setMuted(true);
            probe.time4K(true, args.value(4));
            return 0;
        }
        if (renderTimeout) {
            probe.renderTimeout();
            std::puts("COMPLETE render timeout");
            return 0;
        }
        probe.compareFrames("cfr");
        probe.compareFrames("vfr");
        probe.transport();
        probe.retryAndCancellation();
        probe.rendererRecovery();
        probe.unavailableMedia();
        probe.framing();
        probe.time4K();
        std::puts("COMPLETE frame step");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        return 1;
    }
}
