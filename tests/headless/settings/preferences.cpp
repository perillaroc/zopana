#include "checks.h"
#include "settings/preferences.h"

void runChecks(const QDir &)
{
    auto current = Preferences::defaults();
    current.settingsPage = SettingsPage::Shortcuts;
    current.shortcuts["play.toggle"] = QStringList{"Ctrl+P"};
    current.shortcuts["future.action"] = QStringList{"Ctrl+F12"};
    auto draft = current;
    draft.seekSmallSeconds = 12;
    draft.shortcuts.remove("play.toggle");
    draft.shortcuts["play.stop"] = QStringList{};
    draft.userRotationDeg = 270;

    current.volume = 31;
    current.userRotationDeg = 90;
    current.mainGeometry = QRect(50, 50, 800, 600);
    current.lastVideoScale = 1.5;
    SettingsEdits edits;
    edits.seekSmallSeconds = true;
    edits.shortcuts = {"play.toggle", "play.stop"};

    auto expected = current;
    expected.seekSmallSeconds = 12;
    expected.shortcuts = draft.shortcuts;
    check(edits.merge(current, draft) == expected, "apply preserves live state and distinguishes removed and cleared bindings");
    edits.userRotationDeg = true;
    expected.userRotationDeg = 270;
    check(edits.merge(current, draft) == expected, "explicit rotation edit overrides live rotation");

    edits.resetAll = true;
    expected = Preferences::defaults();
    expected.settingsPage = current.settingsPage;
    expected.shortcuts = draft.shortcuts;
    expected.seekSmallSeconds = 12;
    expected.userRotationDeg = 270;
    check(edits.merge(current, draft) == expected, "reset preserves the page, unknown bindings and edits made after reset");
}
