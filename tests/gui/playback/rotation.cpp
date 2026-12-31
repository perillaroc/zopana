#include "app/uilanguage.h"
#include "capture/captureservice.h"
#include "ui/mainwindow.h"
#include "ui/window/windowsizing.h"
#include "ui/actions/playeractions.h"
#include "ui/playlist/playlisthost.h"
#include "app/sessioncontroller.h"
#include "ui/dialogs/settingsdialog.h"
#include "ui/window/videosurface.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QOpenGLFunctions>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSet>
#include <QSignalSpy>
#include <QSplitter>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>
#include <QTransform>
#include <QWheelEvent>
#include <QWindow>
#include <QtConcurrentRun>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>

namespace {
constexpr std::array angles{0, 90, 180, 270};
const QString cornerOrders[]{"RGBY", "BRYG", "YBGR", "GYRB"};

QJsonArray dimensions(QSize size) { return {size.width(), size.height()}; }
QJsonArray rectangle(QRect rect) { return {rect.x(), rect.y(), rect.width(), rect.height()}; }

bool until(auto predicate, int timeout = 6000)
{
    QElapsedTimer clock;
    clock.start();
    bool ready = predicate();
    while (!ready && clock.elapsed() < timeout) {
        QTest::qWait(15);
        ready = predicate();
    }
    return ready;
}

QRect pictureBounds(const QImage &image)
{
    if (image.isNull()) return {};
    const QPoint center = image.rect().center();
    const auto lit = [&](int x, int y) {
        const auto color = image.pixel(x, y);
        return qRed(color) + qGreen(color) + qBlue(color) > 50;
    };
    int left = 0, right = image.width() - 1, top = 0, bottom = image.height() - 1;
    while (left <= right && !lit(left, center.y())) ++left;
    while (right >= left && !lit(right, center.y())) --right;
    while (top <= bottom && !lit(center.x(), top)) ++top;
    while (bottom >= top && !lit(center.x(), bottom)) --bottom;
    if (left > right || top > bottom) return {};
    return QRect(QPoint(left, top), QPoint(right, bottom));
}

QString corners(const QImage &image)
{
    const auto rect = pictureBounds(image);
    if (rect.isEmpty()) return {};
    const std::array colors{qRgb(232,44,53), qRgb(40,217,103), qRgb(48,108,235), qRgb(239,202,50)};
    QString order;
    for (double v : {.045, .955}) {
        for (double u : {.045, .955}) {
            const auto pixel = image.pixel(rect.x() + qRound((rect.width()-1)*u), rect.y() + qRound((rect.height()-1)*v));
            int best = 100 * 100;
            char label = '?';
            for (size_t i = 0; i < colors.size(); ++i) {
                const auto target = colors[i];
                const int r = qRed(pixel)-qRed(target), g = qGreen(pixel)-qGreen(target), b = qBlue(pixel)-qBlue(target);
                const int score = r*r + g*g + b*b;
                if (score < best) { best = score; label = "RGBY"[i]; }
            }
            order.append(QLatin1Char(label));
        }
    }
    return order;
}

QRect changedPixels(const QImage &before, const QImage &after, int threshold=30)
{
    if (before.size() != after.size()) return {};
    int left = after.width(), right = -1, top = after.height(), bottom = -1;
    for (int y = 0; y < after.height(); ++y) {
        const auto *a = reinterpret_cast<const QRgb *>(before.constScanLine(y));
        const auto *b = reinterpret_cast<const QRgb *>(after.constScanLine(y));
        for (int x = 0; x < after.width(); ++x) {
            if (std::abs(qRed(a[x])-qRed(b[x])) + std::abs(qGreen(a[x])-qGreen(b[x])) + std::abs(qBlue(a[x])-qBlue(b[x])) <= threshold) continue;
            left = std::min(left,x); right = std::max(right,x);
            top = std::min(top,y); bottom = y;
        }
    }
    if (left > right || top > bottom) return {};
    return QRect(QPoint(left,top),QPoint(right,bottom));
}

Player &initialize(Player &player)
{
    if (!player.initialize()) throw std::runtime_error("initialize libmpv");
    return player;
}

struct Sample {
    const char *file;
    QSize unrotated;
    int metadataRotation = 0;
};

class Probe
{
public:
    Probe(QDir fixtures, QDir output, QJsonObject &report)
        : window_(initialize(player_)), settings_(output.filePath("config")), history_(output.filePath("data")),
          session_(player_, window_, settings_, history_, settings_.load(), UiLanguage::SimplifiedChinese), observer_(mpv_create_client(player_.handle(),"rotation-probe"),mpv_destroy),
          fixtures_(std::move(fixtures)), output_(std::move(output)), report_(report)
    {
        require(observer_ != nullptr, "event observer created");
        QObject::connect(&player_, &Player::videoSizeChanged, &window_, [this](QSize size) { display_ = size; });
        QObject::connect(&player_, &Player::mediaChanged, &window_, [this](auto state) {
            if (state == Player::State::Loading && !player_.lastLoadWasRecovery()) player_.setInitialPaused(openPaused_);
        });
        player_.setMuted(true);
        window_.resize(1120, 760);
        window_.show(); window_.raise(); window_.activateWindow();
        require(until([&] { return video_->rendererReady(); }), "OpenGL renderer created");
        require(QTest::qWaitForWindowActive(&window_), "window accepts viewing shortcuts");
        dpr_ = window_.windowHandle()->devicePixelRatio();
        report_["qt"] = qVersion();
        report_["mpv"] = property("mpv-version").toString();
        report_["dpr"] = dpr_;
        report_["widgetDpr"] = video_->devicePixelRatioF();
        report_["screen"] = window_.screen()->name();
        report_["availableGeometryDip"] = rectangle(window_.screen()->availableGeometry());
        report_["qtAvailableScreens"] = int(QGuiApplication::screens().size());
    }

    ~Probe() { window_.close(); player_.shutdown(); }

    void run(double expectedDpr)
    {
        require(dpr_ == expectedDpr && video_->devicePixelRatioF() == dpr_, "window and widget DPR match the requested sample");
        if (qApp->arguments().value(4) == "--pixels") {
            pixelRulers();
            return;
        }
        if (qApp->arguments().value(4) == "--stalled-open") {
            delayedFirstFrame();
            supersededDropCheck();
            return;
        }
        compactWindow();
        standardDrag();
        const Sample grid{"grid.mp4",{960,540}}, sar{"sar.mp4",{960,540}}, rotated{"sar-90.mp4",{960,540},90};
        const Sample square{"square.mp4",{722,722}}, wide{"wide-1080.mp4",{1920,1080}};
        const Sample portrait{"portrait.mp4",{540,960}};
        delayedFirstFrame();
        supersededDropCheck();
        keepWindowSize(wide, rotated);
        autoRotation(grid, rotated, square);
        pixelRulers();
        for (const auto &sample : {grid, portrait, sar, rotated, square}) rotationMatrix(sample);
        subtitles(rotated);
        takeView(rotated);
        pendingCaptures(grid);
        rapidRotation(rotated);
        playingRotation(rotated);
        sizing(wide, sar, rotated, square);
        policies(wide, rotated);
        rendererRecovery(rotated);
        writePreferences(wide);
    }

private:
    static void require(bool passed, const QString &description)
    {
        std::printf("%s %s\n", passed ? "PASS" : "FAIL", qPrintable(description));
        std::fflush(stdout);
        if (!passed) throw std::runtime_error(description.toStdString());
    }

    void record(const char *group, QJsonObject data)
    {
        auto rows = report_[group].toArray();
        rows.append(data);
        report_[group] = rows;
    }

    QVariant property(const char *name) const
    {
        mpv_node value{};
        if (mpv_get_property(observer_.get(),name,MPV_FORMAT_NODE,&value) < 0) return {};
        const auto converted = nodeValue(value);
        mpv_free_node_contents(&value);
        return converted;
    }

    void set(const char *name, const QByteArray &value) const
    {
        const int result = mpv_set_property_string(observer_.get(),name,value.constData());
        if (result < 0) throw std::runtime_error(QString("set %1: %2").arg(name,mpv_error_string(result)).toStdString());
    }

    QJsonObject events()
    {
        QJsonObject counts;
        for (;;) {
            const auto id = mpv_wait_event(observer_.get(),0)->event_id;
            if (id == MPV_EVENT_NONE) break;
            if (id == MPV_EVENT_SEEK || id == MPV_EVENT_START_FILE || id == MPV_EVENT_END_FILE
                || id == MPV_EVENT_VIDEO_RECONFIG || id == MPV_EVENT_PLAYBACK_RESTART) {
                const QString key = QString::fromLatin1(mpv_event_name(id));
                counts[key] = counts[key].toInt()+1;
            }
        }
        return counts;
    }

    QImage frame() const { return video_->grabFramebuffer().convertToFormat(QImage::Format_RGB32); }

    QString displayedCorners() const
    {
        // Read the painted FBO without invoking paintGL again.
        QImage image(video_->size() * video_->devicePixelRatioF(), QImage::Format_RGBA8888);
        video_->makeCurrent();
        video_->context()->functions()->glReadPixels(0, 0, image.width(), image.height(), GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
        video_->doneCurrent();
        return corners(image.flipped(Qt::Vertical));
    }

    QAction *action(PlayerActions::Id id) const { return window_.findChild<PlayerActions *>()->get(id); }

    void setAutomaticRotation(bool enabled)
    {
        bool applied = false;
        QTimer::singleShot(0, &window_, [&, this] {
            auto *dialog = window_.findChild<SettingsDialog *>("settingsDialog");
            if (!dialog) return;
            dialog->showPage(SettingsPage::Framing);
            auto *check = dialog->findChild<QCheckBox *>("autoRotateLandscapeCheck");
            if (check && check->isVisible() && check->isEnabled() && check->isChecked() == player_.autoRotateLandscape()) {
                if (check->isChecked() != enabled) check->click();
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
                applied = !dialog->isVisible();
            }
            if (!applied) dialog->reject();
        });
        action(PlayerActions::Settings)->trigger();
        require(applied && player_.autoRotateLandscape() == enabled && settings_.load().autoRotateLandscape == enabled,
            "the framing settings page applies and saves automatic rotation");
    }

    void key(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        if (QApplication::activeWindow() != &window_) { window_.raise(); window_.activateWindow(); }
        if (!until([&] { return QApplication::activeWindow() == &window_; }))
            throw std::runtime_error("viewing shortcut requires the active window");
        video_->setFocus();
        if (!until([&] { return QApplication::focusWidget() == video_; }))
            throw std::runtime_error("viewing shortcut requires focus on the video");
        QTest::keyClick(video_, key, modifiers);
    }

    void open(const Sample &sample)
    {
        player_.setMediaProperty("video-rotate", 0);
        video_->resetView();
        display_ = {};
        player_.openFile(fixtures_.filePath(sample.file),42);
        require(until([&] {
            return player_.canSeek() && player_.paused() && video_->canCaptureTransform(player_.videoTransformVersion()) && !display_.isEmpty()
                && corners(frame()) == cornerOrders[sample.metadataRotation/90];
        }), QString("%1 begins paused in its metadata orientation").arg(sample.file));
        player_.seek(2.4);
        require(until([&] { return std::abs(player_.position()-2.4)<.04 && !property("seeking").toBool(); }), "paused position ready");
        QTest::qWait(80);
    }

    void compactWindow()
    {
        const QRect original = window_.geometry();
        window_.resize(640, 400);
        QTest::qWait(50);
        const auto find = [this](const char *name) { return window_.findChild<QWidget *>(name); };
        auto *bar = find("controlBar");
        auto *top = find("playerTopBar");
        auto *seek = find("seekSlider");
        auto *volume = find("volumeSlider");
        auto *mute = find("volumeButton");
        auto *time = find("currentTimeLabel");
        auto *duration = find("durationTimeLabel");
        auto *open = find("openButton");
        auto *emptyOpen = find("emptyOpenButton");
        require(bar && top && seek && volume && mute && time && duration && open && emptyOpen, "compact window controls exist");
        require(seek->geometry().right() < mute->x() && mute->geometry().right() < volume->x()
            && volume->geometry().right() >= bar->width() - 12
            && seek->geometry().center().y() == volume->geometry().center().y()
            && time->geometry().center().y() == open->geometry().center().y()
            && open->geometry().right() < time->x() && time->geometry().right() < duration->x(),
            "volume shares the progress row and the clock follows the Open button");
        require(window_.grab().save(output_.filePath("window-layout-640.png")), "save the regular toolbar layout");

        MINMAXINFO tracking{};
        const auto hwnd = reinterpret_cast<HWND>(window_.winId());
        SendMessageW(hwnd, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&tracking));
        require(tracking.ptMinTrackSize.x > 0 && tracking.ptMinTrackSize.x <= qRound(220 * dpr_)
            && tracking.ptMinTrackSize.y > 0 && tracking.ptMinTrackSize.y <= qRound(140 * dpr_),
            "Windows tracks a compact minimum during border resizing");
        window_.resize(1, 1);
        QTest::qWait(50);
        require(window_.size() == window_.minimumSize() && window_.width() <= 220 && window_.height() <= 140,
            "the window reaches the compact minimum");
        require(video_->height() > 0 && !emptyOpen->isVisible() && open->isVisible() && volume->isVisible()
            && find("playPauseButton")->isVisible() && find("windowCloseButton")->isVisible(),
            "at minimum size the video area and primary controls remain accessible");
        require(window_.grab().save(output_.filePath("window-layout-minimum.png")), "save the minimum toolbar layout");
        window_.resize(640, 400);
        require(until([&] { return emptyOpen->isVisible() && duration->isVisible(); }),
            "expanding from minimum restores the toolbar and the empty Open button");

        for (int width : {208, 271, 272, 283, 284, 359, 360, 423, 424, 459, 460, 539, 540}) {
            window_.resize(width, 240);
            QTest::qWait(20);
            for (auto *toolbar : {top, bar}) {
                const auto children = toolbar->findChildren<QWidget *>(Qt::FindDirectChildrenOnly);
                const auto overflow = std::ranges::find_if(children, [toolbar](QWidget *child) {
                    return child->isVisible() && !child->size().isEmpty() && !toolbar->rect().contains(child->geometry());
                });
                const QString name = overflow == children.end() ? QStringLiteral("all controls") : (*overflow)->objectName();
                require(overflow == children.end(), QString("%1 fit %2 at %3 DIP").arg(name, toolbar->objectName()).arg(width));
            }
        }
        window_.setGeometry(original);
    }

    void standardDrag()
    {
        action(PlayerActions::StandardMode)->trigger();
        action(PlayerActions::Fullscreen)->trigger();
        require(until([&] { return window_.isFullScreen(); }), "fullscreen ready for a synthetic video drag");
        QSignalSpy moves(video_, &VideoWidget::windowMoveRequested);
        QSignalSpy toggles(video_, &VideoWidget::playbackToggleRequested);
        const QPoint press = video_->rect().center();
        QTest::mousePress(video_, Qt::LeftButton, Qt::NoModifier, press);
        const QPoint dragged = press + QPoint(QApplication::startDragDistance() + 20, 0);
        QMouseEvent motion(QEvent::MouseMove, dragged, video_->mapToGlobal(dragged), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(video_, &motion);
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, press);
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        require(moves.count() == 1 && toggles.isEmpty() && window_.isFullScreen(),
            "crossing the drag threshold requests a window move without toggling playback");
        action(PlayerActions::Fullscreen)->trigger();
        action(PlayerActions::FeatureMode)->trigger();
    }

    void autoRotation(const Sample &landscape, const Sample &metadataPortrait, const Sample &square)
    {
        open(landscape);
        require(!player_.autoRotateLandscape(), "automatic rotation starts disabled");

        const auto shows = [this](const Sample &sample, int angle, bool paused = true) {
            QSize size = sample.unrotated;
            if (angle % 180 == 90) size.transpose();
            return until([&] {
                return player_.path() == fixtures_.filePath(sample.file) && player_.paused() == paused
                    && player_.videoTransformReady() && video_->canCaptureTransform(player_.videoTransformVersion())
                    && display_ == size && player_.videoRotation() == angle && corners(frame()) == cornerOrders[angle / 90];
            });
        };
        const auto generation = player_.generation();
        setAutomaticRotation(true);
        require(shows(landscape, 90) && player_.generation() == generation, "enabling auto rotation turns the current landscape video clockwise");
        setAutomaticRotation(false);
        require(shows(landscape, 0) && player_.generation() == generation, "disabling auto rotation restores the current orientation");
        setAutomaticRotation(true);

        action(PlayerActions::RotateNext)->trigger();
        require(shows(landscape, 180) && player_.userVideoRotation() == 90, "manual rotation adds to the automatic angle");
        action(PlayerActions::RotateReset)->trigger();
        require(shows(landscape, 90) && player_.userVideoRotation() == 0, "manual reset leaves auto rotation active");

        const Sample portrait{"portrait.mp4", {540, 960}};
        const auto openAndCheck = [&](const Sample &sample, int angle, bool paused = true) {
            QString firstCorners;
            bool firstReady = false;
            const auto connection = QObject::connect(video_, &QOpenGLWidget::frameSwapped, &window_, [&] {
                if (!firstCorners.isEmpty()) return;
                firstCorners = displayedCorners();
                firstReady = player_.videoTransformReady();
            });
            const auto disconnect = qScopeGuard([&] { QObject::disconnect(connection); });
            openPaused_ = paused;
            player_.openFile(fixtures_.filePath(sample.file), 42);
            openPaused_ = true;
            require(until([&] { return !firstCorners.isEmpty(); }) && firstReady && firstCorners == cornerOrders[angle / 90],
                QString("first displayed frame has the final rotation for %1").arg(sample.file));
            require(shows(sample, angle, paused), QString("auto rotation chooses the correct angle on opening %1").arg(sample.file));
        };
        openAndCheck(portrait, 0);
        openAndCheck(metadataPortrait, metadataPortrait.metadataRotation);
        openAndCheck(square, 0);
        openAndCheck(landscape, 90, false);
        require(until([&] { return player_.position() > .1; }), "the rotated landscape video begins playing");
        player_.setPaused(true);
        setAutomaticRotation(false);
        require(shows(landscape, 0), "auto rotation can be turned off after changing files");
    }

    QImage rotate(const Sample &sample, int angle, bool checkCorners = true)
    {
        const int expected = (sample.metadataRotation+angle)%360;
        QSize size = sample.unrotated;
        if (expected%180) size.transpose();
        const auto generation = player_.generation();
        const auto epoch = player_.renderEpoch();
        const auto pos = player_.position();
        const bool paused = player_.paused();
        const auto aid = property("aid"), sid = property("sid"), speed = property("speed");
        const auto a = property("ab-loop-a"), b = property("ab-loop-b");
        auto *context = video_->context();
        QSignalSpy hostCommands(&player_,&Player::requestSubmitted);
        int paramsMs = -1;
        QSignalSpy paramsChanged(&player_,&Player::videoSizeChanged), swaps(video_,&QOpenGLWidget::frameSwapped);
        (void)events();
        QElapsedTimer elapsed;
        elapsed.start();
        player_.setMediaProperty("video-rotate", angle);
        QImage image;
        const bool ready = until([&] {
            if (!player_.videoTransformReady() || player_.videoRotation() != expected || display_ != size) return false;
            if (paramsMs < 0) paramsMs = int(elapsed.elapsed());
            image = frame();
            return video_->canCaptureTransform(player_.videoTransformVersion()) && !image.isNull()
                && (!checkCorners || corners(image)==cornerOrders[expected/90]);
        });
        const auto frameMs = elapsed.elapsed();
        QTest::qWait(65);
        const auto engineEvents = events();
        const auto params = property("video-out-params").toMap();
        int hostSeeks = 0, hostLoads = 0;
        for (const auto &command : hostCommands) {
            const auto operation = command.at(3).toString();
            hostSeeks += operation.startsWith("seek ");
            hostLoads += operation.startsWith("loadfile ");
        }
        record("rotations", {{"file",sample.file},{"user",angle},{"metadata",sample.metadataRotation},{"expectedRotation",expected},
            {"voParams",QJsonObject::fromVariantMap(params)},{"expectedPixels",dimensions(size)},{"playerPixels",dimensions(display_)},
            {"paramsMs",paramsMs},{"firstMatchingFrameMs",frameMs},{"videoSizeNotifications",paramsChanged.size()},{"frameSwaps",swaps.size()},
            {"screenOrder",checkCorners ? corners(image) : QString()},
            {"pausedBefore",paused},{"pausedAfter",player_.paused()},{"positionBefore",pos},{"positionAfter",player_.position()},
            {"engineEvents",engineEvents},{"hostSeeks",hostSeeks},{"hostLoads",hostLoads}});
        require(ready, QString("%1 @ %2 deg effective size and rendered direction").arg(sample.file).arg(angle));
        require(hostSeeks == 0 && hostLoads == 0 && engineEvents["start-file"].toInt() == 0
            && engineEvents["end-file"].toInt() == 0 && player_.generation() == generation && player_.renderEpoch() == epoch
            && video_->context() == context && player_.paused() == paused && player_.itemId() == 42
            && (!paused || std::abs(player_.position()-pos)<.04)
            && property("aid")==aid && property("sid")==sid && property("speed")==speed
            && property("ab-loop-a")==a && property("ab-loop-b")==b, "rotation preserves session and playback parameters");
        return frame();
    }

    QImage capture(const QString &name, bool source)
    {
        const QFileInfo file(output_.filePath(name));
        captures_->setDirectory(file.absolutePath());
        QSignalSpy saved(captures_,&CaptureService::saved);
        QSignalSpy failed(captures_,&CaptureService::failed);
        if (source) captures_->source(); else captures_->viewport();
        const bool finished = until([&] { return !saved.isEmpty() || !failed.isEmpty(); });
        require(finished && saved.size()==1 && failed.isEmpty(), QString("production PNG saved for %1%2")
            .arg(name, failed.isEmpty() ? QString() : QString(" (%1)").arg(failed.first().first().toString())));
        require(saved.first()[1].toBool() && QFile::rename(saved.first()[0].toString(),file.absoluteFilePath()), "capture written on worker and retained in evidence");
        return QImage(file.absoluteFilePath()).convertToFormat(QImage::Format_RGB32);
    }

    QImage compareCapture(const QString &folder, const QImage &screen)
    {
        surface_->showOsd("probe",QStringLiteral("Rotation sample OSD"),5000);
        const auto view = capture(folder+"/viewport.png",false);
        const auto sampled = frame();
        const auto full = capture(folder+"/full.png",true);
        const bool exact = sampled == view;
        record("framebufferComparisons",{{"folder",folder},{"exact",exact}});
        require(sampled.size() == view.size() && changedPixels(sampled,view,3).isEmpty()
            && pictureBounds(screen) == pictureBounds(view)
            && view.size() == QSize(qRound(video_->width()*dpr_),qRound(video_->height()*dpr_)),
            "viewport PNG matches the physical framebuffer within RGB rounding and excludes the Qt OSD");
        surface_->dismissOsd();
        return full;
    }

    QString folder(const Sample &sample, int angle) const
    {
        return QFileInfo(sample.file).completeBaseName()+QString("-%1").arg(angle,3,10,QLatin1Char('0'));
    }

    void checkOutline(QWidget &outline, const QImage &background, const QRectF &bounds, bool dashed)
    {
        // Composite on a real picture. Replacing translucent pixels instead
        // of blending them can look correct on a clear layer alone.
        auto base = background.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        base.setDevicePixelRatio(dpr_);
        auto expected = base, actual = base;
        {
            QPainter painter(&expected);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(QColor(0, 0, 0, 190), 3, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            painter.drawRect(bounds);
            painter.setPen(QPen(Qt::white, 1, dashed ? Qt::DashLine : Qt::SolidLine));
            painter.drawRect(bounds);
        }
        outline.render(&actual, {}, {}, QWidget::RenderFlags{});
        if (expected == base || actual != expected) {
            expected.save(output_.filePath("outline-expected.png"));
            actual.save(output_.filePath("outline-actual.png"));
        }
        require(expected != base && actual == expected, dashed
                ? "selection outline matches the two original strokes on the picture"
                : "preview outline matches the two original strokes on the picture");
    }

    void checkSelection(const QString &path)
    {
        auto *outline = window_.findChild<QWidget *>("viewOutline");
        // Sample immediately before the drag, after any asynchronous source capture.
        const auto fitted = frame();
        const auto before = video_->framing();
        const auto position = player_.position();
        const auto size = QSizeF(video_->size());
        // Match the viewport aspect ratio to make the inverse projection exact.
        const QRectF drag(QPointF(.4 * size.width(), .38 * size.height()), size / 6);
        const auto mouse = [&](QEvent::Type type, QPointF point) {
            QMouseEvent event(type, point, video_->mapToGlobal(point), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(video_, &event);
        };
        QSignalSpy outlines(video_, &VideoWidget::selectionOutlineChanged);
        video_->setSelectingZoom(true);
        mouse(QEvent::MouseButtonPress, drag.bottomRight());
        mouse(QEvent::MouseMove, drag.topLeft());
        require(!outlines.isEmpty() && outline->isVisible() && video_->framing() == before,
                "rectangle drag only changes the overlay");
        checkOutline(*outline, fitted, outlines.last().first().toRectF(), true);
        mouse(QEvent::MouseButtonRelease, drag.topLeft());
        const auto crop = frame();
        require(!outline->isVisible() && qFuzzyCompare(video_->zoomScale(), 6.) && crop != fitted,
            "the selected area fills the viewport at 6x");
        require(video_->beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey), "start full-frame preview of the selected detail");
        const auto bounds = video_->fullViewOutline();
        const auto error = std::max({std::abs(bounds.left() - drag.left()), std::abs(bounds.top() - drag.top()),
            std::abs(bounds.right() - drag.right()), std::abs(bounds.bottom() - drag.bottom())}) * dpr_;
        record("selections", {{"folder", path}, {"maxEdgeErrorPx", error}, {"rotation", before.rotation}});
        require(outline->isVisible() && error <= 1, "the preview projects the selected detail to within one physical pixel");
        checkOutline(*outline, fitted, bounds, false);
        require(frame() == fitted, "the preview framebuffer is identical to the fitted picture before the drag");
        if (path.startsWith("portrait-") || path.endsWith("-srt"))
            require(video_->parentWidget()->grab(video_->geometry()).save(output_.filePath(path + "/outline.png")),
                "retain a composite preview on portrait and subtitled videos");
        video_->cancelFullViewPreview();
        require(!outline->isVisible() && frame() == crop, "release restores the exact crop");
        video_->undoSelection();
        require(video_->framing() == before && frame() == fitted && player_.paused() && player_.position() == position,
            "undo restores the fitted pixels, orientation and paused time");
    }

    void settleRulerSource(int angle)
    {
        // A paused rotation can deliver another libmpv redraw after its first
        // matching swap. Compare the two crops on the same source revision.
        const auto playback = player_.playbackIdentity();
        const auto transform = player_.videoTransformVersion();
        const auto position = player_.position();
        const auto initial = video_->bufferRevision();
        auto revision = initial;
        QElapsedTimer quiet;
        quiet.start();
        const bool stable = until([&] {
            if (revision != video_->bufferRevision() || !video_->canCaptureTransform(transform)
                || video_->renderedBufferSize() != display_) {
                revision = video_->bufferRevision();
                quiet.restart();
            }
            return quiet.elapsed() >= 200;
        }, 3000);
        record("pixelSources", {{"angle", angle}, {"initial", qint64(initial)},
            {"revision", qint64(revision)}, {"quietMs", quiet.elapsed()}});
        require(stable && player_.paused() && player_.position() == position && player_.playbackIdentity() == playback
                && player_.videoTransformReady() && player_.videoTransformVersion() == transform,
                "stable paused source before comparing saved views");
    }

    void pixelRulers()
    {
        const auto original = window_.size();
        window_.resize(801, 611);
        const Sample ruler{"inspection/ruler.mkv", {3840, 2160}};
        player_.setMediaProperty("video-rotate", 0);
        video_->resetView();
        player_.openFile(fixtures_.filePath(ruler.file), 42);
        auto *pixels = action(PlayerActions::ActualPixels);
        require(until([&] { return player_.paused() && player_.canSeek() && pixels->isEnabled()
            && video_->renderedBufferSize() == ruler.unrotated; }), "native 4K texture ready");
        const auto path = QStringLiteral("pixel-rulers/");
        const auto source = capture(path + "full.png", true);
        const auto checkLines = [&](const QImage &image, QPoint center, int angle) {
            // Transform the exact source pixel indices, independently of ViewGeometry.
            auto sample = [&](int dx, int dy) {
                const auto p = center + QPoint(dx, dy);
                const auto x = p.x(), y = p.y();
                const QPoint rotated[] = {p, {2159 - y, x}, {3839 - x, 2159 - y}, {y, 3839 - x}};
                return rotated[angle / 90] + (image.size() == source.size() ? QPoint() : video_->framing().picture.topLeft());
            };
            for (int n = 0; n < 64; ++n) {
                for (const auto point : {sample(8 + n, 10), sample(-70, 8 + n)}) {
                    if (!image.valid(point)) return false;
                    const auto level = qGray(image.pixel(point));
                    if (n % 2 ? level >= 32 : level <= 223) return false;
                }
            }
            return true;
        };
        for (int angle : angles) {
            video_->resetView();
            rotate(ruler, angle, false);
            settleRulerSource(angle);
            const auto geometry = window_.frameGeometry();
            const auto time = player_.position();
            const auto size = video_->size();
            for (QPoint center : {QPoint(160,128), QPoint(3680,128), QPoint(3680,2032),
                                  QPoint(160,2032), QPoint(1920,1080)}) {
                const QPointF focus(center.x() / 3840., center.y() / 2160.);
                video_->restoreView(1, focus);
                pixels->trigger();
                const auto view = video_->framing();
                const auto image = frame();
                require(view.picture.size() == display_ && video_->renderedBufferSize() == display_
                    && view.viewportPixels == image.size() && video_->viewFocus() == focus
                    && player_.paused() && player_.position() == time && window_.frameGeometry() == geometry
                    && video_->size() == size, "actual pixels uses the full rotated projection at the original focus");
                const bool exact = checkLines(source, center, 0) && checkLines(image, center, angle);
                if (!exact) {
                    image.save(output_.filePath(path + "unexpected.png"));
                    video_->makeCurrent();
                    GLint viewport[4];
                    video_->context()->functions()->glGetIntegerv(GL_VIEWPORT, viewport);
                    video_->doneCurrent();
                    std::fprintf(stderr, "Ruler mismatch at %d,%d angle %d. FBO %dx%d GL viewport %dx%d\n",
                                 center.x(), center.y(), angle, image.width(), image.height(), viewport[2], viewport[3]);
                }
                require(exact, "both one-pixel rulers retain their positions and phase in the source and framebuffer");
                const auto revision = video_->bufferRevision();
                auto *saveView = action(PlayerActions::SaveView1);
                auto *recall = action(PlayerActions::RecallView1);
                const bool saveEnabled = saveView->isEnabled();
                const bool canSave = video_->canUseSavedViews();
                saveView->trigger();
                pixels->trigger();
                video_->resetView();
                const bool recallEnabled = recall->isEnabled();
                const bool canRecall = video_->canUseSavedViews();
                recall->trigger();
                const auto recalled = video_->framing();
                const auto restored = frame();
                const auto restoredRevision = video_->bufferRevision();
                const bool identical = restoredRevision == revision && recalled == view && restored == image;
                if (!identical) {
                    const auto encode = [](const VideoWidget::Framing &v) {
                        return QJsonObject{{"viewport", dimensions(v.viewportPixels)}, {"display", dimensions(v.displaySize)},
                                           {"picture", rectangle(v.picture)}, {"scale", v.scale}, {"rotation", v.rotation}};
                    };
                    record("pixelRecallFailure", {{"angle", angle}, {"center", QJsonArray{center.x(), center.y()}},
                        {"saveEnabled", saveEnabled}, {"recallEnabled", recallEnabled},
                        {"canSave", canSave}, {"canRecall", canRecall},
                        {"before", encode(view)}, {"after", encode(recalled)},
                        {"revision", qint64(revision)}, {"restoredRevision", qint64(restoredRevision)},
                        {"samePixels", restored == image}, {"sameView", recalled == view},
                        {"savedBefore", image.save(output_.filePath(path + "before-recall.png"))},
                        {"savedAfter", restored.save(output_.filePath(path + "after-recall.png"))}});
                }
                require(identical, "saved pixel view restores the same physical columns");
                record("pixelRulers", {{"angle",angle},{"focusX",center.x()},{"focusY",center.y()},
                    {"revision",qint64(revision)},{"restoredRevision",qint64(restoredRevision)},
                    {"viewportDip",dimensions(size)},{"viewportPx",dimensions(image.size())},
                    {"display",dimensions(display_)},{"texture",dimensions(video_->renderedBufferSize())},
                    {"picture",rectangle(view.picture)},{"zoom",view.scale},{"time",time}});
            }
            const auto prefix = path + QString::number(angle);
            // A delayed libmpv redraw can land while the PNG worker is running.
            // Sample the framebuffer at the action, before processing worker callbacks.
            QImage previous, current = frame();
            QElapsedTimer settle;
            settle.start();
            do {
                previous = current;
                QTest::qWait(100);
                current = frame();
            } while (current != previous && settle.elapsed() < 3000);
            const auto revision = video_->bufferRevision();
            const auto png = capture(prefix + ".png", false);
            const auto after = frame();
            record("pixelCaptures", {{"angle",angle},{"stable",previous == current},{"exact",png == current},
                {"revisionAtCapture",qint64(revision)},{"revisionAfterWrite",qint64(video_->bufferRevision())},
                {"unchangedAfterWrite",after == png}});
            if (previous != current || png != current || after != png) {
                previous.save(output_.filePath(prefix + "-previous.png"));
                current.save(output_.filePath(prefix + "-at-capture.png"));
                after.save(output_.filePath(prefix + "-after-write.png"));
            }
            require(previous == current && png == current, "the native-pixel PNG equals the stable framebuffer at capture");
            require(window_.grab().save(output_.filePath(prefix + "-window.png")), "save the main window separately");
        }
        window_.resize(original);
    }

    void rotationMatrix(const Sample &sample)
    {
        open(sample);
        QImage baseline;
        for (int angle : angles) {
            const auto screen = rotate(sample,angle);
            const auto path = folder(sample,angle);
            const auto full = compareCapture(path,screen);
            const int displayAngle = (sample.metadataRotation+angle)%360;
            const auto unrotated = full.transformed(QTransform().rotate(-displayAngle));
            if (baseline.isNull()) baseline = unrotated;
            record("captures",{{"file",sample.file},{"user",angle},{"fullSize",dimensions(full.size())},{"fullOrder",corners(full)},
                {"viewportSize",dimensions(screen.size())},{"pictureBounds",rectangle(pictureBounds(screen))},{"folder",path}});
            require(unrotated.size() == sample.unrotated && unrotated == baseline && corners(full)==corners(screen),
                "full-frame PNG has the confirmed direction and SAR without the viewport crop");
            checkSelection(path);
            if (QString::fromLatin1(sample.file).startsWith("sar")) {
                action(PlayerActions::ActualPixels)->trigger();
                require(video_->framing().picture.size() == full.size() && video_->framing().displaySize == full.size(),
                        "actual pixels uses corrected SAR, file orientation and manual rotation");
                video_->resetView();
            }
        }
    }

    void subtitles(const Sample &sample)
    {
        open(sample);
        for (const auto *name : {"external.srt","external.ass","legacy.ssa"}) {
            const QString path = fixtures_.filePath(name);
            player_.addSubtitle(path);
            require(until([&] {
                const auto sid = property("sid").toLongLong();
                return std::ranges::any_of(player_.tracks(),[&](const MediaTrack &track) {
                    return track.type=="sub" && track.id==sid && track.external && mediaPathKey(track.externalPath)==mediaPathKey(path);
                });
            }), QString("selected %1").arg(name));
            for (int angle : angles) {
                set("sub-visibility","no");
                const auto noSubs = rotate(sample,angle);
                const auto path = folder(sample,angle);
                const QImage clean(output_.filePath(path+"/viewport.png"));
                require(noSubs.size() == clean.size() && changedPixels(noSubs,clean.convertToFormat(QImage::Format_RGB32),3).isEmpty(),
                    "hidden subtitles match the track-free framebuffer");
                set("sub-visibility","yes");
                QImage screen;
                QRect text;
                require(until([&] {
                    screen=frame(); text=changedPixels(noSubs,screen);
                    return !text.isEmpty();
                }), "paused subtitle changes redraw in place");
                const auto shotPath = path+"-"+QFileInfo(name).suffix();
                const auto full = compareCapture(shotPath,screen);
                record("subtitles",{{"type",QFileInfo(name).suffix()},{"user",angle},{"textBounds",rectangle(text)},
                    {"pictureBounds",rectangle(pictureBounds(screen))},{"folder",shotPath}});
                require(text.width()>2*text.height() && text.center().y()>pictureBounds(screen).center().y()
                    && full == QImage(output_.filePath(path+"/full.png")).convertToFormat(QImage::Format_RGB32),
                    "subtitle remains horizontal and below center; full-frame PNG excludes it");
                checkSelection(shotPath);
            }
        }
        set("sub-visibility","yes");
    }

    void takeView(const Sample &sample)
    {
        open(sample);
        const QPointF focus(.17,.12);
        for (double zoom : {2.,8.}) {
            video_->restoreView(zoom,focus);
            for (int angle : {0,90}) {
                const auto screen = rotate(sample,angle,false);
                const auto path = folder(sample,angle)+QString("-zoom-%1").arg(zoom);
                const auto full = compareCapture(path,screen);
                require(video_->zoomScale()==zoom && (video_->viewFocus()-focus).manhattanLength()<.00001
                    && full == QImage(output_.filePath(folder(sample,angle)+"/full.png")).convertToFormat(QImage::Format_RGB32),
                    "rotation keeps crop state and the complete picture remains uncropped");
                const auto fitted = QImage(output_.filePath(folder(sample,angle)+"/viewport.png")).convertToFormat(QImage::Format_RGB32);
                require(screen.size() == fitted.size() && !changedPixels(screen,fitted).isEmpty(),
                    "zoomed viewport actually differs from fit-to-window");
                const QPointF mapped = angle==0 ? QPointF(1-focus.y(),focus.x()) : QPointF(1-focus.x(),1-focus.y());
                ViewGeometry expected;
                expected.setSizes(video_->size(),display_);
                expected.setFocus(zoom,mapped);
                const auto size = expected.frameSize();
                const auto point = expected.topLeft()+QPointF(mapped.x()*size.width(),mapped.y()*size.height());
                const QPoint pixel(qRound(point.x()*dpr_),qRound(point.y()*dpr_));
                require(screen.rect().contains(pixel), "focused point stays visible at the crop boundary");
                const auto redMarker = screen.pixel(pixel);
                record("zoom",{{"user",angle},{"zoom",zoom},{"focus",QJsonArray{focus.x(),focus.y()}},
                    {"mappedPointPx",QJsonArray{pixel.x(),pixel.y()}},{"rgb",QJsonArray{qRed(redMarker),qGreen(redMarker),qBlue(redMarker)}},
                    {"folder",path}});
                require(qRed(redMarker)>180 && qGreen(redMarker)<100 && qBlue(redMarker)<120,
                    "the saved content point still hits the same red marker after rotation");
            }
        }
        key(Qt::Key_R);
        require(video_->zoomScale()==1, "R restores the view to fit at 1x");
        require(until([&] { return player_.videoRotation()==180 && corners(frame())==cornerOrders[2]; }),
            "view reset keeps the current rotation");
        video_->restoreView(2, focus);
        key(Qt::Key_K, Qt::AltModifier | Qt::ControlModifier);
        require(until([&] { return player_.videoTransformReady() && player_.videoRotation() == sample.metadataRotation; })
            && video_->zoomScale() == 2
            && (video_->viewFocus()-focus).manhattanLength() < .00001, "rotation reset preserves the chosen zoom and content point");
    }

    void pendingCaptures(const Sample &sample)
    {
        open(sample);
        auto *pool = QThreadPool::globalInstance();
        const int oldLimit = pool->maxThreadCount();
        pool->setMaxThreadCount(1);
        QSemaphore entered, release;
        auto blocker = QtConcurrent::run([&] { entered.release(); release.acquire(); });
        auto unblock = qScopeGuard([&] { release.release(); blocker.waitForFinished(); pool->setMaxThreadCount(oldLimit); });
        require(entered.tryAcquire(1,1000), "capture worker barrier ready");
        const auto generation = player_.generation();
        const auto epoch = player_.renderEpoch();
        captures_->setDirectory(output_.filePath("pending"));
        QSignalSpy raw(&player_,&Player::sourceImageReady), saved(captures_,&CaptureService::saved);
        captures_->viewport(); captures_->source();
        require(until([&] { return raw.size()==1; }), "source PNG queued before transform changes");
        rotate(sample,90);
        require(saved.isEmpty(), "both PNG writes still pending on new orientation");
        release.release(); blocker.waitForFinished(); pool->setMaxThreadCount(oldLimit); unblock.dismiss();
        pool->waitForDone();
        const auto pending = output_.filePath("pending");
        require(until([&] { return QDir(pending).entryList(QDir::Files | QDir::Hidden).isEmpty(); }) && saved.isEmpty(),
            "both stale PNGs are discarded before publishing a file or success notification");
        raw.clear();
        captures_->source();
        player_.setMediaProperty("video-rotate", 180);
        require(until([&] { return player_.videoTransformReady() && player_.videoRotation() == 180; }) && raw.isEmpty(),
            "old engine screenshot reply is rejected after a newer target");
        record("pendingCaptures",{{"oldAngle",0},{"newAngle",90},{"returned",saved.size()},{"sameGeneration",player_.generation()==generation},
            {"sameRenderEpoch",player_.renderEpoch()==epoch}});
    }

    void playingRotation(const Sample &sample)
    {
        open(sample);
        set("speed","1.25");
        set("ab-loop-a","2");
        set("ab-loop-b","6");
        player_.setPaused(false);
        require(until([&] { return !player_.paused() && player_.position()>=2.65; }), "playback advances before rotation");
        rotate(sample,90);
        require(player_.position()>2.65 && player_.loopActive(), "rotation during playback preserves playback progress and A–B");
        player_.setPaused(true);
        require(until([&] { return player_.paused(); }), "playback paused again");
        set("speed","1");
    }

    void rapidRotation(const Sample &sample)
    {
        open(sample);
        const auto generation = player_.generation();
        (void)events();
        for (int i = 0; i < 3; ++i) key(Qt::Key_K, Qt::AltModifier);
        require(until([&] { return player_.videoRotation()==0 && display_==sample.unrotated && corners(frame())==cornerOrders[0]; }),
            "rapid ordered writes settle to the newest angle and displayed frame");
        require(player_.generation()==generation && player_.paused() && std::abs(player_.position()-2.4)<.04,
            "burst keeps generation, pause and position");
        key(Qt::Key_K, Qt::AltModifier | Qt::ShiftModifier);
        require(until([&] { return player_.videoRotation() == 270 && player_.mediaProperty("video-rotate").toInt() == 180; }),
            "counterclockwise shortcut applies to the latest angle");
        record("burst",{{"writes",QJsonArray{90,180,270}},{"effective",player_.videoRotation()},{"events",events()}});
    }

    void windowSample(const Sample &sample, double scale, const QString &layout)
    {
        const auto work = window_.screen()->availableGeometry();
        const auto margins = window_.windowHandle()->frameMargins();
        const QSize frameExtra(margins.left()+margins.right(),margins.top()+margins.bottom());
        auto *host = window_.findChild<PlaylistHost *>();
        const int dockWidth = layout=="docked" ? host->dockExtent() : 0;
        const QSize chrome(dockWidth, window_.height()-video_->height());
        const auto maxClient = work.size()-frameExtra;
        const auto maxView = maxClient-chrome;
        const auto ideal = QSizeF(display_)*scale/dpr_;
        const double fit = scale==0 ? 1. : std::min(maxView.width()/ideal.width(),maxView.height()/ideal.height());
        const double factor = scale==0 ? 0 : std::min(1.,fit);
        const auto targetView = scale==0 ? display_.scaled(maxView,Qt::KeepAspectRatio) : (ideal*factor).toSize();
        auto minClient = window_.minimumSize();
        if (layout=="docked") minClient.setWidth(std::max(host->dockThreshold(),minClient.width()));
        const auto requested = (targetView+chrome).expandedTo(minClient).boundedTo(maxClient);
        QSignalSpy commands(&player_, &Player::requestSubmitted);
        const auto generation = player_.generation();
        const auto openPolicy = window_.sizePolicy();
        const auto openScale = window_.lastVideoScale();
        const int number = scale == 0 ? 5 : qRound(scale * 2);
        QSignalSpy shortcut(action(PlayerActions::Id(PlayerActions::Scale50 + number - 1)), &QAction::triggered);
        key(Qt::Key(Qt::Key_0 + number), layout == "detached" ? Qt::KeypadModifier : Qt::NoModifier);
        require(shortcut.count() == 1, "the window shortcut triggers its sizing action exactly once");
        const bool resized = until([&] { return std::abs(window_.width() - requested.width())
                + std::abs(window_.height() - requested.height()) <= 2; });
        require(resized, QString("window shortcut %1 applies production geometry for %2 / %3 (%4x%5 vs %6x%7, policy=%8, ratio=%9)")
            .arg(number).arg(sample.file, layout).arg(window_.width()).arg(window_.height()).arg(requested.width()).arg(requested.height())
            .arg(int(window_.sizePolicy())).arg(window_.lastVideoScale()));
        QTest::qWait(60);
        require(window_.sizePolicy() == openPolicy && window_.lastVideoScale() == openScale,
            "window shortcut leaves the configured opening size intact");
        const auto screen = frame();
        const auto picture = pictureBounds(screen);
        if (scale == 1)
            require(video_->zoomScale() == 1 && video_->viewFocus() == QPointF(.5,.5)
                && corners(screen) == cornerOrders[player_.videoRotation()/90],
                "100 percent displays all four corners with centered framing");
        const auto targetPx = QSizeF(display_)*scale;
        const bool minLimited = scale>0 && fit>=1 && (std::abs(double(picture.width())-targetPx.width())>2
            || std::abs(double(picture.height())-targetPx.height())>2)
            && requested != targetView+chrome;
        const auto sheetPath = QString("window-%1-%2-%3.png").arg(QFileInfo(sample.file).completeBaseName(),layout).arg(scale);
        require(screen.save(output_.filePath(sheetPath)), "save physical viewport for sizing sample");
        record("windows",{{"media",sample.file},{"layout",layout},{"scale",scale},{"displayPx",dimensions(display_)},
            {"targetPicturePx",QJsonArray{targetPx.width(),targetPx.height()}},{"targetVideoDip",dimensions(targetView)},
            {"chromeDip",dimensions(chrome)},{"frameExtraDip",dimensions(frameExtra)},{"workAreaDip",rectangle(work)},
            {"clientDip",rectangle(window_.geometry())},{"windowDip",rectangle(window_.frameGeometry())},{"viewDip",dimensions(video_->size())},
            {"viewportPx",dimensions(screen.size())},{"picturePx",rectangle(picture)},{"workAreaLimited",scale==0 || fit<1},
            {"minimumLimited",minLimited},{"image",sheetPath}});
        require(work.contains(window_.frameGeometry()) && !picture.isEmpty(), "resized native frame fits the available work area");
        if (scale>0 && fit>=1 && !minLimited)
            require(std::abs(picture.width()-targetPx.width())<=2 && std::abs(picture.height()-targetPx.height())<=2,
                "unconstrained visible picture is within two physical pixels per axis");
        if (scale > 0 && (fit < 1 || minLimited)) {
            auto *osd = window_.findChild<QLabel *>("playerOsd");
            require(osd->isVisible() && osd->text().contains(QStringLiteral("实际")), "restricted size reports the actual scale");
        }
        require(player_.generation() == generation && player_.paused() && std::ranges::none_of(commands, [](const auto &command) {
            const auto op = command.at(3).toString();
            return op.startsWith("seek ") || op.startsWith("loadfile ");
        }), "window sizing leaves playback and engine position intact");
        const auto fromWidth = double(picture.width())*display_.height()/display_.width();
        const auto fromHeight = double(picture.height())*display_.width()/display_.height();
        require(std::min(std::abs(fromWidth-picture.height()),std::abs(fromHeight-picture.width()))<=2,
            "sizing preserves the effective display aspect ratio");
    }

    void delayedFirstFrame()
    {
        // Audio leaves no previous video update for the widget to consume.
        player_.openFile(fixtures_.filePath("audio.m4a"), 42);
        require(until([&] { return player_.canSeek() && player_.paused() && player_.path().endsWith("audio.m4a"); })
                && !video_->canCapture(), "start from a paused audio-only item");
        const auto previous = player_.playbackIdentity();
        const auto revision = video_->bufferRevision();
        const auto path = fixtures_.filePath("sar-90.mp4");
        const auto previousVersion = player_.videoTransformVersion();
        (void)events();
        int loads = 0, seeks = 0, dropChecks = 0;
        QElapsedTimer released;
        qint64 heldMs = 0, firstUs = -1;
        bool restarted = false;
        qint64 startedEntry = 0, dropped = -1;
        QJsonArray checks;
        QSet<quint64> pending;
        const auto report = [&](const char *event, quint64 version, quint64 id = 0) {
            checks.append(QJsonObject{{"event", event}, {"version", qint64(version)}, {"request", qint64(id)},
                {"us", released.isValid() ? released.nsecsElapsed() / 1000 : -1}, {"pending", pending.size()}});
        };
        // A new update or transform may ask again. Record individual lifetimes
        // so that a second check can be distinguished from a lost reply.
        QObject observer;
        QObject::connect(video_, &VideoWidget::firstFrameMissing, &observer,
                         [&](quint64 version) { report("missing", version); });
        QObject::connect(&player_, &Player::firstFrameDropped, &observer,
                         [&](quint64 version) { report("dropped", version); });
        QObject::connect(&player_, &Player::requestFinished, &observer, [&](quint64 id, bool current, bool ok) {
            if (pending.remove(id))
                report(!current ? "obsolete" : ok ? "reply" : "error", player_.videoTransformVersion(), id);
        });
        QObject::connect(&player_, &Player::requestSubmitted, &observer,
            [&](quint64 id, quint64, quint64, const QString &op) {
                if (op == "get frame-drop-count") {
                    ++dropChecks;
                    pending.insert(id);
                    report("query", player_.videoTransformVersion(), id);
                }
                if (op.startsWith("seek ")) ++seeks;
                if (!op.startsWith("loadfile ") || ++loads != 1) return;
                // Hold the GUI only. The second client observes the new file
                // without draining any events from the application client.
                QElapsedTimer timer;
                timer.start();
                while (!restarted && timer.elapsed() < 8000) {
                    const auto *event = mpv_wait_event(observer_.get(), .1);
                    if (event->event_id == MPV_EVENT_START_FILE)
                        startedEntry = static_cast<mpv_event_start_file *>(event->data)->playlist_entry_id;
                    if (startedEntry && event->event_id == MPV_EVENT_PLAYBACK_RESTART) restarted = true;
                }
                QTest::qSleep(800);
                const auto value = property("frame-drop-count");
                if (value.isValid()) dropped = value.toLongLong();
                heldMs = timer.elapsed();
                released.start();
            });
        QString first;
        const auto swapped = QObject::connect(video_, &QOpenGLWidget::frameSwapped, &window_, [&] {
            if (!first.isEmpty() || !player_.videoTransformReady()
                || !video_->canCaptureTransform(player_.videoTransformVersion())) return;
            if (released.isValid()) firstUs = released.nsecsElapsed() / 1000;
            first = displayedCorners();
            if (first.isEmpty()) first = "empty";
        });
        const auto stopWatching = qScopeGuard([&] { QObject::disconnect(swapped); });
        player_.openFile(path, 43);
        const bool shown = until([&] { return !first.isEmpty(); });
        const bool drained = until([&] { return pending.isEmpty(); });
        const auto current = player_.playbackIdentity();
        record("stalledOpen", {{"restarted", restarted}, {"drops", dropped}, {"first", first},
            {"loads", loads}, {"seeks", seeks}, {"dropChecks", dropChecks}, {"heldMs", heldMs},
            {"dropEvents", checks}, {"outstanding", pending.size()},
            {"firstUs", firstUs}, {"paused", player_.paused()}, {"position", player_.position()},
            {"generation", qint64(current.generation)}, {"epoch", qint64(current.renderEpoch)},
            {"entry", current.entry}, {"started", startedEntry}, {"revisionChanged", video_->bufferRevision() != revision}});
        require(restarted && dropped > 0, "the new paused file exceeds its first render deadline");
        require(drained, "all submitted first-frame drop checks received a reply");
        require(shown && firstUs >= 0 && first == cornerOrders[1] && video_->bufferRevision() != revision
                && current.entry == startedEntry && current.entry != previous.entry
                && current.generation != previous.generation && current.renderEpoch == previous.renderEpoch
                && !video_->canCaptureTransform(previousVersion)
                && current.itemId == 43 && player_.path() == path && player_.paused() && std::abs(player_.position()) < .05
                && loads == 1 && !seeks, "the first confirmed frame belongs to the new file without seeking or reloading");
    }

    void supersededDropCheck()
    {
        // Submit a second check on the known dropped frame. Change files
        // before the event loop can deliver its successful reply.
        const auto previous = player_.videoTransformVersion();
        QSignalSpy submitted(&player_, &Player::requestSubmitted);
        QSignalSpy replies(&player_, &Player::requestFinished);
        QSignalSpy dropped(&player_, &Player::firstFrameDropped);
        player_.checkFirstFrameDrop(previous);
        require(submitted.size() == 1 && submitted.first()[3].toString() == "get frame-drop-count",
                "queue a drop check for the old presentation");
        const auto request = submitted.first()[0].toULongLong();
        player_.openFile(fixtures_.filePath("grid.mp4"), 44);
        const bool ready = until([&] {
            if (player_.itemId() != 44 || !player_.paused() || !player_.videoTransformReady()
                || !video_->canCaptureTransform(player_.videoTransformVersion())) return false;
            for (const auto &reply : replies)
                if (reply[0].toULongLong() == request) return !reply[1].toBool() && reply[2].toBool();
            return false;
        });
        for (const auto &event : dropped)
            require(event[0].toULongLong() != previous, "no redraw requested for the obsolete presentation");
        require(ready && !video_->canCaptureTransform(previous) && displayedCorners() == cornerOrders[0],
                "a late drop count cannot restore the previous picture");
    }

    void keepWindowSize(const Sample &wide, const Sample &rotated)
    {
        require(window_.sizePolicy() == WindowSizePolicy::LastGeometry, "new preferences keep the window size");
        const auto startingGeometry = window_.geometry();
        open(wide);
        windowSample(wide, 1, "keep-window");
        const auto keptFrame = window_.frameGeometry();
        open(rotated);
        QTest::qWait(100);
        require(window_.frameGeometry() == keptFrame, "opening a differently sized video keeps the current window");
        window_.setGeometry(startingGeometry);
    }

    void sizing(const Sample &wide, const Sample &sar, const Sample &rotated, const Sample &square)
    {
        auto *host = window_.findChild<PlaylistHost *>();
        for (const auto &sample : {wide,sar,rotated,square}) {
            window_.setWindowSizing(WindowSizePolicy::LastGeometry, 1);
            open(sample);
            for (double scale : {.5,1.,1.5,2.}) windowSample(sample,scale,"hidden");
        }
        open(rotated); windowSample(rotated,0,"fit");
        const Sample ultra{"wide-2160.mp4",{3840,2160}}, lowResolution{"small.mp4",{320,180}};
        open(ultra); windowSample(ultra,1,"hidden"); windowSample(ultra,2,"hidden");
        open(lowResolution); windowSample(lowResolution,.5,"hidden");
        host->setVisible(true,false);
        open(wide); windowSample(wide,1,"docked");
        require(window_.width()-video_->width()>250 && !host->overlayVisible(), "docked list takes client width");
        host->setDetached(true);
        QTest::qWait(80);
        windowSample(wide,1,"detached");
        require(window_.width()==video_->width() && host->window()->isVisible(), "detached list takes no client width");
        host->setDetached(false);
        open(sar);
        windowSample(sar,.5,"overlay");
        const auto shot = frame();
        require(shot.save(output_.filePath("window-overlay.png")), "save overlay viewport");
        record("overlay",{{"windowDip",rectangle(window_.frameGeometry())},{"viewDip",dimensions(video_->size())},
            {"viewportPx",dimensions(shot.size())},{"picturePx",rectangle(pictureBounds(shot))}});
        require(window_.width()==video_->width() && host->overlayVisible(), "overlay list takes no client width");
        const auto overlayWindow = window_.frameGeometry();
        const auto overlayView = video_->size();
        QTest::qWait(100);
        require(host->overlayVisible() && window_.frameGeometry()==overlayWindow && video_->size()==overlayView,
            "overlay settles without an extra layout transition");
        host->setVisible(false,false);
        window_.setWindowSizing(WindowSizePolicy::LastGeometry, 1);
        const auto ordinary = window_.windowedGeometry();
        const auto generation = player_.generation();
        auto *fullscreen = window_.findChild<PlayerActions *>()->get(PlayerActions::Fullscreen);
        fullscreen->trigger();
        require(until([&] { return window_.isFullScreen(); }) && window_.windowedGeometry()==ordinary,
            "fullscreen retains the ordinary rectangle for ratio-point restore");
        fullscreen->trigger();
        require(until([&] { return !window_.isFullScreen() && window_.windowedGeometry()==ordinary; })
            && player_.generation()==generation && player_.paused(), "leaving fullscreen retains ordinary geometry and paused media");

        player_.openFile(fixtures_.filePath("audio.m4a"),42);
        require(until([&] { return player_.canSeek() && player_.paused() && player_.path().endsWith("audio.m4a"); })
            && property("video-out-params").toMap().isEmpty() && !video_->canCapture() && !action(PlayerActions::Scale100)->isEnabled()
            && !action(PlayerActions::RotateNext)->isEnabled(), "audio-only media has no ratio or rotation command");
    }

    void zoomNoticeDuringPan()
    {
        auto *notice = window_.findChild<QLabel *>("playerOsd");
        const auto center = video_->rect().center();
        QTest::mousePress(video_, Qt::LeftButton, Qt::NoModifier, center);
        require(video_->panningPicture(), "a picture pan is in progress");
        surface_->showOsd("zoom", "1.15x", 1);
        require(notice && notice->isVisible() && until([&] { return !notice->isVisible(); }),
                "zoom feedback expires even if the pointer stops before release");

        surface_->showOsd("zoom", "1.15x", 1);
        QTest::qWait(12);
        surface_->showOsd("playback", "Paused");
        const auto point = center + QPoint(8, 0);
        QMouseEvent move(QEvent::MouseMove, point, video_->mapToGlobal(point), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(video_, &move);
        QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, center);
        QTest::qWait(80);
        require(!video_->panningPicture() && player_.paused() && notice->isVisible()
                && notice->property("kind") == "playback",
                "neither the next pan nor the zoom timeout dismisses newer feedback");
        surface_->dismissOsd("playback");
    }

    void policies(const Sample &wide, const Sample &rotated)
    {
        open(wide);
        const auto ordinary = window_.geometry();
        const auto generation = player_.generation();
        const QPointF focus(.33, .67);
        action(PlayerActions::FeatureMode)->trigger();
        const auto center = video_->rect().center();
        QWheelEvent wheel(center, video_->mapToGlobal(center), {}, {0, 120},
            Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(video_, &wheel);
        require(video_->zoomScale() > 1 && video_->zoomScale() < 1.15 && !video_->canUseSavedViews(),
                "the next paint already has a zoom step before any timer can run");
        const auto zoomed = [this] { return std::abs(video_->zoomScale() - 1.15) < .00001; };
        require(until(zoomed), "one wheel step in Zoom and Pan magnifies the picture to 1.15x");
        zoomNoticeDuringPan();
        key(Qt::Key_V);
        require(action(PlayerActions::StandardMode)->isChecked() && zoomed(), "Normal Playback carries over the current framing");
        windowSample(wide,1,"normal-playback");

        action(PlayerActions::FeatureMode)->trigger();
        video_->restoreView(2, focus);
        QTest::mouseClick(window_.findChild<QToolButton *>("inputModeButton"), Qt::LeftButton);
        require(action(PlayerActions::StandardMode)->isChecked() && video_->hasFocus(),
            "clicking the mode button returns focus to the video");
        const QRect frameBefore = window_.frameGeometry();
        QTest::keyClick(video_, Qt::Key_2);
        require(video_->zoomScale() == 1 && video_->viewFocus() == QPointF(.5,.5),
            "the shortcut resets a new crop even when 100 percent is already selected");
        QTest::qWait(60);
        require(window_.frameGeometry() == frameBefore, "reapplying the live shortcut keeps the window in place");

        video_->restoreView(2, focus);
        action(PlayerActions::Fullscreen)->trigger();
        require(until([&] { return window_.isFullScreen(); }), "fullscreen entered for explicit sizing");
        key(Qt::Key_2);
        require(until([&] { return !window_.isFullScreen() && !window_.isMaximized(); })
            && window_.sizePolicy() == WindowSizePolicy::LastGeometry,
            "100 percent exits fullscreen to an ordinary window");
        require(video_->zoomScale() == 1 && video_->viewFocus() == QPointF(.5,.5),
            "100 percent restores the whole picture when leaving fullscreen");
        video_->restoreView(2, focus);
        window_.showMaximized();
        require(until([&] { return window_.isMaximized(); }), "maximized before fit command");
        key(Qt::Key_5);
        require(until([&] { return !window_.isMaximized(); }) && window_.sizePolicy() == WindowSizePolicy::LastGeometry
            && player_.generation() == generation && player_.paused() && video_->zoomScale() == 2 && video_->viewFocus() == focus,
            "fit leaves maximized state and preserves playback and zoom");
        window_.setWindowSizing(WindowSizePolicy::FitWorkArea, 1);
        QTest::qWait(100);
        const auto fit = window_.frameGeometry();
        window_.resize(window_.width() - 12, window_.height() - 10);
        require(window_.sizePolicy() == WindowSizePolicy::FitWorkArea, "programmatic resize is independent of native manual sizing");
        const auto hwnd = reinterpret_cast<HWND>(window_.winId());
        RECT rect{};
        GetWindowRect(hwnd, &rect);
        SendMessageW(hwnd, WM_SIZING, WMSZ_BOTTOMRIGHT, reinterpret_cast<LPARAM>(&rect));
        require(window_.sizePolicy() == WindowSizePolicy::LastGeometry && window_.lastVideoScale() == 1,
            "native WM_SIZING restores ordinary-window policy and retains the last scale");
        open(rotated);
        require(window_.frameGeometry() != fit && window_.windowedGeometry() != ordinary,
            "a later file preserves the user-sized window under its ordinary policy");

    }

    void rendererRecovery(const Sample &sample)
    {
        open(sample);
        video_->restoreView(2, {.27,.62});
        rotate(sample, 90, false);
        const auto position = player_.position();
        const auto generation = player_.generation();
        const auto epoch = player_.renderEpoch();
        for (int cycle = 0; cycle < 3; ++cycle) {
            auto *outline = window_.findChild<QWidget *>("viewOutline");
            const auto end = video_->rect().center() + QPoint(110, 70);
            if (cycle == 0) {
                video_->setSelectingZoom(true);
                QTest::mousePress(video_, Qt::LeftButton);
                QMouseEvent move(QEvent::MouseMove, end, video_->mapToGlobal(end), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(video_, &move);
            } else if (cycle == 1) {
                video_->beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey);
            }
            require(outline->isVisible() == (cycle < 2), "exercise recovery during selection, preview and ordinary playback");
            QSignalSpy restored(&player_, &Player::restored);
            player_.setRendererReady(false);
            player_.setRendererReady(true);
            require(until([&] { return restored.count() == 1 && player_.paused() && player_.videoTransformReady()
                && video_->canCaptureTransform(player_.videoTransformVersion()) && player_.videoRotation() == 180; }),
                "renderer recovery restores orientation before the confirmed frame");
            if (cycle == 0) QTest::mouseRelease(video_, Qt::LeftButton, Qt::NoModifier, end);
            require(!outline->isVisible() && !video_->selectingZoom() && !video_->fullViewPreviewActive(),
                "neither kind of outline survives renderer recovery");
        }
        require(player_.generation() == generation && player_.renderEpoch() == epoch + 3
            && std::abs(player_.position()-position) < .05 && video_->zoomScale() == 2
            && (video_->viewFocus() - QPointF(.27,.62)).manhattanLength() < .00001,
            "repeated recovery preserves generation, pause, position, scale and content point");
    }

    void writePreferences(const Sample &sample)
    {
        open(sample);
        rotate(sample, 270);
        window_.setWindowSizing(WindowSizePolicy::VideoScale, 1.5);
        QTest::qWait(100);
        video_->restoreView(2, {.31,.64});
        windowSample(sample, 1, "saved-policy");
        require(video_->zoomScale() == 1 && video_->viewFocus() == QPointF(.5,.5) && player_.videoRotation() == 270,
            "100 percent resets framing and retains the current rotation");
        video_->restoreView(2, {.31,.64});
        setAutomaticRotation(true);
        require(until([&] { return player_.videoTransformReady() && player_.videoRotation() == 0; }),
            "auto rotation combines with the manual angle before saving");
        session_.clearHistory();
        window_.close();
        const auto p = settings_.load();
        require(!p.recordHistory && p.autoRotateLandscape && p.userRotationDeg == 270
            && p.sizePolicy == WindowSizePolicy::VideoScale && p.lastVideoScale == 1.5,
            "the auto rotation switch, manual angle and window policy persist with history disabled");
    }

public:
    void readPreferences()
    {
        const auto p = session_.preferences();
        require(player_.path().isEmpty() && !p.recordHistory && p.autoRotateLandscape && player_.autoRotateLandscape() && p.userRotationDeg == 270
            && window_.sizePolicy() == WindowSizePolicy::VideoScale && window_.lastVideoScale() == 1.5,
            "a fresh process restores preferences and starts without a media item");
        player_.openFile(fixtures_.filePath("sar-90.mp4"),42);
        require(until([&] { return player_.paused() && player_.videoTransformReady() && player_.videoRotation() == 0
            && video_->canCaptureTransform(player_.videoTransformVersion()); }), "new file combines saved rotation with its own metadata");
        auto *host = window_.findChild<PlaylistHost *>();
        auto *top = window_.findChild<QWidget *>("playerTopBar");
        auto *controls = window_.findChild<QWidget *>("controlBar");
        QSize expected;
        const bool sized = until([&] {
            if (display_.isEmpty()) return false;
            expected = solveVideoWindow(display_, dpr_, p.lastVideoScale, window_.screen()->availableGeometry(),
                window_.frameGeometry(), window_.windowHandle()->frameMargins(), window_.minimumSize(),
                top->height() + controls->height(), host->dockExtent(), host->dockThreshold()).client.size();
            return window_.size() == expected;
        });
        report_["restartWindow"] = rectangle(window_.geometry());
        report_["expectedRestartWindow"] = rectangle(QRect(QPoint(), expected));
        require(sized, "saved 150 percent policy sizes the ordinary window after effective dimensions arrive");
        require(video_->zoomScale() == 1 && video_->viewFocus() == QPointF(.5,.5),
            "the first video starts with a centered view despite the previous crop");
        video_->restoreView(2, {.31,.64});
        auto *settings = action(PlayerActions::Settings);
        QTimer::singleShot(120, &window_, [this] {
            auto *dialog = window_.findChild<SettingsDialog *>("settingsDialog");
            if (!dialog) return;
            dialog->showPage(SettingsPage::Framing);
            if (!dialog->findChild<QCheckBox *>("autoRotateLandscapeCheck")->isChecked()) {
                dialog->reject();
                return;
            }
            dialog->findChild<QComboBox *>("videoRotationCombo")->setCurrentIndex(1);
            dialog->findChild<QCheckBox *>("resetViewOnOpenCheck")->setChecked(true);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            if (dialog->isVisible()) dialog->reject();
        });
        settings->trigger();
        require(until([&] { return player_.videoRotation() == 180; }) && video_->zoomScale() == 2,
            "settings apply the additional angle immediately and defer the crop reset");
        player_.openFile(fixtures_.filePath("square.mp4"),42);
        require(until([&] { return player_.paused() && player_.videoTransformReady() && player_.videoRotation() == 90
            && video_->zoomScale() == 1 && video_->viewFocus() == QPointF(.5,.5); }),
            "new-file crop reset preserves the independently saved rotation");
        player_.openFile(fixtures_.filePath("grid.mp4"),42);
        require(until([&] { return player_.paused() && player_.videoTransformReady() && player_.videoRotation() == 180; }),
            "auto rotation still applies to a landscape video after restarting");
    }

private:

    Player player_;
    MainWindow window_;
    VideoWidget *video_ = window_.findChild<VideoWidget *>();
    VideoSurface *surface_ = window_.findChild<VideoSurface *>();
    CaptureService *captures_ = window_.findChild<CaptureService *>();
    SettingsStore settings_;
    HistoryStore history_;
    SessionController session_;
    std::unique_ptr<mpv_handle,decltype(&mpv_destroy)> observer_;
    QDir fixtures_, output_;
    QJsonObject &report_;
    QSize display_;
    double dpr_ = 0;
    bool openPaused_ = true;
};
}

int main(int argc, char **argv)
{
    QApplication app(argc,argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    app.setApplicationName("zopana rotation probe");
    std::setlocale(LC_NUMERIC,"C");
    const auto args = app.arguments();
    if (args.size()!=4 && args.size()!=5) return 2;
    const QDir output(args[2]);
    if (!QDir().mkpath(output.absolutePath())) return 2;
    QJsonObject report;
    bool passed = false;
    try {
        Probe probe(QDir(args[1]),output,report);
        if (args.value(4) == "--read") probe.readPreferences();
        else probe.run(args[3].toDouble());
        passed=true;
    } catch (const std::exception &error) {
        report["failure"] = QString::fromUtf8(error.what());
        std::fprintf(stderr,"%s\n",error.what());
    }
    const bool restart = args.value(4) == "--read";
    const auto run = qgetenv("ZOPANA_PROBE_RUN");
    const char *stage = restart ? "restart" : "rotation";
    report["passed"] = passed;
    report["stage"] = stage;
    report["run"] = QString::fromLatin1(run);
    QFile evidence(output.filePath(restart ? "restart.json" : "results.json"));
    const auto json = QJsonDocument(report).toJson();
    if (!evidence.open(QIODevice::WriteOnly) || evidence.write(json) != json.size() || !evidence.flush()) return 2;
    evidence.close();
    if (!passed) return 1;
    std::printf("COMPLETE %s %s\n", stage, run.constData());
    return 0;
}
