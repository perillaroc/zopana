#include "app/uilanguage.h"
#include "ui/mainwindow.h"
#include "playlist/playlistcontroller.h"
#include "ui/playlist/playlisthost.h"
#include "ui/playlist/playlistpanel.h"
#include "playlist/folderscanner.h"
#include "playlist/relatedvideomode.h"
#include "video/videowidget.h"
#include <QAbstractItemModelTester>
#include <QAbstractProxyModel>
#include <QAction>
#include <QApplication>
#include <QCompleter>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMimeData>
#include <QScreen>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSemaphore>
#include <QSignalSpy>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QWindow>
#include <QtConcurrent/QtConcurrentRun>
#include <qt_windows.h>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {
bool until(const std::function<bool()> &condition, int timeout = 6000)
{
    QElapsedTimer timer; timer.start();
    while (!condition() && timer.elapsed() < timeout) QTest::qWait(10);
    return condition();
}
class Suite
{
public:
    Player player;
    MainWindow window;
    PlaylistController *queue;
    PlaylistPanel *panel;
    PlaylistHost *host;
    VideoWidget *video;
    mpv_handle *observer = nullptr;
    Player::State state = Player::State::Idle;
    QString media, fixtures, output;
    int loads = 0;
    QJsonArray checks;
    Suite(QString base, QString destination) : window(initialize()), media(QDir::fromNativeSeparators(base)),
        fixtures(QDir::cleanPath(media + "/../zopana-ui-m3-v1")), output(destination)
    {
        QDir().mkpath(output); queue = window.findChild<PlaylistController *>(); panel = window.findChild<PlaylistPanel *>();
        host = window.findChild<PlaylistHost *>(); video = window.findChild<VideoWidget *>();
        observer = mpv_create_client(player.handle(), "m3-test-observer"); player.setVolume(0);
        QObject::connect(&player, &Player::mediaChanged, &window, [this](auto value, const QString &, const QString &) { state = value; if (value == Player::State::Loaded) ++loads; });
        window.show(); window.raise(); window.activateWindow();
        require("renderer ready", until([this] { return video->rendererReady(); })); activate(window);
    }
    Player &initialize() { if (!player.initialize()) throw std::runtime_error("initialization failed"); return player; }
    ~Suite() { player.shutdown(); if (observer) mpv_destroy(observer); }
    QAction *action(const char *name) { return window.findChild<QAction *>(name); }
    void check(QString name, bool passed, QJsonObject fields = {})
    {
        fields["name"] = name; fields["passed"] = passed; checks.append(fields);
        std::printf("%s %s\n", passed ? "PASS" : "FAIL", name.toUtf8().constData()); std::fflush(stdout);
    }
    void require(QString name, bool passed) { check(name, passed); if (!passed) throw std::runtime_error(name.toStdString()); }
    void activate(QWidget &widget) { widget.show(); widget.raise(); widget.activateWindow(); require("test window active", until([&] { return QApplication::activeWindow() == &widget; })); }
    double number(const char *name) { double value = -100; mpv_get_property(observer, name, MPV_FORMAT_DOUBLE, &value); return value; }
    bool paused() { int value = 0; mpv_get_property(observer, "pause", MPV_FORMAT_FLAG, &value); return value; }
    void command(const QStringList &arguments)
    {
        std::vector<QByteArray> strings; for (const auto &s : arguments) strings.push_back(s.toUtf8());
        std::vector<const char *> args; for (const auto &s : strings) args.push_back(s.constData()); args.push_back(nullptr);
        require("observer command", mpv_command(observer, args.data()) >= 0);
    }
    void waitLoaded(quint64 id)
    {
        require("latest item loaded", until([&] { return state == Player::State::Loaded && player.itemId() == id; }));
        player.setPaused(true); require("pause confirmed", until([this] { return paused(); })); QTest::qWait(60);
    }
    QList<quint64> replace(const QStringList &names = {"E1.mp4","E2.mp4","E10.mp4"})
    {
        QStringList paths; for (const auto &name : names) paths.append(fixtures + '/' + name);
        const auto ids = queue->addFiles(paths, true); require("queue populated", !ids.isEmpty()); waitLoaded(ids.first()); return ids;
    }
    void eof() { command({"seek", "15.8", "absolute+exact"}); command({"set","speed","8"}); player.setPaused(false); }
    void shot(const QString &name) { check("screenshot " + name, window.grab().save(output + '/' + name + ".png")); }
    void ingress()
    {
        auto ids = replace(); const auto current = player.itemId(); const int before = loads;
        queue->addFiles({fixtures + "/E1.mp4", fixtures + "/bad1.mkv", fixtures + "/ignore.txt"}, false, 1);
        check("append inserts new files without replacing current", queue->model().rowCount() == 4 && queue->model().idAt(1) != ids[1] && player.itemId() == current && loads == before && paused());
        QSignalSpy messages(queue, &PlaylistController::message);
        queue->addFiles({fixtures + "/ignore.txt"}, true);
        check("invalid replacement keeps current queue and explains result", queue->model().rowCount() == 4 && player.itemId() == current && !messages.isEmpty());
        activate(window);
        for (const auto name : {"file.open", "file.add"}) {
            bool chooser = false;
            QString filter;
            QTimer::singleShot(100, &window, [&] {
                auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                if (!dialog) return;
                chooser = dialog->fileMode() == QFileDialog::ExistingFiles;
                filter = dialog->selectedNameFilter();
                dialog->reject();
            });
            action(name)->trigger();
            check(QString("%1 defaults to all 20 media extensions, including M2TS, WMV and Opus").arg(name),
                chooser && filter.count("*.") == 20 && filter.contains("*.m2ts") && filter.contains("*.wmv")
                && filter.contains("*.opus") && !filter.contains("*.srt"));
        }
        check("multi-select chooser cancellation changes nothing", loads == before && queue->model().rowCount() == 4);
        QTimer::singleShot(100, &window, [&] {
            auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget()); if (!dialog) return;
            auto *edit = dialog->findChild<QLineEdit *>("fileNameEdit");
            edit->setText('"' + fixtures + "/E1.mp4\" \"" + fixtures + "/E2.mp4\""); QTest::keyClick(edit, Qt::Key_Return);
        });
        video->setFocus(); QTest::keyClick(video, Qt::Key_O, Qt::ControlModifier);
        require("file chooser imports both selected files", queue->model().rowCount() == 2); waitLoaded(queue->model().idAt(0));
        auto drop = [&](QWidget *target, const QList<QUrl> &urls, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            QMimeData mime; mime.setUrls(urls); const auto point = target->rect().center();
            QDragEnterEvent enter(point, Qt::CopyAction, &mime, Qt::LeftButton, modifiers); QApplication::sendEvent(target, &enter);
            QDropEvent event(point, Qt::CopyAction, &mime, Qt::LeftButton, modifiers); QApplication::sendEvent(target, &event);
        };
        drop(&window, {QUrl::fromLocalFile(fixtures + "/E1.mp4"), QUrl::fromLocalFile(fixtures + "/E2.mp4")});
        require("multi-file video drop replaces all items", queue->model().rowCount() == 2); waitLoaded(queue->model().idAt(0));
        const int after = loads;
        drop(&window, {QUrl::fromLocalFile(fixtures + "/E10.mp4")}, Qt::ControlModifier);
        check("Ctrl drop appends and keeps playback", queue->model().rowCount() == 3 && loads == after && paused());
        drop(panel->view()->viewport(), {QUrl::fromLocalFile(fixtures + "/bad2.mkv")});
        check("playlist drop appends to same model", queue->model().rowCount() == 4 && loads == after);
        {
            QMimeData mime; mime.setUrls({QUrl::fromLocalFile(fixtures + "/bad3.mkv")});
            const QPoint position = panel->view()->visualRect(panel->view()->model()->index(0, 0)).topLeft() + QPoint(3, 2);
            QDragEnterEvent enter(position, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier); QApplication::sendEvent(panel->view()->viewport(), &enter);
            QDragMoveEvent move(position, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier); QApplication::sendEvent(panel->view()->viewport(), &move);
            check("external drop shows explicit insertion row", panel->view()->property("externalDropRow").toInt() == 0);
            QDropEvent event(position, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier); QApplication::sendEvent(panel->view()->viewport(), &event);
            check("external insertion keeps active item and inserts at top", queue->model().item(queue->model().idAt(0))->path.endsWith("bad3.mkv") && loads == after);
        }
        QTemporaryDir mixed;
        const auto first = mixed.filePath(QStringLiteral("影片 2.mp4"));
        const auto second = mixed.filePath(QStringLiteral("影片 10.mp4"));
        const auto caption = mixed.filePath(QStringLiteral("subtitles/影片 2.srt"));
        const auto secondCaption = mixed.filePath(QStringLiteral("subtitles/影片 10.srt"));
        const auto nestedVideo = mixed.filePath("subtitles/nested.mp4");
        const auto missing = mixed.filePath("missing.mp4");
        require("prepare mixed import fixtures without adjacent subtitles", mixed.isValid()
            && QDir(mixed.path()).mkdir("subtitles") && QFile::copy(fixtures + "/E1.mp4", first)
            && QFile::copy(fixtures + "/E2.mp4", second) && QFile::copy(fixtures + "/E1.srt", caption)
            && QFile::copy(fixtures + "/E1.srt", secondCaption)
            && QFile::copy(fixtures + "/E10.mp4", nestedVideo)
            && QFile::copy(media + "/audio.m4a", mixed.filePath("audio.m4a")));
        messages.clear();
        QSignalSpy subtitles(&player, &Player::subtitleLoaded), starts(&player, &Player::fileOpening);
        drop(&window, {QUrl::fromLocalFile(mixed.path()), QUrl::fromLocalFile(fixtures + "/ignore.txt"),
            QUrl::fromLocalFile(caption), QUrl::fromLocalFile(first), QUrl::fromLocalFile(missing)});
        require("matching subtitle follows mixed media drop", until([&] { return subtitles.count() == 1; }));
        const auto &model = queue->model();
        require("folder drop imports only videos from the top level", model.rowCount() == 2);
        check("folder drop sorts naturally and starts the first accepted item once", starts.count() == 1
            && model.currentId() == model.idAt(0) && model.item(model.idAt(0))->path == first && model.item(model.idAt(1))->path == second);
        check("mixed drop attaches the caption only to the first accepted item",
            model.item(model.idAt(0))->subtitles == QStringList{caption} && model.item(model.idAt(1))->subtitles.isEmpty()
            && subtitles.first().first().toString() == caption);
        const auto notice = messages.isEmpty() ? QString() : messages.first().first().toString();
        check("mixed drop explains skipped files", messages.count() == 1
            && notice.contains(QStringLiteral("1 个格式不受支持")) && notice.contains(QStringLiteral("1 个重复路径"))
            && notice.contains(QStringLiteral("1 个缺失或不可读")), {{"notice", notice}});

        const auto initial = queue->addFiles({first}, true);
        require("prepare duplicate append case", initial.size() == 1);
        waitLoaded(initial.first());
        starts.clear();
        const auto appended = queue->addFiles({first, caption, second, secondCaption}, false);
        require("append skips paths already in the queue", appended.size() == 1);
        check("append attaches the caption to the first newly added item and keeps playback", starts.isEmpty()
            && model.currentId() == initial.first() && paused() && model.item(initial.first())->subtitles.isEmpty()
            && model.item(appended.first())->subtitles == QStringList{secondCaption});

        auto *view = panel->view();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(mixed.filePath("subtitles")), QUrl::fromLocalFile(mixed.path())});
        const auto point = view->visualRect(view->model()->index(0, 0)).topLeft() + QPoint(3, 2);
        QDragEnterEvent enter(point, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &enter);
        QDropEvent event(point, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &event);
        require("playlist accepts multiple folders in one drop", event.isAccepted() && until([&] { return model.rowCount() == 3; }));
        check("playlist folder drop inserts at the marker and preserves playback", model.item(model.idAt(0))->path == nestedVideo
            && model.currentId() == initial.first() && paused() && starts.isEmpty());
    }
    void slowOpen(const QString &path)
    {
        // Hold the real load while sibling discovery posts a temporary queue notice.
        std::unique_ptr<mpv_handle, decltype(&mpv_destroy)> gate(mpv_create_client(player.handle(), "slow-open"), mpv_destroy);
        require("install slow open hook", gate && mpv_hook_add(gate.get(), 1, "on_load", 0) >= 0);
        window.ingestPaths({path}, true);
        std::optional<uint64_t> hook;
        require("engine reaches the open hook", until([&] {
            if (hook) return true;
            const auto *event = mpv_wait_event(gate.get(), 0);
            if (event->event_id != MPV_EVENT_HOOK) return false;
            hook = static_cast<mpv_event_hook *>(event->data)->id;
            return true;
        }));
        auto *notice = window.findChild<QLabel *>("playerOsd");
        auto *stop = action("play.stop");
        const auto opening = [&] { return notice && notice->isVisible() && notice->property("kind") == "loading"; };
        require("slow open remains visible after sibling discovery and explains Stop", until([&] {
            return state == Player::State::Loading && queue->model().rowCount() == 3 && opening() && stop && stop->isEnabled()
                && notice->text().contains(QFileInfo(path).fileName()) && notice->text().contains(stop->text());
        }, 6500));
        const QString first = notice->text();
        check("elapsed time updates while opening", until([&] { return opening() && notice->text() != first; }, 2500));
        shot("slow-open");
        stop->trigger();
        require("Stop cancels the pending open", state == Player::State::Idle && !opening());
        require("release slow open hook", mpv_hook_continue(gate.get(), *hook) >= 0);
        gate.reset();
        check("the cancelled notice stays gone", !until(opening, 1500) && state == Player::State::Idle);
    }
    void relatedVideos()
    {
        QTemporaryDir series;
        const QString second = series.filePath("Alpha S01E2.mp4");
        const QString third = series.filePath("Alpha S01E3.mp4");
        const QString tenth = series.filePath("Alpha S01E10.mp4");
        const QString other = series.filePath("Beta S01E3.mp4");
        const QString otherNext = series.filePath("Beta S01E4.mp4");
        const QString subtitle = series.filePath("extra/Alpha S01E3.srt");
        require("prepare related video directory", series.isValid() && QDir(series.path()).mkdir("extra"));
        for (const auto &path : {tenth, third, second, otherNext, other, series.filePath("extra/Alpha S01E4.mp4")})
            require("prepare related test video", QFile::copy(media + "/grid.mp4", path));
        require("prepare same-series audio and subtitle", QFile::copy(media + "/audio.m4a", series.filePath("Alpha S01E5.m4a"))
            && QFile::copy(media + "/external.srt", subtitle));

        const auto &model = queue->model();
        const auto paths = [&] {
            QStringList result;
            for (int row = 0; row < model.rowCount(); ++row)
                result.append(model.item(model.idAt(row))->path);
            return result;
        };
        const auto settle = [&] {
            require("background directory work finishes", QThreadPool::globalInstance()->waitForDone(6000));
            QCoreApplication::processEvents();
        };
        const QStringList alpha{second, third, tenth};
        slowOpen(third);
        QSignalSpy starts(&player, &Player::fileOpening);
        QSignalSpy captions(&player, &Player::subtitleLoaded);
        require("similar names is the default mode", window.relatedVideoMode() == RelatedVideoMode::SimilarNames);
        window.ingestPaths({third, subtitle}, true);
        const auto selected = model.currentId();
        require("only sibling episodes of the same show enter the naturally sorted queue", until([&] { return paths() == alpha; }));
        waitLoaded(selected);
        check("the requested middle episode keeps its ID and starts once", starts.count() == 1 && selected == model.idAt(1)
            && model.currentId() == selected && player.itemId() == selected && panel->selectedId() == selected);
        check("the explicitly supplied subtitle stays on the requested episode", model.item(selected)->subtitles == QStringList{subtitle}
            && until([&] { return !captions.isEmpty(); }) && captions.last().first().toString() == subtitle);
        require("previous and next are available from episode three", queue->canPrevious() && queue->canNext());
        eof();
        waitLoaded(model.idAt(2));
        check("natural completion of episode three plays episode ten", model.item(player.itemId())->path == tenth && starts.count() == 2);
        command({"set", "speed", "1"});

        window.setRelatedVideoMode(RelatedVideoMode::AllVideos);
        starts.clear();
        window.ingestPaths({third}, true);
        require("all videos includes other shows in natural order and skips audio and subdirectories",
            until([&] { return paths() == QStringList{second, third, tenth, other, otherNext}; }));
        waitLoaded(model.idAt(1));
        check("all videos opens only the chosen episode", starts.count() == 1 && model.currentId() == model.idAt(1));

        window.setRelatedVideoMode(RelatedVideoMode::Off);
        window.ingestPaths({third}, true);
        waitLoaded(model.currentId());
        settle();
        check("disabled discovery opens just the selected episode", paths() == QStringList{third});

        window.setRelatedVideoMode(RelatedVideoMode::SimilarNames);
        window.ingestPaths({third}, true);
        window.ingestPaths({other}, true);
        const auto latest = model.currentId();
        waitLoaded(latest);
        settle();
        require("a late scan cannot add the previous show's episodes", paths() == QStringList{other, otherNext}
            && model.currentId() == latest && player.itemId() == latest);

        window.ingestPaths({tenth, second}, true);
        const auto explicitFirst = model.currentId();
        waitLoaded(explicitFirst);
        settle();
        check("explicit multi-selection preserves its exact order", paths() == QStringList{tenth, second});
        starts.clear();
        window.ingestPaths({other}, false);
        settle();
        check("explicit append preserves the paused item and adds only the requested video",
            paths() == QStringList{tenth, second, other} && starts.isEmpty() && paused()
            && model.currentId() == explicitFirst && player.itemId() == explicitFirst);

        QFile playlist(series.filePath("one.m3u8"));
        require("write a single-episode playlist", playlist.open(QIODevice::WriteOnly) && playlist.write("Alpha S01E3.mp4\n") > 0);
        playlist.close();
        window.ingestPaths({third}, true);
        const auto imported = queue->importPlaylist(playlist.fileName(), true);
        require("read an explicit single-episode playlist", imported.size() == 1);
        waitLoaded(imported.first());
        settle();
        check("an explicit playlist supersedes a pending scan even for the same file",
            paths() == QStringList{third} && model.currentId() == imported.first());

        starts.clear();
        {
            // libmpv runs independently; hold the directory worker until the selected episode ends.
            auto *pool = QThreadPool::globalInstance();
            const int workers = pool->maxThreadCount();
            pool->setMaxThreadCount(1);
            QSemaphore parked, resume;
            auto blocker = QtConcurrent::run(pool, [&] { parked.release(); resume.tryAcquire(1, 20000); });
            const auto restore = qScopeGuard([&] {
                resume.release();
                blocker.waitForFinished();
                pool->setMaxThreadCount(workers);
            });
            require("directory worker is held before opening the episode", parked.tryAcquire(1, 6000));
            window.ingestPaths({third}, true);
            waitLoaded(model.currentId());
            eof();
            require("episode three ends before its neighbors arrive", until([&] { return state == Player::State::Ended; })
                && paths() == QStringList{third} && starts.count() == 1);
        }
        require("finishing the delayed scan resumes playback", until([&] {
            return paths() == alpha && player.itemId() == model.idAt(2) && state == Player::State::Loaded;
        }));
        waitLoaded(model.idAt(2));
        check("deferred completion advances once to episode ten", starts.count() == 2 && model.currentId() == model.idAt(2));
        command({"set", "speed", "1"});
        queue->clear();
    }
    void scanner()
    {
        FolderScanner scanner; QSignalSpy results(&scanner, &FolderScanner::completed);
        int ticks = 0; QTimer timer; timer.setInterval(1); QObject::connect(&timer, &QTimer::timeout, &window, [&] { ++ticks; }); timer.start();
        scanner.start(fixtures); require("async nonrecursive scan finishes", until([&] { return !results.isEmpty(); }));
        const auto files = results.first()[0].toStringList();
        check("scan naturally sorts E1 E2 E10 and excludes subdirectories", files.size() == 6 && QFileInfo(files[3]).fileName() == "E1.mp4" && QFileInfo(files[4]).fileName() == "E2.mp4" && QFileInfo(files[5]).fileName() == "E10.mp4");
        check("scan reports invalid nonmedia files", results.first()[1].toInt() >= 2);
        results.clear(); scanner.start(fixtures + "/large"); scanner.cancel(); QTest::qWait(100);
        check("cancel discards results without queue mutation", results.isEmpty() && !scanner.busy());
        scanner.start(fixtures + "/large"); require("1000-file scan finishes", until([&] { return !results.isEmpty(); }));
        const auto large = results.first()[0].toStringList();
        check("1000-file scan keeps UI event loop responsive", large.size() == 1000 && ticks > 0);
        QElapsedTimer elapsed; elapsed.start(); queue->addFiles(large, true); const auto id = queue->model().idAt(0); waitLoaded(id);
        host->setVisible(true, false); panel->select(queue->model().idAt(900));
        QTest::qWait(60); shot("playlist-1000");
        check("1000-item view is usable without metadata probing", queue->model().rowCount() == 1000 && elapsed.elapsed() < 6000 && panel->selectedId() == queue->model().idAt(900));
        const int scroll = panel->view()->verticalScrollBar()->value();
        host->setDetached(true); QTest::qWait(60); host->setDetached(false); QTest::qWait(60);
        check("host switch preserves nonzero scroll and independent selection", scroll > 0 && panel->view()->verticalScrollBar()->value() == scroll && panel->selectedId() == queue->model().idAt(900));
        const auto selected = panel->selectedId(), current = queue->model().currentId(); const int before = loads;
        player.setRendererReady(false); player.setRendererReady(true); waitLoaded(current);
        check("renderer reload retains current identity selection and queue", loads == before + 1 && queue->model().rowCount() == 1000 && panel->selectedId() == selected && queue->model().currentId() == current);
    }
    void transitions()
    {
        auto ids = replace(); player.seek(6); queue->play(ids[1]); queue->play(ids[2]); waitLoaded(ids[2]);
        check("rapid A B C ends only on C at its own start", queue->model().currentId() == ids[2] && number("time-pos") < 1);
        check("sequential boundary actions reflect position", action("play.previous")->isEnabled() && !action("play.next")->isEnabled());
        command({"set","ab-loop-a","2"}); command({"set","ab-loop-b","3"}); queue->previous(); waitLoaded(ids[1]);
        char *a = mpv_get_property_string(observer, "ab-loop-a"), *b = mpv_get_property_string(observer, "ab-loop-b");
        check("manual item change clears AB loop", a && b && QByteArray(a) == "no" && QByteArray(b) == "no"); mpv_free(a); mpv_free(b);
        queue->play(ids[2]); waitLoaded(ids[2]);
        const int before = loads; panel->select(ids[0]);
        check("selection alone never changes playing item", player.itemId() == ids[2] && loads == before);
        queue->remove({ids[0]}); check("removing noncurrent keeps playback", player.itemId() == ids[2] && paused());
        queue->remove({ids[2]}); QTest::qWait(150);
        check("removing current stops and selects remaining item without autoplay", state == Player::State::Idle && queue->model().currentId() == 0 && panel->selectedId() == ids[1] && loads == before);
        action("queue.playSelected")->trigger(); waitLoaded(ids[1]);
        queue->clear(); check("clear stops without deleting files", queue->model().rowCount() == 0 && state == Player::State::Idle && QFile::exists(fixtures + "/E2.mp4"));
        ids = replace(); queue->setPlaybackOrder(RepeatMode::One, false); const int baseline = loads;
        eof(); require("single repeat reopens same item", until([&] { return loads > baseline && player.itemId() == ids[0]; }));
        queue->next(); waitLoaded(ids[1]); check("manual next ignores single repeat", queue->model().currentId() == ids[1]);
        queue->setPlaybackOrder(RepeatMode::All, false); queue->play(ids.last()); waitLoaded(ids.last());
        check("order actions reflect authoritative order", action("queue.order.list")->isChecked() && !action("queue.order.single")->isChecked());
        eof(); require("list repeat wraps from tail", until([&] { return player.itemId() == ids.first() && state == Player::State::Loaded; }));
        queue->setPlaybackOrder(RepeatMode::None, false); queue->play(ids.last()); waitLoaded(ids.last());
        eof(); require("sequential EOF at tail stops", until([&] { return state == Player::State::Ended; })); const int ended = loads; QTest::qWait(120);
        check("sequential tail does not auto replay", loads == ended);
        command({"set","speed","1"});
        ids = replace(); queue->setPlaybackOrder(RepeatMode::All, true); QSet<quint64> round{ids[0]};
        for (int i = 0; i < 2; ++i) { queue->next(); waitLoaded(queue->model().currentId()); round.insert(queue->model().currentId()); }
        check("random visits each item once per round", round.size() == 3);
        const auto last = queue->model().currentId(); queue->previous(); const auto previous = queue->model().currentId(); waitLoaded(previous);
        queue->next(); waitLoaded(last); check("random previous and forward follow playback history", queue->model().currentId() == last && previous != last);
        queue->next(); waitLoaded(queue->model().currentId()); check("random new round avoids adjacent duplicate", queue->model().currentId() != last);
        const auto generation = player.generation(), current = player.itemId();
        player.sessionChanged(generation - 1, current, Player::State::Ended, {}); QTest::qWait(100);
        check("stale generation EOF cannot advance", player.itemId() == current && player.generation() == generation);
        queue->setPlaybackOrder(RepeatMode::All, false); ids = replace({"E1.mp4","bad1.mkv","bad2.mkv","bad3.mkv"});
        int failures = 0; const auto good = ids.first();
        const auto connection = QObject::connect(&player, &Player::sessionChanged, &window, [&](quint64, quint64 id, Player::State value, const QString &) {
            if (id == ids[1] && value == Player::State::Loading) queue->remove({good});
            if (value == Player::State::Error) ++failures;
        });
        eof(); require("all-bad loop stops after bounded traversal", until([&] { return failures == 3 && state == Player::State::Error; }));
        QTest::qWait(200); check("all-bad queue never spins", failures == 3 && queue->model().rowCount() == 3);
        QObject::disconnect(connection); queue->setPlaybackOrder(RepeatMode::None, false); command({"set","speed","1"});
        queue->addFiles({fixtures + "/bad1.mkv", fixtures + "/bad2.mkv"}, true);
        require("manual bad file stays at error", until([&] { return state == Player::State::Error; }));
        const auto bad = player.itemId(); QTest::qWait(100);
        check("manual failure does not automatically skip", player.itemId() == bad && queue->model().currentId() == bad);
    }
    void switchApplications()
    {
        // A native window outside the Qt widget hierarchy triggers application
        // deactivation without sending input to another desktop application.
        HWND other = CreateWindowExW(0, L"STATIC", L"Switch away", WS_OVERLAPPEDWINDOW,
                                     100, 100, 320, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        require("create another native window", other != nullptr);
        const auto cleanup = qScopeGuard([&] { DestroyWindow(other); });
        const auto switchAway = [&] {
            ShowWindow(other, SW_SHOW);
            SetActiveWindow(other);
            require("player loses application focus", until([&] {
                return GetActiveWindow() == other && qApp->applicationState() == Qt::ApplicationInactive;
            }));
        };

        auto *list = host->window();
        const auto geometry = list->geometry();
        const auto selected = panel->selectedId();
        switchAway();
        host->setVisible(true);
        auto above = reinterpret_cast<HWND>(list->winId());
        while (above && above != other) above = GetWindow(above, GW_HWNDPREV);
        check("an open list remains below the active window", list->isVisible() && above == other && GetActiveWindow() == other);
        host->setVisible(false);
        host->setVisible(true, false);
        check("background import defers showing the floating list", host->preferredVisible()
            && !list->isVisible() && GetActiveWindow() == other);
        host->setVisible(true);
        check("background request cannot reactivate the floating list", !list->isVisible() && GetActiveWindow() == other);
        activate(window);
        check("return restores the list without taking focus or changing selection", list->isVisible()
            && list->geometry() == geometry && panel->selectedId() == selected && QApplication::activeWindow() == &window);

        QFileDialog dialog(list, QStringLiteral("Add files"), fixtures);
        dialog.setFileMode(QFileDialog::ExistingFiles);
        activate(dialog);
        auto *edit = dialog.findChild<QLineEdit *>("fileNameEdit");
        require("file dialog has path completion", edit && edit->completer());
        edit->setFocus();
        auto *completion = edit->completer();
        completion->setCompletionPrefix(fixtures + "/E");
        require("fixture paths available for completion", until([&] { return completion->completionCount() >= 2; }));
        completion->complete();
        require("foreground file suggestions appear", until([&] { return completion->popup()->isVisible(); }));
        switchAway();
        require("switching away dismisses file suggestions", until([&] { return !completion->popup()->isVisible(); }));
        completion->complete();
        const auto popup = reinterpret_cast<HWND>(completion->popup()->winId());
        check("late suggestions never appear above the active window", GetActiveWindow() == other && !IsWindowVisible(popup));
        check("background completion leaves the file dialog open without a popup", until([&] {
            return !QApplication::activePopupWidget() && !completion->popup()->isVisible();
        }) && dialog.isVisible() && GetActiveWindow() == other);
        activate(dialog);
        edit->setFocus();
        completion->complete();
        check("file suggestions work after returning", until([&] { return IsWindowVisible(popup); }));
        completion->popup()->hide();
        dialog.reject();
        activate(window);
    }
    void windows()
    {
        auto ids = replace(); host->setVisible(true, false); QTest::qWait(60);
        auto *view = panel->view(); const auto *viewModel = view->model();
        const auto context = video->context(); const int before = loads;
        panel->select(ids[1]); activate(window); view->setFocus(); QTest::keyClick(view, Qt::Key_Return); waitLoaded(ids[1]);
        check("queue Enter plays selected without fullscreen", !window.isFullScreen());
        QSignalSpy toggles(action("play.toggle"), &QAction::triggered); view->setFocus(); QTest::keyClick(view, Qt::Key_Space);
        check("queue Space does not toggle playback", toggles.isEmpty() && paused());
        view->setFocus(); QTest::keyClick(view, Qt::Key_Up, Qt::ControlModifier);
        check("queue Ctrl Up moves selected without seeking", queue->model().idAt(0) == ids[1] && number("time-pos") < 1);
        QInputMethodEvent composing(QString::fromUtf8("中"), {}); QApplication::sendEvent(view, &composing);
        const auto first = queue->model().idAt(0); const int oldLoads = loads;
        QTest::keyClick(view, Qt::Key_Down, Qt::ControlModifier); QTest::keyClick(view, Qt::Key_Return);
        check("IME composition suppresses queue playback and reordering", queue->model().idAt(0) == first && loads == oldLoads);
        QInputMethodEvent finished; QApplication::sendEvent(view, &finished);
        const int stableLoads = loads;
        for (int i = 0; i < 20; ++i) { host->setDetached(true); host->setDetached(false); QTest::qWait(10); }
        check("20 host switches retain model selection playback and GL context", loads == stableLoads && panel->selectedId() == ids[1] && player.itemId() == ids[1] && video->context() == context && paused());
        host->setDetached(true); activate(*host->window()); view->setFocus(); QTest::qWait(80);
        const auto mainHandle = reinterpret_cast<HWND>(window.winId());
        const auto listHandle = reinterpret_cast<HWND>(host->window()->winId());
        check("floating playlist is owned and excluded from the Windows taskbar", host->window()->windowHandle()->transientParent() == window.windowHandle()
            && GetWindow(listHandle, GW_OWNER) == mainHandle && (GetWindowLongPtrW(listHandle, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)
            && !(GetWindowLongPtrW(listHandle, GWL_EXSTYLE) & WS_EX_APPWINDOW));
        const auto *proxy = qobject_cast<const QAbstractProxyModel *>(view->model());
        check("independent list keeps shared model", view->model() == viewModel && proxy && proxy->sourceModel() == &queue->model());
        host->window()->move(host->window()->pos() + QPoint(30, 20)); host->window()->resize(350, 530); const auto geometry = host->window()->geometry();
        window.move(window.pos() + QPoint(15, 10)); QTest::qWait(30); check("moving main does not move independent list", host->window()->geometry() == geometry);
        auto *toggle = window.findChild<QToolButton *>("playlistButton");
        activate(window);
        QTest::mouseClick(toggle, Qt::LeftButton);
        check("one main-window click hides an inactive floating list", !host->visible() && !host->window()->isVisible() && !toggle->isChecked());
        QTest::mouseClick(toggle, Qt::LeftButton);
        check("one click restores floating list and selection", host->window()->isVisible() && toggle->isChecked() && panel->selectedId() == ids[1]);
        switchApplications();
        window.showMinimized(); QTest::qWait(100);
        check("main minimization hides floating list while preserving preference", host->preferredVisible() && !IsWindowVisible(listHandle));
        window.showNormal(); activate(window);
        check("main restore shows floating list at the same position", until([&] { return IsWindowVisible(listHandle) && host->window()->geometry() == geometry; }));

        auto *back = window.findChild<QToolButton *>("backButton");
        auto *forward = window.findChild<QToolButton *>("forwardButton");
        require("direction buttons ready for seeking", until([&] { return action("seek.forwardSmall")->isEnabled(); }));
        player.seek(7);
        require("seek fixture starts at seven seconds", until([&] { return std::abs(number("time-pos") - 7) < .1; }));
        QTest::mouseClick(back, Qt::LeftButton);
        check("left click on back seeks five seconds in current item", until([&] { return std::abs(number("time-pos") - 2) < .1 && player.itemId() == ids[1]; }));
        QTest::mouseClick(forward, Qt::LeftButton);
        check("left click on forward seeks five seconds in current item", until([&] { return std::abs(number("time-pos") - 7) < .1 && player.itemId() == ids[1]; }));
        QTest::mouseClick(forward, Qt::RightButton); waitLoaded(ids[0]);
        QTest::mouseClick(back, Qt::RightButton); waitLoaded(ids[1]);
        check("right clicks skip playlist items without opening a menu", !QApplication::activePopupWidget());
        check("direction icons remain visible after media changes", !back->icon().isNull() && !forward->icon().isNull());
        activate(*host->window()); view->setFocus(); QTest::keyClick(view, Qt::Key_W, Qt::ControlModifier);
        check("Ctrl W hides only independent list", until([&] { return !host->visible(); }) && state == Player::State::Loaded);
        host->setVisible(true); QTest::qWait(40); check("reshow preserves independent geometry", host->window()->geometry() == geometry && host->detached());
        host->window()->close(); check("native close hides without destroying queue", !host->visible() && queue->model().rowCount() == 3);
        host->setVisible(true); window.showNormal(); QTest::qWait(50); activate(*host->window()); view->setFocus(); QTest::keyClick(view, Qt::Key_F11); QTest::qWait(80);
        check("independent F11 controls main fullscreen", window.isFullScreen() && host->window()->isVisible());
        activate(*host->window()); view->setFocus(); QTest::keyClick(view, Qt::Key_Escape); check("independent Escape leaves main fullscreen", window.isFullScreen() && host->visible());
        bool modalSafe = false;
        QTimer::singleShot(80, &window, [&] {
            auto *dialog = QApplication::activeModalWidget(); if (!dialog) return;
            QTest::keyClick(view, Qt::Key_F11); QTest::keyClick(view, Qt::Key_Return);
            modalSafe = window.isFullScreen() && player.itemId() == ids[1]; QTest::keyClick(dialog, Qt::Key_Escape);
        });
        action("window.shortcuts")->trigger(); check("modal dialog protects both windows", modalSafe);
        activate(window); video->setFocus(); QTest::keyClick(video, Qt::Key_Escape); QTest::qWait(80);
        host->setDetached(false); host->setVisible(true, false);
        for (auto size : {QSize(1120,720),QSize(800,500),QSize(640,400)}) {
            window.resize(size); QTest::qWait(80);
            check(QString("playlist layout %1 fits window").arg(size.width()), window.size() == size && panel->width() >= 260);
            if (size.width() < 900) {
                auto *overlay = window.findChild<QWidget *>("playlistOverlay");
                auto *topBar = window.findChild<QWidget *>("playerTopBar");
                auto *controls = window.findChild<QWidget *>("controlBar");
                check("narrow overlay leaves both control bars usable", overlay->y() >= topBar->geometry().bottom() + 1
                    && overlay->geometry().bottom() < controls->mapTo(window.centralWidget(), QPoint()).y());
                const auto geometry = video->geometry(); host->setVisible(false, false); QTest::qWait(40);
                check("narrow overlay hide preserves viewport", video->geometry() == geometry); host->setVisible(true, false);
                activate(window); view->setFocus(); QTest::keyClick(view, Qt::Key_Escape); check("Escape closes overlay one layer", !host->overlayVisible() && !window.isFullScreen()); host->setVisible(true, false);
            }
            shot(QString("docked-%1").arg(size.width()));
        }
        window.resize(1120,720); host->setVisible(true, false); activate(window); video->setFocus(); QTest::keyClick(video, Qt::Key_F11); QTest::qWait(80);
        check("fullscreen initially collapses docked list", !host->visible()); QTest::keyClick(video, Qt::Key_P); check("P opens fullscreen playlist overlay", host->overlayVisible());
        QTest::keyClick(panel->view(), Qt::Key_Escape); check("first Escape dismisses overlay", window.isFullScreen() && !host->visible());
        video->setFocus(); QTest::keyClick(video, Qt::Key_Escape); QTest::qWait(80); check("fullscreen exit restores dock preference", host->visible() && !window.isFullScreen());
        host->setDetached(true); host->setVisible(true); QTest::qWait(50);
        check("detached screenshot", host->window()->grab().save(output + "/detached.png"));
        if (QGuiApplication::screens().size() > 1) { auto *screen = QGuiApplication::screens()[1]; host->window()->move(screen->availableGeometry().center() - host->window()->rect().center()); QTest::qWait(80); check("second-screen list stays usable", screen->availableGeometry().intersects(host->window()->geometry())); }
        check("host switches did not cause unrelated loads", loads == before + 3, {{"before",before},{"after",loads}});
        window.setWindowFlag(Qt::WindowStaysOnTopHint, true); window.show(); QTest::qWait(80);
        check("main topmost flag does not propagate to playlist", !(host->window()->windowFlags() & Qt::WindowStaysOnTopHint));
        window.setWindowFlag(Qt::WindowStaysOnTopHint, false); window.show(); QTest::qWait(80);
        window.close(); check("main close hides independent window", !host->window()->isVisible());
    }
    void run() { ingress(); relatedVideos(); scanner(); transitions(); windows(); }
    bool save()
    {
        bool passed = true; for (const auto &value : checks) passed &= value.toObject()["passed"].toBool();
        QFile file(output + "/results.json"); if (!file.open(QIODevice::WriteOnly)) return false;
        file.write(QJsonDocument(QJsonObject{{"passed",passed},{"devicePixelRatio",video->devicePixelRatioF()},{"screens",QGuiApplication::screens().size()},{"checks",checks}}).toJson()); return passed;
    }
};
}
int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs); QApplication app(argc,argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    app.setApplicationName("zopana"); app.setQuitOnLastWindowClosed(false);
    if (app.arguments().size() == 4 && app.arguments()[1] == "--lifecycle") {
        Suite suite(app.arguments()[2], app.arguments()[3]); app.setQuitOnLastWindowClosed(true);
        suite.host->setDetached(true); suite.host->setVisible(true);
        QTimer::singleShot(100, &suite.window, [&] { suite.window.close(); });
        QTimer::singleShot(3000, &app, [&] { app.exit(3); });
        const int result = app.exec(); suite.check("closing main exits application with independent window present", result == 0 && !suite.host->window()->isVisible());
        return suite.save() ? 0 : 1;
    }
    const auto args = app.arguments();
    const bool relatedOnly = args.size() == 4 && args[1] == "--related-videos";
    if (!relatedOnly && args.size() != 3) return 2;
    try {
        Suite suite(args[relatedOnly ? 2 : 1], args.last());
        try {
            if (relatedOnly) suite.relatedVideos();
            else suite.run();
        } catch (const std::exception &error) {
            suite.check("aborted", false, {{"reason", error.what()}});
        }
        return suite.save() ? 0 : 1;
    }
    catch (const std::exception &error) { std::fprintf(stderr,"%s\n",error.what()); return 2; }
}
