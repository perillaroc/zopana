#pragma once

#include "app/sessioncontroller.h"
#include "app/uilanguage.h"
#include "playbacktrace.h"
#include "playlist/playlistcontroller.h"

#include <QDir>
#include <QImage>

class TraceWindow
{
public:
    TraceWindow(PlaybackTrace &trace, Player &player, const QDir &out, const QStringList &paths)
        : trace(trace), player(player), paths(paths), settings(out.filePath("config")), history(out.filePath("data")),
          window(player), session(player, window, settings, history, settings.load(), UiLanguage::SimplifiedChinese),
          video(window.sessionUi().video), queue(window.sessionUi().playlist)
    {
        player.setMuted(true);
        window.show();
        trace.check(QTest::qWaitFor([&] { return video.rendererReady(); }, 8000), "no OpenGL renderer");
    }

    ~TraceWindow() { window.close(); }

    void pauseOnLoad()
    {
        QObject::connect(&player, &Player::mediaChanged, &window, [this](Player::State state) {
            if (state == Player::State::Loading) player.setInitialPaused(true);
        });
    }

    void load(int index, bool burst = false)
    {
        FramingProbe probe(trace, player, video);
        if (ids.isEmpty()) {
            trace.check(index == 0 && !burst, "start with the first item");
            ids = queue.addFiles(paths, true);
            trace.check(ids.size() == paths.size(), "unexpected playlist");
        } else {
            if (burst) queue.play(ids.at(1 - index));
            queue.play(ids.at(index));
        }
        probe.finish(ids.at(index), paths.at(index), burst ? 2 : 1);
    }

    void waitPaused()
    {
        trace.check(QTest::qWaitFor([&] {
            return player.paused() && !player.seekInProgress() && video.canCaptureTransform(player.videoTransformVersion());
        }, 8000), "expected a stable paused frame");
    }

    // Use only in correctness runs. Decode the centres of the 20 cells in
    // tests/fixtures/decoding.py after fitting the video, excluding letterboxing.
    void checkMarker(int clip, int frame)
    {
        const auto image = video.grabFramebuffer();
        const auto picture = video.framing().picture;
        trace.check(!picture.isEmpty() && image.rect().contains(picture), "marker is cropped");
        int number = 0;
        for (int i = 0; i < 20; ++i) {
            const int x = picture.left() + (2 * i + 1) * picture.width() / 40;
            const int level = qGray(image.pixel(x, picture.center().y()));
            trace.check(level <= 63 || level >= 192, "ambiguous marker cell");
            number = (number << 1) | (level >= 192);
        }
        trace.write("marker", {{"clip", clip}, {"frame", frame}, {"value", number},
                               {"generation", qint64(player.generation())}});
        trace.check(number == ((0b10101 << 15) | (clip << 12) | frame), "wrong clip or frame");
    }

    PlaybackTrace &trace;
    Player &player;
    QStringList paths;
    SettingsStore settings;
    HistoryStore history;
    MainWindow window;
    SessionController session;
    VideoWidget &video;
    PlaylistController &queue;
    QList<quint64> ids;
};
