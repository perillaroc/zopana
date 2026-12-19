#include "checks.h"
#include "app/uilanguage.h"
#include "settings/settingsstore.h"
#include <QCoreApplication>
#include <QSettings>

void runChecks(const QDir &dir)
{
    using enum UiLanguage;
    check(UiTranslations::resolve(English, {"zh-CN"}) == English &&
          UiTranslations::resolve(SimplifiedChinese, {"en-US"}) == SimplifiedChinese, "explicit overrides");
    for (const auto *tag : {"zh-Hans-CN", "zh-Hans", "zh-SG", "zh-CN"})
        check(UiTranslations::resolve(System, {"fr-FR", tag, "en"}) == SimplifiedChinese, tag);
    check(UiTranslations::resolve(System, {"en-GB", "zh-CN"}) == English, "first supported language");
    check(UiTranslations::resolve(System, {"zh-Hant-TW", "zh-TW", "zh", "fr"}) == English &&
          UiTranslations::resolve(System, {}) == English, "unsupported fallback");

    SettingsStore store(dir.path());
    auto p = store.load();
    check(p.uiLanguage == System, "missing preference follows system");
    p.audioLanguages = "eng,jpn";
    p.subtitleLanguages = "zho";
    p.shortcuts["file.open"] = QStringList{"Ctrl+Shift+U"};
    auto draft = p;
    draft.uiLanguage = SimplifiedChinese;
    draft.volume = 2;
    SettingsEdits edits;
    check(edits.merge(p, draft) == p, "unedited language preserved");
    edits.uiLanguage = true;
    p = edits.merge(p, draft);
    check(p.uiLanguage == SimplifiedChinese && p.volume != 2 && p.audioLanguages == "eng,jpn", "language edit retains other preferences");
    p.settingsPage = SettingsPage::InterfaceLanguage;
    const auto matches = [&] {
        auto loaded = store.load();
        // INI represents a one-key QStringList as a scalar. Compare the binding as used by the player.
        loaded.shortcuts["file.open"] = loaded.shortcuts.value("file.open").toStringList();
        return loaded == p;
    };
    for (auto language : {SimplifiedChinese, English, System}) {
        p.uiLanguage = language;
        check(store.save(p) && matches(), "settings round trip");
    }
    {
        QSettings ini(store.fileName(), QSettings::IniFormat);
        ini.setValue("ui/language", "unknown");
    }
    check(matches(), "unknown language preserves other fields");
    const auto open = [] { return QCoreApplication::translate("PlayerActions", "Open File…"); };
    const auto count = [](int n) {
        return QCoreApplication::translate("PlaylistController", "Exported %n item(s) to the local playlist.", nullptr, n);
    };
    {
        UiTranslations translations(English);
        check(open() == "Open File…" && count(0).contains("0 items") && count(1).contains("1 item to")
              && count(2).contains("2 items"), "English action and plural forms");
    }
    {
        UiTranslations translations(SimplifiedChinese);
        check(translations.active() == SimplifiedChinese && open() == "打开文件…"
              && count(2) == "已导出 2 个项目到本地片单。", "embedded application catalog");
        check(QCoreApplication::translate("QPlatformTheme", "Cancel") == "取消", "embedded Qt catalog");
    }
    UiTranslations missing(SimplifiedChinese, ":/missing");
    check(missing.active() == English && open() == "Open File…", "missing catalog falls back to source text");
}
