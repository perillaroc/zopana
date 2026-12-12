#include "checks.h"
#include "sessionreport.h"
#include "settings/settingsstore.h"
#include "settings/historystore.h"
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>

void runChecks(const QDir &output)
{
    SettingsStore::setApplicationIdentity();
    {
        QTemporaryDir opacityDir;
        check(opacityDir.isValid(), "isolated directory for window opacity settings");
        SettingsStore windows(opacityDir.path());
        QSettings raw(windows.fileName(), QSettings::IniFormat);
        raw.setValue("future/keep", 42);
        raw.sync();
        check(windows.load().opacity == WindowOpacity{}, "old INI defaults to fully opaque");
        raw.setValue("window/opacity", "50.5");
        raw.setValue("window/lastTranslucentOpacity", 100);
        raw.sync();
        check(windows.load().opacity == WindowOpacity{}, "invalid opacity fields fall back to defaults");
        raw.setValue("window/opacity", 29);
        raw.setValue("window/lastTranslucentOpacity", 99);
        raw.sync();
        check(windows.load().opacity == WindowOpacity{100, 99}, "one bad value does not erase valid memory");
        raw.setValue("window/opacity", 30);
        raw.sync();
        auto stored = windows.load();
        check(stored.opacity == WindowOpacity{30, 30}, "a translucent current value overrides stale memory");
        stored.opacity = stored.opacity.toggled();
        check(windows.save(stored) && windows.load().opacity == WindowOpacity{100, 30},
              "opacity and translucent memory round trip");
        raw.sync();
        check(raw.value("future/keep").toInt() == 42, "saving opacity preserves unrelated fields");
    }
    Report r(output.absolutePath());
    QTemporaryDir temporary(r.output+"/stores-XXXXXX"); r.require("temporary data directory",temporary.isValid()); const auto root=temporary.path(); SettingsStore settings(root+"/config");
    const auto defaults=settings.load(); r.check("default preferences and stable app identity",!defaults.recordHistory && defaults.resumePolicy==0 && defaults.volume==100 && defaults.subtitleScale==1 && QCoreApplication::organizationName()=="zopana" && QCoreApplication::applicationName()=="zopana");
    auto p=defaults; p.volume=35; p.muted=true; p.standardMode=true; p.captureDirectory=root+QString::fromUtf8("/中文 截图"); p.mainGeometry=QRect(100,100,900,600); p.detached=true; p.playlistVisible=true; p.playlistGeometry=QRect(1000,150,320,500); p.dockWidth=380; p.shortcuts["future.command"]=QStringList{"Ctrl+F12"}; r.require("INI preferences save atomically",settings.save(p));
    { QSettings raw(settings.fileName(),QSettings::IniFormat); raw.setValue("schemaVersion",9); raw.setValue("future/keep","retained"); raw.setValue("audio/volume","invalid"); raw.setValue("history/resumePolicy",999); raw.sync(); }
    const auto loaded=settings.load(); r.check("invalid values fall back while valid fields survive",loaded.volume==100 && loaded.resumePolicy==0 && loaded.muted && loaded.detached && loaded.standardMode && loaded.mainGeometry==p.mainGeometry && loaded.captureDirectory==p.captureDirectory);
    r.require("save compatible settings",settings.save(loaded)); { QSettings raw(settings.fileName(),QSettings::IniFormat); r.check("unknown INI fields and future schema survive",raw.value("future/keep").toString()=="retained" && raw.value("schemaVersion").toInt()==9 && loaded.shortcuts.contains("future.command")); }
    write(root+"/partial/settings.ini","[audio]\nvolume=42\n[broken\ninvalid\n[input]\nstandardMode=true\n"); SettingsStore partial(root+"/partial"); const auto partialValues=partial.load(); r.check("partially corrupt INI preserves readable values",partialValues.volume==42 && !partial.error().isEmpty()); r.check("partially corrupt INI can be rewritten",partial.save(partialValues));
    HistoryStore history(root+"/history"); QSignalSpy saved(&history,&HistoryStore::saved);
    for(int i=0;i<60;++i) { const auto path=root+QString("/media/episode-%1.bin").arg(i); write(path,"immutable test media"); history.remember(path,45,137); }
    history.waitForSaved(); r.check("recent history caps at fifty and writes coalesce",history.entries().size()==50 && saved.count()<=2 && !saved.isEmpty());
    const auto item=history.entries().first(); r.check("valid point requires thirty seconds on both sides",item.resumable()); history.remember(item.path.toUpper(),30,137); r.check("case-insensitive local paths deduplicate",history.entries().size()==50 && !history.find(item.path)->resumable());
    history.remember(item.path,45,75); r.check("near-end point does not resume",!history.find(item.path)->resumable()); history.remember(item.path,45,137); history.waitForSaved();
    { HistoryStore restored(root+"/history"); r.check("JSON round trip preserves metadata and position",restored.entries().size()==50 && restored.find(item.path)->resumable()); }
    write(item.path,"changed size"); r.check("changed media invalidates old breakpoint",!history.find(item.path)->matchesFile() && !history.find(item.path)->resumable());
    QFile::remove(item.path); r.check("missing file remains recent but cannot resume",history.find(item.path).has_value() && !history.find(item.path)->matchesFile());
    const auto end=history.entries()[1].path; history.remember(end,100,137,true); r.check("natural EOF clears only progress",history.find(end)->position==0 && history.entries().size()==50);
    history.clear(); history.waitForSaved(); { HistoryStore restored(root+"/history"); r.check("clear persists empty history",restored.entries().isEmpty()); }
    write(root+"/corrupt/history.json","{bad json"); HistoryStore corrupt(root+"/corrupt"); r.check("corrupt history is ignored with visible error information",corrupt.entries().isEmpty() && !corrupt.loadError().isEmpty());
    write(root+"/blocked","file blocks directory creation"); SettingsStore blocked(root+"/blocked"); r.check("settings destination failure is reported",!blocked.save(defaults) && !blocked.error().isEmpty());
    SettingsStore readonly(root+"/readonly"); r.require("create read-only settings fixture",readonly.save(defaults)); QFile before(readonly.fileName()); if(!before.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read settings fixture"); const auto oldBytes=before.readAll(); before.close();
    r.require("mark owned settings file read-only",QFile::setPermissions(readonly.fileName(),QFile::ReadOwner)); auto changed=defaults; changed.volume=27; const bool denied=!readonly.save(changed); QFile after(readonly.fileName()); if(!after.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read original settings"); const auto newBytes=after.readAll(); after.close(); if(!QFile::setPermissions(readonly.fileName(),QFile::ReadOwner|QFile::WriteOwner)) throw std::runtime_error("cannot restore fixture permissions"); r.check("read-only target preserves prior atomic settings",denied && oldBytes==newBytes);
    HistoryStore failed(root+"/blocked"); QSignalSpy errors(&failed,&HistoryStore::error); failed.remember(end,50,137); failed.flush(); r.require("background history failure returns",until([&] { return !errors.isEmpty(); })); failed.remember(end,55,137); failed.waitForSaved(); r.check("storage failure keeps session state and reports once",failed.find(end)->position==55 && errors.count()==1);
    if (!r.save()) throw std::runtime_error("storage checks failed");
}
