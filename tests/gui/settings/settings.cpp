#include "app/uilanguage.h"
#include "settingsini.h"
#include "capture/captureservice.h"
#include "ui/mainwindow.h"
#include "ui/actions/playeractions.h"
#include "ui/playlist/playlisthost.h"
#include "app/sessioncontroller.h"
#include "ui/dialogs/settingsdialog.h"
#include "ui/theme.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTest>
#include <QThread>
#include <QTreeWidget>

#include <clocale>
#include <cstdio>
#include <exception>
#include <stdexcept>

namespace {
void require(bool condition, const char *description)
{
    if (!condition) throw std::runtime_error(description);
    std::printf("PASS %s\n", description);
    std::fflush(stdout);
}

bool until(auto predicate, int timeout = 6000)
{
    QElapsedTimer clock;
    clock.start();
    while (!predicate() && clock.elapsed() < timeout) QTest::qWait(10);
    return predicate();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("read probe file");
    return file.readAll();
}

void writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly)
        || file.write(bytes) != bytes.size()) throw std::runtime_error("write probe file");
}

struct Session {
    SettingsStore settings;
    HistoryStore history;
    Player player;
    MainWindow window;
    SessionController controller;
    PlayerActions *actions = window.findChild<PlayerActions *>();

    static Player &initialize(Player &player)
    {
        if (!player.initialize()) throw std::runtime_error("initialize libmpv");
        return player;
    }

    Session(const QString &root)
        : settings(root + "/config"), history(root + "/data"), window(initialize(player)), controller(player, window, settings, history, settings.load(), UiLanguage::SimplifiedChinese)
    {
        window.show();
        auto *video = window.findChild<VideoWidget *>();
        require(until([&] { return video->rendererReady(); }), "settings probe window initializes");
    }

    void edit(auto operation, PlayerActions::Id opener = PlayerActions::Settings)
    {
        std::exception_ptr failure;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = window.findChild<SettingsDialog *>("settingsDialog");
            if (!dialog) { failure = std::make_exception_ptr(std::runtime_error("settings dialog missing")); return; }
            try {
                operation(*dialog, *dialog->findChild<QDialogButtonBox *>());
            } catch (...) { failure = std::current_exception(); }
            dialog->reject();
        });
        actions->get(opener)->trigger();
        if (failure) std::rethrow_exception(failure);
    }

    void finish()
    {
        require(window.close(), "settings probe window closes");
        player.shutdown();
    }
};

void ui(const QDir &output, const QString &mediaPath)
{
    const auto root = output.filePath("ui");
    const auto capturePath = root + "/saved-captures";
    const auto capture = capturePath + "/sentinel.png";
    writeFile(capture, "owned screenshot sentinel");
    setKeys(SettingsStore(root+"/config"), {{"schemaVersion",1}, {"capture/directory",capturePath}, {"history/enabled",true},
        {"history/resumePolicy",1}, {"tracks/audioLanguages","eng"}, {"tracks/subtitleScale",1.5}, {"playback/speed",2},
        {"window/normalGeometry",QRect(40,80,900,600)}, {"window/maximized",true}, {"window/alwaysOnTop",true},
        {"playlist/detached",true}, {"video/viewScale",2}, {"audio/volume",37},
        {"shortcuts/play.toggle",QStringList{"Ctrl+O"}}, {"shortcuts/play.previous",QStringList{"F12"}},
        {"shortcuts/window.fullscreen",QStringList{"F12"}},
        {"shortcuts/audio.nextTrack",QStringList{"Tab"}}, {"shortcuts/play.stop",QStringList{}}, {"shortcuts/future.command",QStringList{"Ctrl+F12"}}});
    Session s(root);
    require(until([&] { return schema(s.settings) == 2; }), "open application migrates an existing INI after the merge interval");
    require(s.actions->get(PlayerActions::PlayPause)->shortcut() == QKeySequence("Ctrl+O")
        && !s.actions->get(PlayerActions::Open)->shortcuts().contains(QKeySequence("Ctrl+O"))
        && s.actions->get(PlayerActions::Previous)->shortcut() == QKeySequence("F12")
        && s.actions->get(PlayerActions::Fullscreen)->shortcut() == QKeySequence("F11")
        && s.actions->get(PlayerActions::AudioNext)->shortcut() == QKeySequence("J")
        && s.actions->get(PlayerActions::Stop)->shortcuts().isEmpty(),
        "existing custom binding wins a default conflict and fixed keys stay protected");
    auto collision = s.controller.preferences().shortcuts;
    collision.insert("play.toggle", QStringList{"Ctrl+Alt+PgUp"});
    s.actions->applyBindings(collision);
    require(s.actions->get(PlayerActions::PlayPause)->shortcut() == QKeySequence("Ctrl+Alt+PgUp")
        && s.actions->get(PlayerActions::OpacityUp)->shortcuts().isEmpty(),
        "an existing custom shortcut takes precedence over the new opacity default");
    collision.insert("play.toggle", QStringList{"I"});
    const auto ignored = s.actions->applyBindings(collision);
    require(s.actions->get(PlayerActions::PlayPause)->shortcut() == QKeySequence("I")
        && s.actions->get(PlayerActions::MediaInfo)->shortcuts().isEmpty() && ignored.contains("window.mediaInfo")
        && s.actions->get(PlayerActions::QueuePlay)->shortcuts().contains(QKeySequence(Qt::Key_Return)),
        "a conflicting single default stays unbound and queue Enter remains available");
    s.actions->applyBindings(s.controller.preferences().shortcuts);
    require(s.window.isMaximized(), "legacy maximized state is restored");
    s.history.remember(mediaPath, 4, 16);
    s.history.waitForSaved();
    const auto recorded = readFile(s.history.fileName());

    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &) {
        auto *tree = dialog.findChild<QTreeWidget *>("settingsTree");
        auto *playback = tree->topLevelItem(0);
        auto *video = tree->topLevelItem(1);
        require(dialog.page() == SettingsPage::SeekSteps && playback->isExpanded() && !video->isExpanded()
            && tree->currentItem() == playback->child(0) && tree->topLevelItemCount() == 5
            && tree->topLevelItem(4)->data(0, Qt::UserRole).toInt() == int(SettingsPage::InterfaceLanguage),
            "settings first opens the seek page with only the playback category expanded");

        const auto colorAt = [](const QImage &image, QPoint position) {
            const auto scale = image.devicePixelRatio();
            return image.pixelColor(int((position.x() + .5) * scale), int((position.y() + .5) * scale));
        };
        const auto compactSelection = [&](QPalette::ColorRole role) {
            const auto row = tree->visualItemRect(playback->child(0));
            const auto image = tree->viewport()->grab().toImage();
            const auto base = tree->palette().color(QPalette::Base);
            return colorAt(image, {row.left() - 5, row.top() + 6}) == base
                && colorAt(image, {row.left() + 16, row.top() + 6}) == tree->palette().color(role)
                && colorAt(image, {row.right() - 8, row.center().y()}) == base;
        };
        auto *theme = s.window.findChild<Theme::Controller *>();
        const bool previousContrast = theme->highContrast();
        if (previousContrast) theme->apply(false);
        dialog.raise();
        dialog.activateWindow();
        require(QTest::qWaitForWindowFocused(&dialog), "settings dialog has keyboard focus");
        tree->setFocus(Qt::TabFocusReason);
        require(until([&] { return tree->hasFocus(); }), "settings tree receives keyboard focus");
        dialog.grab().save(output.filePath("settings-seek.png"));
        const bool darkSelection = compactSelection(QPalette::Midlight);
        QTest::keyClick(tree, Qt::Key_Down);
        const auto focused = tree->visualItemRect(playback->child(1));
        dialog.grab().save(output.filePath("settings-keyboard.png"));
        const bool movedFocus = tree->currentItem() == playback->child(1) && dialog.page() == SettingsPage::SeekSteps
            && compactSelection(QPalette::Midlight)
            && colorAt(tree->viewport()->grab().toImage(), {focused.left() + 4, focused.center().y()})
                == tree->palette().color(QPalette::Highlight);
        QTest::keyClick(tree, Qt::Key_Up);
        theme->apply(true);
        const bool contrastSelection = compactSelection(QPalette::Highlight);
        if (!previousContrast) theme->apply(false);
        require(darkSelection && contrastSelection, "selection highlights only the label in both color themes");
        require(movedFocus, "keyboard focus can move while the selected page stays highlighted");

        auto *small = dialog.findChild<QSpinBox *>("seekSmallSpin");
        small->setValue(8);
        QTest::keyClick(tree, Qt::Key_Left);
        QTest::keyClick(tree, Qt::Key_Left);
        require(!playback->isExpanded() && dialog.page() == SettingsPage::SeekSteps && small->value() == 8,
            "keyboard collapse retains the active page and its draft");
        QTest::keyClick(tree, Qt::Key_Down);
        QTest::keyClick(tree, Qt::Key_Right);
        QTest::keyClick(tree, Qt::Key_Right);
        require(video->isExpanded() && tree->currentItem() == video->child(0) && dialog.page() == SettingsPage::SeekSteps,
            "arrows expand and move focus without selecting an editor");
        QTest::keyClick(tree, Qt::Key_Return);
        require(dialog.page() == SettingsPage::Framing, "Enter opens the focused leaf");
        dialog.grab().save(output.filePath("settings-tree.png"));
        const auto branch = tree->visualItemRect(video);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, QPoint(branch.left() - tree->indentation() / 2, branch.center().y()));
        require(!video->isExpanded() && dialog.page() == SettingsPage::Framing, "the minus box collapses the branch without losing its editor");
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, QPoint(branch.left() + 20, branch.center().y()));
        require(video->isExpanded() && dialog.page() == SettingsPage::Framing, "the group name expands the branch");
    });
    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &buttons) {
        require(dialog.page() == SettingsPage::Framing && dialog.findChild<QSpinBox *>("seekSmallSpin")->value() == 5,
            "reopening remembers the last page while cancel discards changes");
        auto *rotate = dialog.findChild<QCheckBox *>("autoRotateLandscapeCheck");
        require(rotate && rotate->isVisible() && !rotate->isChecked(), "automatic landscape rotation starts off on the framing page");
        QTest::mouseClick(rotate, Qt::LeftButton, Qt::NoModifier, QPoint(8, rotate->height() / 2));
        require(rotate->isChecked() && !s.player.autoRotateLandscape(), "toggling rotation updates only the draft");
    });
    require(!s.settings.load().autoRotateLandscape && !s.player.autoRotateLandscape(), "cancel leaves automatic rotation unchanged");
    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &buttons) {
        auto *rotate = dialog.findChild<QCheckBox *>("autoRotateLandscapeCheck");
        rotate->setFocus();
        QTest::keyClick(rotate, Qt::Key_Space);
        buttons.button(QDialogButtonBox::Apply)->click();
        require(s.player.autoRotateLandscape() && s.settings.load().autoRotateLandscape, "Apply saves automatic rotation immediately");
        buttons.button(QDialogButtonBox::RestoreDefaults)->click();
        require(!rotate->isChecked() && s.player.autoRotateLandscape(), "a page reset stays in the draft until applied");
        buttons.button(QDialogButtonBox::Apply)->click();
        require(!s.player.autoRotateLandscape() && !s.settings.load().autoRotateLandscape, "reset restores the automatic rotation default");
        dialog.showPage(SettingsPage::Capture);
        buttons.button(QDialogButtonBox::RestoreDefaults)->click();
    });
    require(s.settings.load().captureDirectory == capturePath && s.settings.load().recordHistory, "cancelling a reset leaves disk untouched");
    s.edit([&](QDialog &, QDialogButtonBox &buttons) {
        buttons.button(QDialogButtonBox::RestoreDefaults)->click();
        buttons.button(QDialogButtonBox::Apply)->click();
    });
    const auto captureDefaults = s.settings.load();
    require(captureDefaults.captureDirectory == Preferences::defaults().captureDirectory && captureDefaults.audioLanguages == "eng"
        && captureDefaults.recordHistory && captureDefaults.resumePolicy == 1 && captureDefaults.subtitleScale == 1.5 && captureDefaults.speed == 2
        && captureDefaults.shortcuts.value("play.toggle").toStringList() == QStringList{"Ctrl+O"} && readFile(s.history.fileName()) == recorded,
        "capture page reset affects only the capture directory");

    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &) {
        dialog.showPage(SettingsPage::InterfaceLanguage);
        auto *language = dialog.findChild<QComboBox *>("interfaceLanguageCombo");
        require(language && language->currentData().toInt() == int(UiLanguage::System), "legacy settings follow the system");
        language->setCurrentIndex(language->findData(int(UiLanguage::English)));
    });
    require(s.settings.load().uiLanguage == UiLanguage::System, "cancel discards the language draft");
    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &buttons) {
        dialog.showPage(SettingsPage::InterfaceLanguage);
        auto *language = dialog.findChild<QComboBox *>("interfaceLanguageCombo");
        language->setCurrentIndex(language->findData(int(UiLanguage::English)));
        buttons.button(QDialogButtonBox::Apply)->click();
        require(s.settings.load().uiLanguage == UiLanguage::English && s.settings.load().audioLanguages == "eng"
            && dialog.findChild<QLabel *>("settingsMessage")->text().contains(QStringLiteral("下次启动"))
            && s.actions->get(PlayerActions::Open)->text() == QStringLiteral("打开文件…"),
            "language changes on next launch without changing media preferences");
        buttons.button(QDialogButtonBox::RestoreDefaults)->click();
        buttons.button(QDialogButtonBox::Apply)->click();
        require(s.settings.load().uiLanguage == UiLanguage::System, "reset the language page");
    });
    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &) {
        require(dialog.page() == SettingsPage::Languages, "preferred language command opens its page");
    }, PlayerActions::LanguageSettings);
    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &) {
        require(dialog.page() == SettingsPage::Capture, "capture settings command opens its page");
    }, PlayerActions::CaptureSettings);

    s.edit([&](QDialog &dialog, QDialogButtonBox &buttons) {
        auto live = s.controller.preferences();
        live.recordHistory = true;
        live.audioLanguages = "jpn";
        live.shortcuts["file.open"] = QStringList{"Ctrl+F9"};
        require(s.controller.applyPreferences(live), "change preferences while a dialog is open");
        dialog.findChild<QLineEdit *>("captureDirectoryEdit")->setText(capturePath);
        s.player.setMediaProperty("speed", 1.75);
        buttons.button(QDialogButtonBox::Apply)->click();
    });
    auto merged = s.settings.load();
    require(merged.recordHistory && merged.audioLanguages == "jpn" && merged.captureDirectory == capturePath
        && merged.speed == 1.75 && merged.shortcuts.value("file.open").toStringList() == QStringList{"Ctrl+F9"},
        "apply merges only edited fields into current playback and dialog preferences");

    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &buttons) {
        dialog.showPage(SettingsPage::Shortcuts);
        buttons.button(QDialogButtonBox::RestoreDefaults)->click();
        buttons.button(QDialogButtonBox::Apply)->click();
    });
    const auto keys = s.settings.load();
    merged.shortcuts = {{"future.command",QStringLiteral("Ctrl+F12")}};
    require(keys == merged && s.actions->get(PlayerActions::PlayPause)->shortcut() == QKeySequence(Qt::Key_Space),
        "shortcut page reset affects only known bindings");

    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &buttons) {
        dialog.showPage(SettingsPage::WindowSize);
        auto *policy = dialog.findChild<QComboBox *>("windowSizePolicyCombo");
        auto *scale = dialog.findChild<QComboBox *>("windowVideoScaleCombo");
        require(policy->currentIndex() == int(WindowSizePolicy::LastGeometry) && !scale->isEnabled(),
            "settings default to keeping the window size");
        policy->setCurrentIndex(int(WindowSizePolicy::VideoScale));
        require(scale->isEnabled(), "a video scale can be selected for automatic window sizing");
        scale->setCurrentIndex(2);
        buttons.button(QDialogButtonBox::Apply)->click();
    });
    const auto windowPrefs = s.settings.load();
    require(windowPrefs.sizePolicy == WindowSizePolicy::VideoScale && windowPrefs.lastVideoScale == 1.5
        && s.window.sizePolicy() == windowPrefs.sizePolicy && s.window.lastVideoScale() == windowPrefs.lastVideoScale,
        "applying the opening size in settings updates the live policy and saves the chosen scale");

    s.window.setOpacity(s.window.opacity().withPercent(60));
    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &buttons) {
        dialog.showPage(SettingsPage::RelatedVideos);
        auto *mode = dialog.findChild<QComboBox *>("relatedVideoModeCombo");
        require(mode && mode->isVisible() && mode->count() == 3 && mode->currentIndex() == int(RelatedVideoMode::SimilarNames),
            "the related-video page offers three modes and opens at the default");
        mode->setCurrentIndex(int(RelatedVideoMode::AllVideos));
        buttons.button(QDialogButtonBox::Apply)->click();
    });
    require(s.settings.load().relatedVideoMode == RelatedVideoMode::AllVideos && s.window.relatedVideoMode() == RelatedVideoMode::AllVideos,
        "applying the choice updates video discovery and persists it");

    auto custom = s.controller.preferences();
    require(custom.opacity == WindowOpacity{60, 60}, "applying unrelated preferences retains window opacity");
    custom.shortcuts["play.toggle"] = QStringList{"Ctrl+P"};
    require(s.controller.applyPreferences(custom), "restore a custom binding before global reset");

    auto *video = s.window.findChild<VideoWidget *>();
    video->restoreView(2, {.3, .6});
    const auto resetDraft = [&](QDialog &dialog) {
        require(dialog.windowOpacity() == 1.0, "settings stay opaque");
        QTimer::singleShot(0, &dialog, [&] {
            auto *confirm = dialog.findChild<QMessageBox *>();
            if (!confirm) return;
            for (auto *button : confirm->buttons()) {
                if (confirm->buttonRole(button) == QMessageBox::AcceptRole) { button->click(); return; }
            }
        });
        dialog.findChild<QPushButton *>("resetAllSettingsButton")->click();
        require(s.settings.load().sizePolicy == WindowSizePolicy::VideoScale && s.window.sizePolicy() == WindowSizePolicy::VideoScale,
            "confirming a full reset changes the draft first");
    };
    s.edit([&](QDialog &dialog, QDialogButtonBox &) { resetDraft(dialog); });
    require(s.window.opacity() == WindowOpacity{60, 60} && s.settings.load().opacity == s.window.opacity(),
            "cancelling a full reset preserves both opacity values");
    s.edit([&](QDialog &dialog, QDialogButtonBox &buttons) {
        resetDraft(dialog);
        buttons.button(QDialogButtonBox::Apply)->click();
    });
    const auto reset = s.settings.load();
    require(reset.opacity == WindowOpacity{} && s.window.opacity() == reset.opacity && s.window.windowOpacity() == 1.0,
            "applying a full reset restores both opacity defaults");
    require(reset.speed == 1 && reset.subtitleScale == 1 && reset.volume == 100 && reset.topmostMode == TopmostMode::Off
        && reset.sizePolicy == WindowSizePolicy::LastGeometry && s.window.sizePolicy() == reset.sizePolicy
        && reset.relatedVideoMode == RelatedVideoMode::SimilarNames && s.window.relatedVideoMode() == reset.relatedVideoMode
        && !reset.maximized && !reset.detached && !reset.recordHistory && reset.audioLanguages.isEmpty() && reset.shortcuts == merged.shortcuts
        && s.player.propertyTarget("speed").toDouble() == 1 && video->zoomScale() == 1 && video->viewFocus() == QPointF(.5, .5)
        && !s.window.isMaximized() && !s.window.windowFlags().testFlag(Qt::WindowStaysOnTopHint)
        && s.actions->get(PlayerActions::PlayPause)->shortcut() == QKeySequence(Qt::Key_Space)
        && !s.window.findChild<PlaylistHost *>()->detached(), "confirmed full reset restores preferences and known bindings");
    require(readFile(s.history.fileName()) == recorded && QFile::exists(mediaPath) && QFile::exists(capture), "reset preserves history, media and captures");

    s.controller.saveWindows();
    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &) { dialog.showPage(SettingsPage::History); });
    s.controller.saveWindows();
    require(s.settings.load().settingsPage == SettingsPage::History, "the last page is saved across launches");
    const auto beforeClear = readFile(s.settings.fileName());
    s.edit([&](SettingsDialog &dialog, QDialogButtonBox &) {
        require(dialog.page() == SettingsPage::History, "the history editor reopens at its last page");
        dialog.findChild<QPushButton *>("clearHistoryButton")->click();
    });
    s.history.waitForSaved();
    require(s.history.entries().isEmpty() && readFile(s.settings.fileName()) == beforeClear, "clear history changes only history");

    require(QFile::setPermissions(s.settings.fileName(), QFile::ReadOwner), "make owned settings INI read-only");
    s.edit([&](QDialog &dialog, QDialogButtonBox &buttons) {
        dialog.findChild<QLineEdit *>("captureDirectoryEdit")->setText(capturePath);
        auto *language = dialog.findChild<QComboBox *>("interfaceLanguageCombo");
        language->setCurrentIndex(language->findData(int(UiLanguage::English)));
        buttons.button(QDialogButtonBox::Apply)->click();
        require(s.controller.preferences().uiLanguage == UiLanguage::System
            && language->currentData().toInt() == int(UiLanguage::English), "save failure keeps the language draft only");
        require(dialog.findChild<QLabel *>("settingsMessage")->text().contains(QStringLiteral("保存失败")), "settings dialog reports failed save");
    });
    require(readFile(s.settings.fileName()) == beforeClear && s.window.findChild<CaptureService *>()->directory() == reset.captureDirectory,
        "failed dialog apply preserves the previous file and runtime values");
    require(QFile::setPermissions(s.settings.fileName(), QFile::ReadOwner | QFile::WriteOwner), "restore write access after a failed dialog apply");
    s.player.setMediaProperty("speed", 1.25);
    require(until([&] { return s.settings.load().speed == 1.25; }), "merged save retries on the next change after a failure");
    const auto beforeMenu = readFile(s.settings.fileName());
    require(QFile::setPermissions(s.settings.fileName(), QFile::ReadOwner), "protect saved INI for menu write failure");
    auto *osd = s.window.findChild<QLabel *>("playerOsd");
    osd->hide();
    s.actions->get(PlayerActions::AlwaysOnTop)->trigger();
    require(until([&] { return osd->property("kind").toString() == "storage" && osd->isVisible(); })
        && !s.settings.error().isEmpty(), "read-only file rejects a merged save and shows a warning");
    require(s.window.windowFlags().testFlag(Qt::WindowStaysOnTopHint) && readFile(s.settings.fileName()) == beforeMenu,
        "failed menu save preserves the working preference and previous file");
    require(QFile::setPermissions(s.settings.fileName(), QFile::ReadOwner | QFile::WriteOwner), "restore write access to owned INI");
    s.finish();
    require(s.settings.load().topmostMode == TopmostMode::Always && s.settings.load().speed == 1.25, "normal close retries the interrupted save");
}

void crashWrite(const QDir &output)
{
    Session session(output.absolutePath());
    session.player.setMediaProperty("speed", 1.5);
    SettingsStore reader(output.filePath("config"));
    require(until([&] { return reader.load().speed == 1.5; }), "merged save reaches disk");
    QTest::qWait(850);
    session.player.setMediaProperty("speed", 2.5);
    require(reader.load().speed == 1.5, "second change is still inside the merge window");
    std::fflush(stdout);
    writeFile(output.filePath("checkpoint-ready"), "ready");
    // Leave the event loop at this checkpoint until the parent kills the process.
    QThread::msleep(20000);
    throw std::runtime_error("checkpoint process was expected to be terminated");
}

void crashRead(const QDir &output)
{
    Session session(output.absolutePath());
    require(schema(session.settings) == 2 && session.player.propertyTarget("speed").toDouble() == 1.5,
        "restart restores the last atomic commit after force termination");
    session.finish();
}

}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    SettingsStore::setApplicationIdentity();
    std::setlocale(LC_NUMERIC, "C");
    const auto args = app.arguments();
    if (args.size() != 4) return 2;
    const QDir output(args[3]);
    try {
        if (args[1] == "ui") ui(output, QFileInfo(args[2]).absoluteFilePath());
        else if (args[1] == "crash-write") crashWrite(output);
        else if (args[1] == "crash-read") crashRead(output);
        else return 2;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        return 1;
    }
    std::printf("COMPLETE %s %s\n", qPrintable(args[1]), qgetenv("ZOPANA_PROBE_RUN").constData());
    return 0;
}
