#include "checks.h"
#include "settings/preferences.h"

void runChecks(const QDir &)
{
    auto current = Preferences::defaults();
    check(current.opacity == WindowOpacity{} && current.opacity.toggled() == WindowOpacity{70, 70},
          "the first toggle uses 70 percent");
    current.opacity = current.opacity.withPercent(60);
    check(current.opacity.toggled() == WindowOpacity{100, 60}
          && current.opacity.toggled().toggled() == current.opacity, "toggling restores the last translucent value");
    check(current.opacity.withPercent(25) == WindowOpacity{30, 30}
          && current.opacity.withPercent(105) == WindowOpacity{100, 60}, "opacity steps respect both limits");
    current.settingsPage = SettingsPage::Shortcuts;
    current.shortcuts["play.toggle"] = QStringList{"Ctrl+P"};
    current.shortcuts["future.action"] = QStringList{"Ctrl+F12"};
    auto draft = current;
    draft.seekSmallSeconds = 12;
    draft.shortcuts.remove("play.toggle");
    draft.shortcuts["play.stop"] = QStringList{};
    draft.userRotationDeg = 270;

    current.volume = 31;
    current.opacity = current.opacity.withPercent(85);
    current.userRotationDeg = 90;
    current.autoRotateLandscape = true;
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

    edits.autoRotateLandscape = true;
    expected.autoRotateLandscape = false;
    check(edits.merge(current, draft) == expected, "automatic rotation changes only when explicitly edited");

    edits.resetAll = true;
    expected = Preferences::defaults();
    expected.settingsPage = current.settingsPage;
    expected.shortcuts = draft.shortcuts;
    expected.seekSmallSeconds = 12;
    expected.userRotationDeg = 270;
    check(edits.merge(current, draft) == expected, "reset preserves the page, unknown bindings and edits made after reset");
}
