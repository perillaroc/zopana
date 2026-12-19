#include "app/uilanguage.h"
#include "sessionreport.h"
#include "ui/mainwindow.h"
#include "ui/window/topmostcontroller.h"
#include "playback/player.h"
#include "ui/actions/playeractions.h"
#include "settings/settingsstore.h"
#include "settings/historystore.h"
#include "app/sessioncontroller.h"
#include "ui/dialogs/settingsdialog.h"
#include "playlist/playlistcontroller.h"
#include "ui/playlist/playlisthost.h"
#include "video/videowidget.h"
#include "capture/captureservice.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include "ui/dialogs/settingsdialog.h"
#include <QMessageBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <cmath>
#include <functional>
#include <stdexcept>

namespace {
class Suite : public Report
{
public:
    QTemporaryDir temporary;
    SettingsStore settings;
    HistoryStore history;
    Player player;
    MainWindow window;
    SessionController session;
    PlayerActions *actions;
    VideoWidget *video;
    QString fixtures,longFile;
    Suite(QString media,QString out):Report(out),temporary(output+"/session-XXXXXX"),settings(temporary.path()+"/config"),history(temporary.path()+"/data"),window(initialize()),session(player,window,settings,history, settings.load(), UiLanguage::SimplifiedChinese),fixtures(QDir::fromNativeSeparators(QFileInfo(media).absoluteFilePath()))
    {
        video=window.findChild<VideoWidget *>(); actions=window.findChild<PlayerActions *>(); longFile=QDir(fixtures).absoluteFilePath("../zopana-ui-m2-v1/long-grid.mp4"); player.setVolume(0); window.show(); window.raise(); window.activateWindow(); require("main window active",QTest::qWaitForWindowActive(&window)); require("renderer ready",until([&] { return video->rendererReady(); })); dpr=video->devicePixelRatioF(); video->setFocus();
    }
    Player &initialize() { if(!player.initialize()) throw std::runtime_error("engine initialize failed"); return player; }
    ~Suite() { player.shutdown(); }
    void open(const QString &path) { player.openFile(path); require("file loaded",until([&] { return player.state()==Player::State::Loaded && player.seekable() && video->canCapture(); })); }
    void paused(bool value) { player.setPaused(value); require("pause feedback",until([&] { return player.paused()==value; })); }
    void seek(double value) { player.seek(value); require("seek feedback",until([&] { return std::abs(player.position()-value)<.15; })); }
    void shot(const QString &name) { check("screenshot "+name,window.grab().save(output+'/'+name+".png")); }
    void dialog()
    {
        const auto original=session.preferences().captureDirectory; bool seen=false;
        QTimer::singleShot(80,&window,[&] { auto *d=QApplication::activeModalWidget(); if(d) { seen=d->objectName()=="settingsDialog"; d->findChild<QLineEdit *>("captureDirectoryEdit")->setText(temporary.path()+"/cancelled"); qobject_cast<QDialog *>(d)->reject(); } });
        actions->get(PlayerActions::Settings)->trigger(); check("settings cancel leaves runtime and disk unchanged",seen && session.preferences().captureDirectory==original && window.findChild<CaptureService *>()->directory()==original);
        QTimer::singleShot(80,&window,[&] { auto *d=QApplication::activeModalWidget(); if(!d) return; d->findChild<QLineEdit *>("captureDirectoryEdit")->setText(temporary.path()+QString::fromUtf8("/中文 截图")); d->findChild<QLineEdit *>("audioLanguagesEdit")->setText("eng,zho"); d->findChild<QLineEdit *>("subtitleLanguagesEdit")->setText("zho,eng"); auto *box=d->findChild<QDialogButtonBox *>(); box->button(QDialogButtonBox::Apply)->click(); check("screenshot settings-general",d->grab().save(output+"/settings-general.png")); qobject_cast<QDialog *>(d)->reject(); });
        QTest::keyClick(video,Qt::Key_F5); check("F5 settings apply persists after later cancel",settings.load().audioLanguages=="eng,zho" && session.preferences().captureDirectory.contains(QString::fromUtf8("中文 截图")) && window.findChild<CaptureService *>()->directory()==session.preferences().captureDirectory);
        const auto applied = session.preferences().captureDirectory;
        bool draftDefault = false;
        QTimer::singleShot(80, &window, [&] {
            auto *dialog = qobject_cast<SettingsDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            dialog->showPage(SettingsPage::Capture);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::RestoreDefaults)->click();
            draftDefault = dialog->findChild<QLineEdit *>("captureDirectoryEdit")->text() == Preferences::defaults().captureDirectory
                && session.preferences().captureDirectory == applied;
            dialog->reject();
        });
        actions->get(PlayerActions::Settings)->trigger();
        check("restore defaults stays in draft until applied", draftDefault && session.preferences().captureDirectory == applied);
    }
    void bindings()
    {
        bool recorded=false,replaced=false;
        QTimer::singleShot(80,&window,[&] { auto *d=qobject_cast<SettingsDialog *>(QApplication::activeModalWidget()); if(!d) return; d->showPage(SettingsPage::Shortcuts); d->findChild<QLineEdit *>("shortcutFilter")->setText("play.toggle"); auto *first=d->findChild<QKeySequenceEdit *>("shortcutFirst"); first->setFocus(); QTest::keyClick(first,Qt::Key_K,Qt::ControlModifier); recorded=first->keySequence()==QKeySequence("Ctrl+K"); first->setKeySequence(QKeySequence("Ctrl+O"));
            QTimer::singleShot(60,d,[&] { auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()); if(box) for(auto *button:box->buttons()) if(button->text()==QStringLiteral("替换原绑定")) { replaced=true; button->click(); break; } });
            d->findChild<QPushButton *>("setBindingButton")->click(); check("screenshot settings-shortcuts",d->grab().save(output+"/settings-shortcuts.png")); d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click(); qobject_cast<QDialog *>(d)->reject(); });
        actions->get(PlayerActions::Settings)->trigger(); check("shortcut recorder captures one combination",recorded); check("explicit replacement transfers conflicting binding",replaced && actions->get(PlayerActions::PlayPause)->shortcut()==QKeySequence("Ctrl+O") && !actions->get(PlayerActions::Open)->shortcuts().contains(QKeySequence("Ctrl+O")),{{"replaced",replaced},{"playKey",actions->get(PlayerActions::PlayPause)->shortcut().toString()},{"openKey",actions->get(PlayerActions::Open)->shortcut().toString()},{"defaults",QJsonObject::fromVariantMap(actions->defaultBindings())},{"overrides",QJsonObject::fromVariantMap(session.preferences().shortcuts)}});
        auto restored=session.preferences(); restored.shortcuts.remove("play.toggle"); restored.shortcuts.remove("file.open"); require("default map restored after conflict",session.applyPreferences(restored) && actions->get(PlayerActions::Open)->shortcuts().contains(QKeySequence("Ctrl+O")));
        for(const auto &key:QStringList{"Esc","Tab","Shift+Tab","F11","Alt+F4","Ctrl+K, Ctrl+C"}) check("reject reserved or chord binding "+key,!actions->bindingError("play.toggle",{key}).isEmpty());
        check("window scope rejects bare letters and editing shortcuts",!actions->bindingError("file.open",{"A"}).isEmpty() && !actions->bindingError("file.open",{"Ctrl+C"}).isEmpty());
        check("watching and queue bindings are exclusive",!actions->conflicts("play.toggle",{"Delete"},{}).contains("queue.removeSelected"));
        check("normalized punctuation aliases conflict",actions->conflicts("play.toggle",{"Ctrl+Shift+="},{}).contains("sub.scaleUp"));
        check("window and watching bindings overlap",actions->conflicts("play.toggle",{"Ctrl+O"},{}).contains("file.open"));
        auto p=session.preferences(); p.shortcuts["play.toggle"]=QStringList{"Ctrl+P"}; p.shortcuts["future.command"]=QStringList{"Ctrl+F12"}; require("apply custom shortcut",session.applyPreferences(p));
        check("active QAction and tooltip update immediately",actions->get(PlayerActions::PlayPause)->shortcuts()==QList<QKeySequence>{QKeySequence("Ctrl+P")} && actions->get(PlayerActions::PlayPause)->toolTip().contains("Ctrl+P"));
        paused(true); video->setFocus(); QTest::keyClick(video,Qt::Key_P,Qt::ControlModifier); require("custom shortcut plays",until([&] { return !player.paused(); })); paused(true); QTest::keyClick(video,Qt::Key_Space); QTest::qWait(60); check("old binding is removed",player.paused());
        QLineEdit edit(&window); edit.setGeometry(20,60,250,32); edit.show(); edit.raise(); edit.setFocus(); QTest::keyClick(&edit,Qt::Key_P,Qt::ControlModifier); QTest::keyClicks(&edit,"typing"); check("editor keeps native keys and blocks custom watching shortcut",player.paused() && edit.text()=="typing"); edit.hide(); video->setFocus();
        bool help=false; QTimer::singleShot(80,&window,[&] { auto *d=QApplication::activeModalWidget(); if(d) { for(auto *table:d->findChildren<QTableWidget *>()) for(int row=0;row<table->rowCount();++row) for(int c=0;c<table->columnCount();++c) if(table->item(row,c) && table->item(row,c)->text().contains("Ctrl+P")) help=true; qobject_cast<QDialog *>(d)->reject(); } }); actions->get(PlayerActions::Shortcuts)->trigger(); check("shortcut help shows current mapping",help);
        auto invalid=p.shortcuts; invalid["audio.nextTrack"]=QStringList{"F11"}; const auto ignored=actions->applyBindings(invalid); check("invalid loaded bindings fall back without losing valid overrides",ignored.contains("audio.nextTrack") && actions->get(PlayerActions::PlayPause)->shortcut()==QKeySequence("Ctrl+P") && actions->get(PlayerActions::AudioNext)->shortcut()==QKeySequence("J"),{{"ignored",QJsonArray::fromStringList(ignored)},{"playKey",actions->get(PlayerActions::PlayPause)->shortcut().toString()},{"audioKey",actions->get(PlayerActions::AudioNext)->shortcut().toString()},{"overrides",QJsonObject::fromVariantMap(invalid)}});
        p.shortcuts.remove("play.toggle"); require("restore default binding",session.applyPreferences(p)); check("default Space and fixed F11 survive reset",actions->get(PlayerActions::PlayPause)->shortcut()==QKeySequence(Qt::Key_Space) && actions->get(PlayerActions::Fullscreen)->shortcuts().contains(QKeySequence(Qt::Key_F11)));
    }
    void resume()
    {
        auto p=session.preferences(); p.recordHistory=true; p.resumePolicy=0; session.applyPreferences(p); history.remember(longFile,45,137); history.waitForSaved(); open(longFile);
        require("valid breakpoint shows paused prompt",until([&] { return session.resumePending() && window.findChild<QWidget *>("resumePrompt")->isVisible() && player.paused(); }));
        check("continue is default keyboard focus",QApplication::focusWidget()==window.findChild<QPushButton *>("resumeContinueButton")); shot("resume-prompt"); QTest::keyClick(window.findChild<QPushButton *>("resumeContinueButton"),Qt::Key_Return); require("continue seeks before playback",until([&] { return !session.resumePending() && !player.paused() && player.position()>=45 && player.position()<47; }));
        paused(true); seek(50); session.flushProgress(); history.waitForSaved(); check("pause and explicit progress flush persist position",std::abs(history.find(longFile)->position-50)<.15);
        open(fixtures+"/grid.mp4"); open(longFile); require("prompt appears on reopening",until([&] { return session.resumePending() && window.findChild<QWidget *>("resumePrompt")->isVisible(); }));
        video->setFocus(); player.seek(12); require("user seek dismisses prompt and honors target",until([&] { return !session.resumePending() && !player.paused() && player.position()>=12 && player.position()<14; }));
        paused(true); seek(45); session.flushProgress(); open(fixtures+"/grid.mp4"); open(longFile); require("prompt before user play",until([&] { return session.resumePending() && player.paused(); })); video->setFocus(); QTest::keyClick(video,Qt::Key_Space); require("user play dismisses prompt from start",until([&] { return !session.resumePending() && !player.paused() && player.position()<3; }));
        paused(true); seek(45); session.flushProgress(); open(fixtures+"/grid.mp4"); open(longFile); require("timeout prompt active",until([&] { return window.findChild<QWidget *>("resumePrompt")->isVisible(); })); require("eight second timeout starts from beginning",until([&] { return !session.resumePending() && !player.paused() && player.position()<3; },9500));
        paused(true); seek(45); session.flushProgress(); player.stop(); history.waitForSaved(); check("stop preserves stored breakpoint",history.find(longFile)->position>=44.8); actions->get(PlayerActions::PlayPause)->trigger(); require("play after stop starts at zero without prompt",until([&] { return player.state()==Player::State::Loaded && !session.resumePending() && !player.paused() && player.position()<3; }));
        paused(true); seek(45); session.flushProgress(); p=session.preferences(); p.resumePolicy=1; session.applyPreferences(p); open(fixtures+"/grid.mp4"); open(longFile); require("always resume applies valid point automatically",until([&] { return !session.resumePending() && !player.paused() && player.position()>=45 && player.position()<48; }));
        paused(true); p=session.preferences(); p.resumePolicy=2; session.applyPreferences(p); open(fixtures+"/grid.mp4"); open(longFile); require("start-over policy ignores saved point",until([&] { return !session.resumePending() && !player.paused() && player.position()<3; }));
    }
    void records()
    {
        auto p=session.preferences(); p.recordHistory=false; session.applyPreferences(p); const auto count=history.entries().size(); open(fixtures+"/portrait.mp4"); paused(true); session.flushProgress(); check("disabled history stops new entries and retains old records",history.entries().size()==count && !history.find(fixtures+"/portrait.mp4"));
        p=session.preferences(); p.recordHistory=true; session.applyPreferences(p); session.flushProgress(); check("reenabled recording can record current media",history.find(fixtures+"/portrait.mp4").has_value());
        session.clearHistory(); QTest::qWait(5300); session.flushProgress(); history.waitForSaved(); check("clear blocks periodic and pause-based recreation",history.entries().isEmpty());
        p=session.preferences(); p.recordHistory=false; session.applyPreferences(p); p.recordHistory=true; session.applyPreferences(p); session.flushProgress(); check("history toggle cannot undo current-file clear suppression",history.entries().isEmpty());
        player.openFile(fixtures+"/portrait.mp4",0,{},true); require("automatic replay loads",until([&] { return player.state()==Player::State::Loaded && video->canCapture(); })); session.flushProgress(); check("automatic replay cannot undo clear suppression",history.entries().isEmpty());
        open(fixtures+"/portrait.mp4"); paused(true); session.flushProgress(); check("explicit reopen releases clear suppression",history.entries().size()==1);
        QStringList recentFixtures;
        for (int i = 0; i < 12; ++i) {
            const auto path = temporary.path() + QString("/recent-%1.mkv").arg(i);
            write(path, "recent fixture");
            recentFixtures.append(QFileInfo(path).canonicalFilePath());
            history.remember(path, 0, 16);
        }
        QTest::qWait(100);
        auto *menu = window.findChild<QMenu *>("recentFilesMenu");
        check("file menu shows only ten recent paths", menu->actions().size() == 10);
        QString removedPath;
        for (const auto *action : menu->actions()) {
            if (recentFixtures.contains(action->toolTip())) {
                removedPath = action->toolTip();
                break;
            }
        }
        require("remove only a temporary recent fixture", !removedPath.isEmpty() && QFile::remove(removedPath));
        QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection);
        bool missingDisabled = false;
        for (const auto *action : menu->actions()) {
            if (action->toolTip().section('\n', 0, 0) == removedPath) missingDisabled = !action->isEnabled();
        }
        check("missing recent file stays visible and disabled", missingDisabled);
        session.saveWindows(); check("runtime subtitle scale and mode persist",settings.load().subtitleScale==player.propertyTarget("sub-scale").toDouble());
        open(fixtures+QString::fromUtf8("/网格 multi.mkv")); paused(true); const auto selected=player.mediaProperty("aid"); p=session.preferences(); p.audioLanguages="jpn"; p.subtitleLanguages="jpn"; session.applyPreferences(p); QTest::qWait(80); check("language preference preserves current manual selection",player.mediaProperty("aid")==selected);
        open(fixtures+QString::fromUtf8("/网格 multi.mkv")); require("language preference applies to next audio and subtitle tracks",until([&] { bool audio=false,sub=false; for(const auto &track:player.tracks()) { audio|=track.type=="audio" && track.language=="jpn" && track.id==player.mediaProperty("aid").toLongLong(); sub|=track.type=="sub" && track.language=="jpn" && track.id==player.mediaProperty("sid").toLongLong(); } return audio && sub; })); paused(true); shot("m5-player");
        seek(player.lastPosition()); session.flushProgress(); require("EOF test has a stored nonzero position",history.find(player.path()) && history.find(player.path())->position>10); player.setPaused(false); require("natural EOF reached",until([&] { return player.state()==Player::State::Ended; })); check("natural EOF clears saved progress and retains recent item",history.find(player.path()) && history.find(player.path())->position==0);
    }
    void run() { dialog(); open(fixtures+QString::fromUtf8("/网格 multi.mkv")); session.flushProgress(); check("playback is not recorded by default",history.entries().isEmpty()); bindings(); resume(); records(); }
};
void roundtrip(Report &r,const QString &fixtures,bool reading,bool closeInFullscreen)
{
    const QSize normalSize(1000,650);
    SettingsStore settings(r.output+"/persist/config"); HistoryStore history(r.output+"/persist/data");
    if(!reading) { auto p=Preferences::defaults(); p.recordHistory=true; p.volume=37; p.muted=true; p.standardMode=true; p.subtitleScale=1.3; p.mainGeometry=QRect(QPoint(60,80),normalSize); p.playlistGeometry=QRect(1100,120,320,480); p.detached=true; p.playlistVisible=true; p.dockWidth=360; p.shortcuts["play.toggle"]=QStringList{"Ctrl+P"}; r.require("seed restart preferences",settings.save(p)); }
    Player player; r.require("restart engine initialized",player.initialize()); MainWindow window(player); SessionController session(player,window,settings,history, settings.load(), UiLanguage::SimplifiedChinese); window.show(); window.raise(); window.activateWindow(); auto *video=window.findChild<VideoWidget *>(); r.require("restart window ready",QTest::qWaitForWindowActive(&window) && until([&] { return video->rendererReady(); })); r.dpr=video->devicePixelRatioF(); auto *host=window.findChild<PlaylistHost *>(); auto *actions=window.findChild<PlayerActions *>();
    auto *maximize=window.findChild<QToolButton *>("windowMaximizeButton");
    if(reading) {
        r.check("restart restores fullscreen-only mode without pinning the maximized window",
                window.sessionUi().topmost.mode() == TopmostMode::Fullscreen && !window.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        r.check("restart restores 60 percent window opacity without dimming the detached playlist",
                window.opacity() == WindowOpacity{60, 60} && qRound(window.windowOpacity() * 100) == 60
                && host->window()->windowOpacity() == 1.0);
        r.require("restart audio state restored",until([&] { return player.volumeTarget()==37 && player.muted(); }));
        auto *standardMode=actions->get(PlayerActions::StandardMode);
        auto *modeButton=window.findChild<QToolButton *>("inputModeButton");
        r.check("restart restores the visible mode and subtitle scale",standardMode->isChecked() && modeButton->text()==standardMode->text()
            && std::abs(player.propertyTarget("sub-scale").toDouble()-1.3)<.001);
        r.check("restart restores detached visible list without minimization",host->detached() && host->preferredVisible() && !host->window()->isMinimized());
        r.check("restart opens without fullscreen, minimization, or a media file",!window.isFullScreen() && !window.isMinimized() && player.path().isEmpty());
        r.check("restart restores the playback rate and starts with fitted framing",video->zoomScale()==1
            && video->viewFocus()==QPointF(.5,.5) && player.propertyTarget("speed").toDouble()==2);
        r.require("restart opens maximized",window.isMaximized());
        r.check("restart restores shortcut overrides",actions->get(PlayerActions::PlayPause)->shortcut()==QKeySequence("Ctrl+P"));
        const auto *menu=window.findChild<QMenu *>("recentFilesMenu");
        r.require("enabled history remains accessible in the File menu after restart",session.preferences().recordHistory && history.entries().size()>=8 && menu && menu->isEnabled() && menu->actions().size()==history.entries().size());
        r.check("startup offers Open with history enabled",window.findChild<QToolButton *>("emptyOpenButton")->isVisible());
        r.check("restart geometry remains visible",window.screen()->availableGeometry().intersects(window.frameGeometry()) && host->window()->screen()->availableGeometry().intersects(host->window()->frameGeometry()));
        QTest::mouseClick(maximize,Qt::LeftButton);
        r.require("restore button leaves maximized mode",until([&] { return !window.isMaximized(); }));
        QTest::qWait(80);
        r.check("restore button returns to the original window size",window.size()==normalSize,{{"width",window.width()},{"height",window.height()}});
        const auto normal=window.geometry(); window.resize(640,400); QTest::qWait(80);
        r.check("narrow startup reserves space for both times",window.findChild<QLabel *>("currentTimeLabel")->isVisible()
            && window.findChild<QLabel *>("durationTimeLabel")->isVisible());
        window.grab().save(r.output+"/startup-640.png"); window.setGeometry(normal); window.showMaximized();
    } else {
        for(int i=0;i<8;++i) { const auto path=r.output+QString("/persist/recent-%1.mkv").arg(i); write(path,"restart recent fixture"); history.remember(path,0,16); }
        player.openFile(fixtures+"/grid.mp4"); r.require("restart writer media ready",until([&] { return player.state()==Player::State::Loaded && video->canCapture(); })); player.setPaused(true); video->zoomSteps(5); player.setMediaProperty("speed",2.0);
        r.require("writer view scale reaches target",until([&] { return std::abs(video->zoomScale()-std::pow(1.15,5))<.000001; }));
        window.setOpacity(window.opacity().withPercent(60));
        window.sessionUi().topmost.setMode(TopmostMode::Fullscreen);
        host->window()->showMinimized();
        r.check("original window has the configured size",window.size()==normalSize,{{"width",window.width()},{"height",window.height()}});
        // Persist the native Windows maximized state before entering immersive fullscreen.
        window.showMaximized();
        r.require("writer window maximizes",until([&] { return window.isMaximized(); }));
        actions->get(PlayerActions::Fullscreen)->trigger();
        r.require("writer enters fullscreen",until([&] { return window.isFullScreen(); }));
        r.check("fullscreen pins before saving the session", window.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        if(!closeInFullscreen) {
            QTest::qWait(100);
            session.saveWindows();
            const auto fullscreenSettings=settings.load();
            r.check("fullscreen and minimized list excluded from persisted flags",fullscreenSettings.detached && fullscreenSettings.playlistVisible && fullscreenSettings.maximized);
            r.check("fullscreen preserves the original window size",fullscreenSettings.mainGeometry.size()==normalSize,{{"width",fullscreenSettings.mainGeometry.width()},{"height",fullscreenSettings.mainGeometry.height()}});
            actions->get(PlayerActions::Fullscreen)->trigger();
            r.require("writer exits fullscreen before closing maximized",until([&] { return window.isMaximized() && !window.isFullScreen(); }));
        }
    }
    if(closeInFullscreen) {
        r.require("quit requested while still fullscreen",window.isFullScreen());
        actions->get(PlayerActions::Quit)->trigger();
        r.require("quit closes the window",!window.isVisible());
    } else {
        window.close();
    }
    if(!reading) {
        const auto saved=settings.load();
        r.check("closing saves the maximized state and original window size",saved.maximized && saved.mainGeometry.size()==normalSize,{{"width",saved.mainGeometry.width()},{"height",saved.mainGeometry.height()}});
    }
    history.waitForSaved(); player.shutdown();
}
void crashCheckpoint(Report &r,const QString &fixtures,bool reading)
{
    const auto path=QDir(fixtures).absoluteFilePath("../zopana-ui-m2-v1/long-grid.mp4"); SettingsStore settings(r.output+"/persist/config"); HistoryStore history(r.output+"/persist/data");
    if(reading) { const auto entry=history.find(path); r.check("abrupt exit recovers last periodic checkpoint",entry && entry->resumable() && entry->position>=45 && entry->position<60); return; }
    auto p=settings.load(); p.recordHistory=true; r.require("enable history for checkpoint test",settings.save(p));
    history.clear(); history.waitForSaved(); Player player; r.require("checkpoint engine initialized",player.initialize()); MainWindow window(player); SessionController session(player,window,settings,history, settings.load(), UiLanguage::SimplifiedChinese); player.setVolume(0); window.show(); auto *video=window.findChild<VideoWidget *>();
    r.require("checkpoint renderer ready",until([&] { return video->rendererReady(); })); player.openFile(path); r.require("checkpoint media loaded",until([&] { return player.state()==Player::State::Loaded && player.lastPosition()>0; }));
    player.seek(45); r.require("checkpoint seek reached",until([&] { return player.position()>=45 && player.position()<47; }));
    r.require("five second timer records progress",until([&] { const auto entry=history.find(path); return entry && entry->position>=45; },7000));
    r.require("periodic checkpoint reaches disk",until([&] { HistoryStore reader(r.output+"/persist/data"); const auto entry=reader.find(path); return entry && entry->position>=45; }));
    write(r.output+"/checkpoint-ready","ready");
    // The runner terminates this owned child after its atomic checkpoint exists.
    for(int i=0;i<6000;++i) QTest::qWait(10);
    player.shutdown(); throw std::runtime_error("runner did not terminate checkpoint child");
}
}
int main(int argc,char **argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs); QApplication app(argc,argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    SettingsStore::setApplicationIdentity(); app.setQuitOnLastWindowClosed(false);
    if(app.arguments().size()!=4) return 2; const auto mode=app.arguments()[1],fixtures=app.arguments()[2],output=app.arguments()[3];
    if(mode=="ui" || mode=="bindings") { try { Suite suite(fixtures,output); try { if(mode=="ui") suite.run(); else { suite.dialog(); suite.open(suite.fixtures+QString::fromUtf8("/网格 multi.mkv")); suite.bindings(); } } catch(const std::exception &e) { suite.check("aborted",false,{{"reason",e.what()}}); } return suite.save()?0:1; } catch(const std::exception &e) { std::fprintf(stderr,"%s\n",e.what()); return 2; } }
    Report report(output); try { if(mode=="write" || mode=="write-fullscreen" || mode=="read") roundtrip(report,QDir::fromNativeSeparators(QFileInfo(fixtures).absoluteFilePath()),mode=="read",mode=="write-fullscreen"); else if(mode=="crash-write" || mode=="crash-read") crashCheckpoint(report,QDir::fromNativeSeparators(QFileInfo(fixtures).absoluteFilePath()),mode=="crash-read"); else return 2; } catch(const std::exception &e) { report.check("aborted",false,{{"reason",e.what()}}); } return report.save()?0:1;
}
