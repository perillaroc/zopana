#include "app/sessioncontroller.h"
#include "app/uilanguage.h"
#include "ui/actions/playeractions.h"
#include "ui/dialogs/settingsdialog.h"
#include "ui/playlist/playlisthost.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QStyleOptionToolButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <cstdio>
#include <exception>
#include <stdexcept>

namespace {
void require(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
    std::printf("PASS %s\n", message);
}

void pressDialog(VideoWidget &video, Qt::Key key, auto inspect)
{
    bool opened = false;
    std::exception_ptr failure;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        opened = true;
        try { inspect(*dialog); } catch (...) { failure = std::current_exception(); }
        if (dialog->isVisible()) dialog->reject();
    });
    timer.start(160);
    QTest::keyClick(&video, key);
    if (failure) std::rethrow_exception(failure);
    require(opened, "dialog opened via keyboard");
}

void exercise(MainWindow &window, Player &player, const QDir &output, const QString &media, bool english, bool change)
{
    using Id = PlayerActions::Id;
    auto ui = window.sessionUi();
    const auto text = [english](const char *en, const char *zh) { return QString::fromUtf8(english ? en : zh); };
    auto *select = ui.actions.get(Id::ZoomToSelection);
    auto *undo = ui.actions.get(Id::UndoSelection);
    require(select->objectName() == "view.zoomToSelection" && undo->objectName() == "view.undoSelection"
        && select->text() == text("Zoom to Selection", "框选放大") && undo->text() == text("Undo Selection Zoom", "撤销取景"),
        "language changes keep stable selection IDs and translate both actions");
    const auto grab = [&](QWidget &widget, const QString &name) {
        require(widget.grab().save(output.filePath(name + ".png")), "saved screenshot");
    };
    const auto focus = [&] {
        window.raise();
        window.activateWindow();
        ui.video.setFocus();
        // After a modal dialog closes, widget focus can precede native window
        // focus. Qt dispatches window shortcuts only after both have returned.
        require(QTest::qWaitFor([&] {
            return window.isActiveWindow() && ui.video.hasFocus()
                && QApplication::focusWindow() == window.windowHandle();
        }), "main window and video have focus");
    };
    focus();
    require(QTest::qWaitFor([&] { return ui.video.rendererReady(); }), "video renderer ready");
    auto *open = window.findChild<QToolButton *>("emptyOpenButton");
    require(open && open->isVisible() && open->accessibleName() == text("Open File…", "打开文件…"), "empty state");
    grab(window, "main");
    const auto size = window.size();
    window.resize(window.minimumSize());
    QTest::qWait(60);
    auto *bar = window.findChild<QWidget *>("playerTopBar");
    for (auto *button : bar->findChildren<QToolButton *>())
        if (button->isVisible()) require(bar->rect().contains(button->geometry()), "toolbar button fits");
    window.resize(size);
    QTest::qWait(60);
    auto *menu = window.findChild<QMenu *>("playerMenu");
    QContextMenuEvent context(QContextMenuEvent::Keyboard, ui.video.rect().center());
    QApplication::sendEvent(&ui.video, &context);
    require(menu && menu->isVisible() && menu->findChild<QMenu *>("playMenu")->title() == text("Playback", "播放"),
            "video context menu");
    grab(*menu, "menu");
    menu->close();
    focus();
    pressDialog(ui.video, Qt::Key_F1, [&](QDialog &help) {
        auto *table = help.findChild<QTableWidget *>("shortcutsTable");
        require(table && table->item(Id::Open, 0)->text() == text("Open File…", "打开文件…")
                && table->item(Id::Open, 2)->text() == text("Window", "窗口"), "shortcut help and scope");
        for (const auto id : {Id::ZoomToSelection, Id::UndoSelection}) {
            require(table->item(id, 0)->text() == ui.actions.get(id)->text()
                && table->item(id, 1)->text() == text("Unassigned", "未分配")
                && table->item(id, 2)->text() == text("Video Area", "观看"), "framing shortcuts start unassigned");
        }
        grab(help, "shortcuts");
        table->scrollToItem(table->item(Id::UndoSelection, 0));
        grab(help, "framing-shortcuts");
    });
    focus();
    QTest::keyClick(&ui.video, Qt::Key_F7);
    auto *controls = window.findChild<QWidget *>("controlWindow");
    require(controls && controls->isVisible() && controls->windowTitle() == text("Control Window", "控制窗口"),
            "control window");
    for (const char *name : {"controlBackSmall", "controlForwardSmall"}) {
        auto *button = controls->findChild<QToolButton *>(name);
        require(button && button->isVisible(), "seek button visible");
        QStyleOptionToolButton option;
        option.initFrom(button);
        option.features = QStyleOptionToolButton::MenuButtonPopup | QStyleOptionToolButton::HasMenu;
        const auto arrow = button->style()->subControlRect(QStyle::CC_ToolButton, &option,
                                                          QStyle::SC_ToolButtonMenu, button);
        const int textWidth = button->fontMetrics().horizontalAdvance(button->text());
        require(arrow.isValid() && arrow.left() >= textWidth + 2 * 5, "seek label fits before the menu arrow");
    }
    grab(*controls, "controls");
    controls->findChild<QTabWidget *>("controlTabs")->setCurrentIndex(1);
    auto *choose = controls->findChild<QToolButton *>("controlZoomToSelection");
    auto *back = controls->findChild<QToolButton *>("controlUndoSelection");
    auto *hold = controls->findChild<QToolButton *>("controlFullView");
    require(choose && back && hold && choose->defaultAction() == select && back->defaultAction() == undo
        && choose->accessibleName() == select->text() && back->accessibleName() == undo->text()
        && choose->isVisible() && back->isVisible() && hold->isVisible()
        && choose->geometry().right() < back->geometry().left() && back->geometry().right() < hold->geometry().left()
        && hold->width() >= hold->fontMetrics().horizontalAdvance(hold->text()), "F7 framing tools fit and have translated names");
    grab(*controls, "framing");
    controls->close();
    ui.host.setDetached(true);
    ui.host.setVisible(true);
    require(ui.host.window()->windowTitle() == text("Playlist · 0 items", "播放列表 · 0 项"), "empty detached playlist");
    grab(*ui.host.window(), "playlist");
    ui.host.setVisible(false);
    ui.host.setDetached(false);
    focus();
    player.setVolume(0);
    player.openFile(media);
    auto *toggle = ui.actions.get(Id::PlayPause);
    require(QTest::qWaitFor([&] { return player.state() == Player::State::Loaded &&
        toggle->text() == text("Pause", "暂停"); }), "playing action");
    player.setPaused(true);
    require(QTest::qWaitFor([&] { return player.paused() && toggle->text() == text("Play", "播放"); }), "paused action");
    player.openFile(output.filePath("missing.mp4"));
    auto *osd = window.findChild<QLabel *>("playerOsd");
    require(QTest::qWaitFor([&] { return osd->isVisible() && osd->text().startsWith(text("Could not open file:", "无法打开文件：")); }),
            "translated playback error");
    focus();
    pressDialog(ui.video, Qt::Key_F5, [&](QDialog &dialog) {
        auto *settings = qobject_cast<SettingsDialog *>(&dialog);
        require(settings && settings->windowTitle() == text("Settings", "设置"), "settings language");
        auto *buttons = settings->findChild<QDialogButtonBox *>();
        require(buttons->button(QDialogButtonBox::Cancel)->text() == text("Cancel", "取消"), "cancel label");
        auto *tree = settings->findChild<QTreeWidget *>("settingsTree");
        tree->expandAll();
        for (int i = 0; i < int(SettingsPage::Count); ++i) {
            settings->showPage(SettingsPage(i));
            QApplication::processEvents();
            if (i == int(SettingsPage::Shortcuts)) grab(dialog, "bindings");
            auto *item = tree->currentItem();
            const auto width = tree->visualItemRect(item).width();
            require(width >= tree->fontMetrics().horizontalAdvance(item->text(0)) + 20, "settings tree label fits");
            for (auto *button : settings->findChildren<QPushButton *>()) {
                if (button->isVisible() && button->width() < button->minimumSizeHint().width())
                    throw std::runtime_error("settings button clipped");
            }
        }
        auto *combo = settings->findChild<QComboBox *>("interfaceLanguageCombo");
        require(combo && combo->currentText() == text("English", "简体中文"), "persisted interface language");
        grab(dialog, "language");
        if (change) {
            combo->setCurrentIndex(combo->findData(int(english ? UiLanguage::SimplifiedChinese : UiLanguage::English)));
            buttons->button(QDialogButtonBox::Ok)->click();
            require(!dialog.isVisible(), "OK saves the next language");
        }
    });
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    SettingsStore::setApplicationIdentity();
    const auto args = app.arguments();
    if (args.size() != 6) return 2;
    const QDir output(args[2]);
    if (!output.mkpath(".")) return 2;
    SettingsStore settings(args[3] + "/config");
    const auto preferences = settings.load();
    UiTranslations translations(preferences.uiLanguage);
    const bool english = args[4] == "en";
    if (translations.active() != (english ? UiLanguage::English : UiLanguage::SimplifiedChinese)) return 2;
    HistoryStore history(args[3] + "/data");
    Player player;
    if (!player.initialize()) return 2;
    MainWindow window(player);
    SessionController session(player, window, settings, history, preferences, translations.active());
    window.show();
    int status = 0;
    try {
        exercise(window, player, output, args[1], english, args[5] == "switch");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        status = 1;
    }
    window.close();
    player.shutdown();
    return status;
}
