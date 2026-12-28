#include "capture/captureservice.h"
#include "decoderprobe.h"
#include "tracewindow.h"
#include "ui/actions/playeractions.h"

#include <QAction>
#include <QLabel>
#include <QOpenGLFramebufferObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <cstring>
#include <utility>

class VideoBufferProbe
{
public:
    static void reduce(VideoWidget &video)
    {
        video.makeCurrent();
        video.bufferForSize_ = {};
        static bool first;
        first = true;
        video.prepareVideoBuffer([](QSize size) -> std::unique_ptr<QOpenGLFramebufferObject> {
            if (std::exchange(first, false)) return {};
            return std::make_unique<QOpenGLFramebufferObject>(size);
        });
        video.doneCurrent();
        video.update();
    }
};

namespace {
using Id = PlayerActions::Id;

void position(TraceWindow &trial, double target)
{
    trial.player.seek(target);
    trial.trace.check(QTest::qWaitFor([&] {
        return !trial.player.seekInProgress() && qAbs(trial.player.position() - target) < .00001 && trial.player.paused();
    }, 10000), "incorrect image timestamp");
    trial.waitPaused();
    QTest::qWait(100);
}

void trigger(TraceWindow &trial, Id id)
{
    auto *action = trial.window.sessionUi().actions.get(id);
    trial.trace.check(QTest::qWaitFor([&] { return action && action->isEnabled(); }, 5000), "disabled action");
    action->trigger();
}

QImage savedImage(TraceWindow &trial, CaptureService &capture, Id id)
{
    QSignalSpy saved(&capture, &CaptureService::saved);
    trigger(trial, id);
    trial.trace.check(QTest::qWaitFor([&] { return !saved.isEmpty(); }, 12000)
                      && saved.size() == 1 && saved[0][1].toBool(), "missing worker output");
    const QImage result(saved[0][0].toString());
    trial.trace.check(!result.isNull(), "empty capture");
    return result.convertToFormat(QImage::Format_RGB32);
}

void record(TraceWindow &trial, DecoderProbe &probe, const QDir &out, const QString &label, const QImage &image)
{
    trial.trace.check(!image.isNull() && image.save(out.filePath(label + ".png")), "unable to save image evidence");
    const auto &player = trial.player;
    auto data = probe.format();
    data["name"] = label;
    const auto area = trial.video.framing().picture;
    data["picture"] = QJsonArray{area.x(), area.y(), area.width(), area.height()};
    data["width"] = image.width();
    data["height"] = image.height();
    data["position"] = player.position();
    data["rotation"] = player.videoRotation();
    data["entry"] = player.playbackIdentity().entry;
    data["item"] = qint64(player.itemId());
    data["epoch"] = qint64(player.renderEpoch());
    data["generation"] = qint64(player.generation());
    trial.trace.write("image", data);
}

QImage viewport(CaptureService &capture)
{
    return capture.viewportImage().convertToFormat(QImage::Format_RGB32);
}

// Reparent the widget twice to exercise real OpenGL context loss. The
// application item remains the same while libmpv opens a new entry.
void rebuild(TraceWindow &trial, DecoderProbe &probe, const QDir &out, int clip,
             int frame, int fps, const QImage &original)
{
    auto &video = trial.video;
    auto &player = trial.player;
    auto &trace = trial.trace;
    auto &capture = *trial.window.findChild<CaptureService *>();
    auto *parent = video.parentWidget();
    const auto rect = video.geometry();
    QWidget other;
    other.resize(rect.size());
    const auto restore = [&] {
        if (video.parentWidget() == parent) return;
        video.setParent(parent);
        video.setGeometry(rect);
        video.lower();
        video.show();
    };
    const auto guard = qScopeGuard(restore);
    for (int i = 1; i <= 2; ++i) {
        const auto before = player.playbackIdentity();
        const auto audio = probe.get("aid"), subtitle = probe.get("sid");
        trace.check(capture.canPinReference() && capture.pinReference(), "cannot pin before context loss");
        const auto start = trace.us();
        if (i == 1) {
            video.setParent(&other);
            video.setGeometry(other.rect());
            other.show();
            video.show();
        } else {
            restore();
            other.close();
        }
        trace.check(!capture.hasReference(), "reference survived context loss");
        trace.check(QTest::qWaitFor([&] {
            return player.renderEpoch() > before.renderEpoch && !player.recovering() && player.paused()
                && !player.seekInProgress() && capture.canPinReference();
        }, 12000), "context recovery timed out");
        const auto ready = trace.us();
        const auto decoder = probe.current();
        const auto after = player.playbackIdentity();
        trace.check(after.generation == before.generation && after.itemId == before.itemId && after.entry > before.entry
                    && qAbs(player.position() - double(frame) / fps) < .00001
                    && audio == probe.get("aid") && subtitle == probe.get("sid") && !capture.hasReference(),
                    "context recovery changed the presentation");
        QTest::qWait(120);
        if (clip) trial.checkMarker(clip, frame);
        const auto image = viewport(capture);
        if (i == 2)
            trace.check(image == original, "returning to the window changed the paused image");
        trace.write("rebuilt", {{"pass", i}, {"previous", before.entry}, {"entry", after.entry},
                                {"startUs", start}, {"readyUs", ready}, {"decoder", decoder}});
        record(trial, probe, out, "context-" + QString::number(i), image);
    }
}
}

void imageStudy(TraceWindow &trial, DecoderProbe &probe, const QJsonObject &plan, const QDir &out)
{
    auto &trace = trial.trace;
    auto &player = trial.player;
    auto &video = trial.video;
    auto &capture = *trial.window.findChild<CaptureService *>();
    const auto clip = plan["clip"].toInt(), fps = plan["fps"].toInt();
    const auto size = QSize(plan["width"].toInt(), plan["height"].toInt());
    trace.check((clip > 0 || fps == 30) && fps > 0 && !size.isEmpty(), "missing frame identity");
    capture.setDirectory(out.filePath("exports"));
    trial.pauseOnLoad();
    trial.load(0);
    trial.waitPaused();
    trace.write("environment", FramingMetrics::environment(player, video));
    if (!clip) {
        // The original 30 fps controls have no stripe. Compare the first swap
        // to two independently sought pictures, including the adjacent frame.
        for (int frame : {1, 0}) {
            position(trial, double(frame) / fps);
            const auto rows = FrameRows::displayedRows(video);
            trace.check(!rows.isEmpty(), "missing original frame");
            trace.write("reference", {{"frame", frame}, {"position", player.position()},
                                       {"decoder", probe.current()}, {"entry", player.playbackIdentity().entry},
                                       {"rows", QString::fromLatin1(rows.toBase64())}});
        }
    }
    position(trial, 1.);
    trace.check(video.framing().displaySize == size, "wrong display aspect ratio");
    if (clip) trial.checkMarker(clip, fps);
    const auto fit = video.framing();
    for (int i = 0; i < 4; ++i) {
        const int rotation = i * 90;
        trace.check(player.videoRotation() == rotation, "wrong rotation");
        const auto extent = i % 2 ? size.transposed() : size;
        trace.check(video.framing().displaySize == extent, "wrong rotated size");
        const auto label = QString::number(rotation);
        record(trial, probe, out, "view-" + label, viewport(capture));
        const auto full = savedImage(trial, capture, Id::CaptureSource);
        record(trial, probe, out, "source-" + label, full);
        if (!plan["nonSquare"].toBool()) trace.check(full.size() == extent, "unexpected source crop");
        trigger(trial, Id::RotateNext);
        trace.check(QTest::qWaitFor([&] {
            return player.videoRotation() == (rotation + 90) % 360 && capture.canPinReference();
        }, 8000), "rotation did not finish");
    }
    trigger(trial, Id::ActualPixels);
    trace.check(QTest::qWaitFor([&] { return video.framing().picture.size() == size && capture.canCaptureViewport(); }),
                "actual pixels changed scale");
    record(trial, probe, out, "pixels", viewport(capture));
    video.restoreView(2, {.55, .5});
    const auto crop = video.framing();
    trace.check(video.beginFullViewPreview(VideoWidget::FullViewInput::ViewingKey), "full preview unavailable");
    trace.check(video.framing() == fit, "wrong full view");
    record(trial, probe, out, "preview", viewport(capture));
    video.endFullViewPreview(VideoWidget::FullViewInput::ViewingKey);
    trace.check(video.framing() == crop, "preview lost crop");
    video.resetView();
    trial.waitPaused();

    const auto a = viewport(capture);
    record(trial, probe, out, "a", a);
    trace.check(capture.pinReference(), "reference unavailable");
    trigger(trial, Id::FrameForward);
    trace.check(QTest::qWaitFor([&] {
        return capture.canCompare() && qAbs(player.position() - (1. + 1. / fps)) < .00001;
    }, 8000), "no comparison frame");
    if (clip) trial.checkMarker(clip, fps + 1);
    const auto b = viewport(capture);
    trace.check(a != b && a.size() == b.size(), "no frame distinction");
    const auto source = savedImage(trial, capture, Id::CaptureSource);
    record(trial, probe, out, "b", b);
    trigger(trial, Id::ToggleReferenceFrame);
    trace.check(viewport(capture) == a, "reference display changed");
    trigger(trial, Id::ToggleReferenceFrame);
    trigger(trial, Id::CompareFrames);
    for (int column : {0, b.width(), b.width() / 3, (b.width() + 1) / 2}) {
        capture.setComparisonColumn(column);
        trace.check(capture.comparing() && capture.comparisonColumn() == column, "wrong comparison column");
        auto expected = b.copy();
        for (int y = 0; y < b.height(); ++y)
            std::memcpy(expected.scanLine(y), a.constScanLine(y), size_t(column) * 4);
        const auto copy = viewport(capture);
        trace.check(copy == expected && savedImage(trial, capture, Id::CaptureViewport) == expected,
                    "copy input or crop PNG includes an overlay or incorrect columns");
        record(trial, probe, out, "split-" + QString::number(column), copy);
    }
    trace.check(source == savedImage(trial, capture, Id::CaptureSource), "comparison affected full-frame export");
    capture.clearReference();
    const auto media = plan["media"].toArray();
    if (media.size() == 2) {
        player.addSubtitle(media.at(1).toString(), true);
        trace.check(QTest::qWaitFor([&] { return probe.get("sid").toInt() > 0; }, 6000), "subtitle missing");
        QTest::qWait(250);
        const auto withText = viewport(capture);
        trace.check(withText != b, "no visible subtitle");
        record(trial, probe, out, "subtitle", withText);
        trigger(trial, Id::SubToggle);
        QTest::qWait(250);
        trace.check(viewport(capture) == b, "hiding subtitle did not restore frame");
    }
    VideoBufferProbe::reduce(video);
    trace.check(QTest::qWaitFor([&] { return video.renderedBufferSize() == size / 2 && capture.canCaptureViewport(); }),
                "no reduced texture");
    trigger(trial, Id::ActualPixels);
    auto *notice = trial.window.findChild<QLabel *>("playerOsd");
    trace.check(video.framing().picture.size() == size / 2 && notice && notice->isVisible()
                && notice->text().contains("50.00"), "missing reduced texture feedback");
    record(trial, probe, out, "reduced", viewport(capture));

    video.resetView();
    position(trial, 1.);
    rebuild(trial, probe, out, clip, fps, fps, a);
}

void fallbackStudy(TraceWindow &trial, DecoderProbe &probe, const QJsonObject &plan, const QDir &out)
{
    auto &trace = trial.trace;
    auto &player = trial.player;
    auto &video = trial.video;
    auto &capture = *trial.window.findChild<CaptureService *>();
    auto &main = trial.window;
    const auto files = plan["media"].toArray();
    const auto injection = plan["injection"].toString();
    const bool change = injection == "change";
    trace.check(files.size() == 5 && (change || injection == "reject" || injection == "unsupported"),
                "invalid fallback case");
    capture.setDirectory(out.filePath("exports"));
    trial.pauseOnLoad();
    trial.load(0);
    trial.waitPaused();
    trace.write("environment", FramingMetrics::environment(player, video));
    position(trial, 1.);
    trial.checkMarker(1, 25);
    player.addSubtitle(files.at(4).toString(), true);
    trace.check(QTest::qWaitFor([&] { return probe.get("sid").toInt() > 0; }, 8000), "no subtitle before fallback");
    const auto audio = probe.get("aid"), subtitle = probe.get("sid");
    const auto initial = player.playbackIdentity();
    trace.write("before", probe.format());
    if (change) {
        trace.check(probe.current() == "d3d11va-copy", "hardware was never active");
        const auto option = probe.request("no");
        trace.write("disable", option);
        trace.check(option["code"].toInt(-1) == 0, "cannot force software");
    }
    trace.check(QTest::qWaitFor([&] { return probe.current() == "no" && capture.canPinReference(); }, 10000),
                "no usable software output");
    QTest::qWait(250);
    trace.check(player.playbackIdentity() == initial && player.paused() && qAbs(player.position() - 1.) < .00001
                && probe.get("aid") == audio && probe.get("sid") == subtitle && !player.seekInProgress(),
                "fallback changed time, audio or subtitles");
    trial.checkMarker(1, 25);
    record(trial, probe, out, "recovered", viewport(capture));
    if (injection == "unsupported")
        trace.check(!mpv_set_property_string(player.handle(), "hwdec-codecs", "all"), "cannot restore codecs");
    trace.check(probe.request("no")["code"].toInt(-1) == 0, "cannot keep software active");

    player.openFile(files.at(2).toString());
    trace.check(QTest::qWaitFor([&] {
        return player.state() == Player::State::Loaded && !player.tracks().isEmpty() && !capture.canCaptureViewport();
    }, 8000) && !capture.hasReference(), "audio-only retained a picture");
    trace.write("audio", {{"generation", qint64(player.generation())}});
    QString error;
    QObject errors;
    QObject::connect(&player, &Player::mediaChanged, &errors, [&](Player::State state, const QString &, const QString &text) {
        if (state == Player::State::Error) error = text;
    });
    player.openFile(files.at(3).toString());
    trace.check(QTest::qWaitFor([&] { return player.state() == Player::State::Error && !error.isEmpty(); }, 8000),
                "broken input was not diagnosed");
    trace.write("broken", {{"generation", qint64(player.generation())}, {"message", error}});
    trial.load(1);
    trial.waitPaused();
    position(trial, 1.);
    trial.checkMarker(2, 25);
    trigger(trial, Id::FrameForward);
    trace.check(QTest::qWaitFor([&] { return qAbs(player.position() - 1.04) < .00001 && capture.canPinReference(); }),
                "cannot step after fallback");
    trial.checkMarker(2, 26);
    const auto correct = viewport(capture);
    trace.check(savedImage(trial, capture, Id::CaptureViewport) == correct
                && !savedImage(trial, capture, Id::CaptureSource).isNull(), "cannot capture after fallback");
    record(trial, probe, out, "next-clip", correct);
    for (bool full : {true, false}) {
        trigger(trial, Id::Fullscreen);
        trace.check(QTest::qWaitFor([&] { return main.isFullScreen() == full && capture.canPinReference(); }),
                    "fullscreen transition failed");
        QTest::qWait(250);
        trial.checkMarker(2, 26);
    }
    rebuild(trial, probe, out, 2, 26, 25, correct);
}
