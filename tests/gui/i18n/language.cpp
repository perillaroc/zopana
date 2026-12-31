#include "app/sessioncontroller.h"
#include "app/uilanguage.h"
#include "ui/actions/playeractions.h"
#include "ui/controls/framingpad.h"
#include "ui/dialogs/settingsdialog.h"
#include "ui/playlist/playlisthost.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QSignalSpy>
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
using Id = PlayerActions::Id;
struct Command {
    Id id;
    const char *command, *button, *en, *zh;
};
constexpr Command views[] = {
    {Id::SaveView1, "view.save1", "controlSaveView1", "Save to View 1", "保存到位置 1"},
    {Id::RecallView1, "view.recall1", "controlRecallView1", "Go to View 1", "转到位置 1"},
    {Id::SaveView2, "view.save2", "controlSaveView2", "Save to View 2", "保存到位置 2"},
    {Id::RecallView2, "view.recall2", "controlRecallView2", "Go to View 2", "转到位置 2"}
};
constexpr Command inspection[] = {
    {Id::ActualPixels, "view.actualPixels", "controlActualPixels", "Actual Pixels", "实际像素"},
    {Id::CompareFrames, "view.compareFrames", "controlCompareFrames", "Slide to Compare", "滑动对比"}
};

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

void checkViews(QWidget &controls, VideoWidget &video, PlayerActions &actions, const auto &text, const auto &grab)
{
    auto *pad = controls.findChild<FramingPad *>("controlPanPad");
    auto *tabs = controls.findChild<QTabWidget *>("controlTabs");
    require(pad && pad->isVisible() && tabs->tabText(1) == text("Picture", "画面")
        && pad->accessibleName() == text("Picture navigator", "画面导航图")
        && pad->accessibleDescription().contains(text("arrow keys", "方向键")),
        "the translated picture navigator is immediately available");
    const auto work = controls.screen()->availableGeometry();
    const auto checkButtons = [&](bool filled) {
        QApplication::processEvents();
        for (int i : {0, 1}) {
            const auto &save = views[i * 2];
            const auto &recall = views[i * 2 + 1];
            auto *add = controls.findChild<QToolButton *>(save.button);
            auto *card = controls.findChild<QToolButton *>(recall.button);
            auto *more = controls.findChild<QToolButton *>(QStringLiteral("controlViewOptions%1").arg(i + 1));
            require(add && card && more && add->defaultAction() == actions.get(save.id)
                && card->defaultAction() == actions.get(recall.id)
                && add->text() == text("+ Save current view", "＋ 保存当前位置")
                && add->accessibleName() == text(save.en, save.zh)
                && !add->accessibleDescription().isEmpty() && add->isVisible() == (!filled && i == 0)
                && card->isVisible() == filled && more->isVisible() == filled, "view cards share actions and hide unused controls");
            if (!filled) continue;
            const auto side = i ? text("Right", "右侧") : text("Left", "左侧");
            require(card->accessibleName().startsWith(text(recall.en, recall.zh)) && card->accessibleName().contains(side)
                && card->accessibleName().contains(i ? "8.00×" : "2.00×") && !card->accessibleDescription().isEmpty()
                && more->accessibleName() == text("Options for view %1", "位置 %1 的更多操作").arg(i + 1)
                && more->menu() && more->menu()->actions().size() == 2
                && more->menu()->actions().first()->text() == text("Replace with current view", "用当前位置替换")
                && more->menu()->actions().last()->text() == text("Remove view", "移除位置"),
                "card locations, zoom levels and menu choices use the active language");
        }
        for (auto *button : controls.findChildren<QToolButton *>()) {
            if (!button->isVisible()) continue;
            const QRect rect(button->mapTo(&controls, QPoint()), button->size());
            if (!controls.rect().contains(rect) || button->width() < button->minimumSizeHint().width()
                || button->height() < button->minimumSizeHint().height()
                || (button->toolButtonStyle() == Qt::ToolButtonTextOnly &&
                    button->width() < button->fontMetrics().horizontalAdvance(button->text()))) {
                std::fprintf(stderr, "Clipped control: %s %dx%d, minimum %dx%d\n", qPrintable(button->objectName()),
                    button->width(), button->height(), button->minimumSizeHint().width(), button->minimumSizeHint().height());
                throw std::runtime_error("F7 button clipped");
            }
        }
        require(work.contains(controls.frameGeometry()), "all F7 controls and window borders are inside the work area");
    };
    checkButtons(false);
    controls.move(work.bottomRight() - QPoint(controls.frameGeometry().width(), controls.frameGeometry().height()));
    pad->setFocus(Qt::TabFocusReason);
    require(QTest::qWaitFor([&] { return pad->hasFocus() && !pad->preview().isNull()
            && work.contains(controls.frameGeometry()); }), "the focused map fits near the work area corner");
    QSignalSpy seeks(actions.get(Id::ForwardSmall), &QAction::triggered);
    const auto focus = video.viewFocus();
    QTest::keyClick(pad, Qt::Key_Right);
    require(pad->hasFocus() && video.viewFocus().x() > focus.x() && seeks.isEmpty(),
            "arrow input moves the observation area and keeps keyboard focus");
    const auto press = [&](const auto &view) {
        auto *button = controls.findChild<QToolButton *>(view.button);
        button->setFocus();
        QSignalSpy fired(actions.get(view.id), &QAction::triggered);
        QTest::keyClick(button, Qt::Key_Space);
        auto *target = view.id == Id::SaveView1 ? controls.findChild<QToolButton *>(views[1].button)
            : view.id == Id::SaveView2 ? controls.findChild<QToolButton *>(views[3].button) : button;
        require(target->hasFocus() && fired.count() == 1, "one keyboard action with focus kept on the resulting control");
    };
    video.restoreView(2, {.3, .5});
    press(views[0]);
    video.restoreView(8, {.7, .5});
    press(views[2]);
    press(views[1]);
    require(video.zoomScale() == 2, "restore the first view from the keyboard");
    press(views[3]);
    require(video.zoomScale() == 8, "restore the second view from the keyboard");
    checkButtons(true);
    grab(controls, "navigation");
    auto *pin = controls.findChild<QToolButton *>("controlPinReferenceFrame");
    auto *current = controls.findChild<QToolButton *>("controlCurrentFrame");
    auto *compare = controls.findChild<QToolButton *>("controlCompareFrames");
    auto *reference = controls.findChild<QToolButton *>("controlToggleReferenceFrame");
    auto *stamp = controls.findChild<QLabel *>("controlPinnedTime");
    auto *thumbnail = controls.findChild<QLabel *>("controlPinnedThumbnail");
    require(pin && current && compare && reference && stamp && thumbnail && pin->isVisible()
        && pin->text() == text("Pin current frame", "固定当前帧") && !compare->isVisible() && !current->isVisible()
        && !reference->isVisible() && !stamp->isVisible() && thumbnail->pixmap().isNull(),
        "the empty state only offers pinning and stepping");
    press(inspection[0]);
    require(video.framing().picture.size() == video.framing().displaySize, "F7 shows native detail");
    pin->click();
    require(QTest::qWaitFor([&] { return current->isVisible() && current->isChecked() && compare->isEnabled()
        && work.contains(controls.frameGeometry()) && stamp->text() == "00:00:01.000" && !thumbnail->pixmap().isNull(); })
        && pin->text() == text("Replace", "替换") && current->text() == text("Current", "当前帧")
        && reference->text() == text("Reference", "参考帧") && compare->text() == text("Slide to compare", "滑动对比"),
        "pin expands the translated display modes and time inside the work area");
    checkButtons(true);
    for (const auto &command : inspection) {
        auto *action = actions.get(command.id);
        auto *button = controls.findChild<QToolButton *>(command.button);
        require(button && button->isVisible() && button->defaultAction() == action && !button->icon().isNull()
            && button->accessibleName() == (button == compare ? compare->text() : text(command.en, command.zh))
            && !button->accessibleDescription().isEmpty() && button->accessibleDescription() == action->toolTip(),
            "inspection buttons have the translated command, icon and tooltip");
    }
    actions.get(Id::FrameForward)->trigger();
    require(QTest::qWaitFor([&] { return actions.get(Id::CompareFrames)->isEnabled()
        && !pad->preview().isNull(); }), "the next paused frame and navigation image are ready");
    QSet<QWidget *> visited;
    for (int i = 0; i < 50; ++i) {
        auto *focus = QApplication::focusWidget();
        if (!focus || focus->window() != &controls) throw std::runtime_error("Tab left the control window");
        if (visited.contains(focus)) break;
        std::printf("Tab reached %s\n", qPrintable(focus->objectName()));
        visited.insert(focus);
        QTest::keyClick(focus, Qt::Key_Tab);
    }
    require(visited.contains(pad) && visited.contains(pin) && visited.contains(current) && visited.contains(reference)
        && visited.contains(controls.findChild<QToolButton *>("controlClearReferenceFrame")),
        "Tab reaches the navigator, pinned frame controls and each display mode");
    for (const auto *name : {"controlRecallView1", "controlViewOptions1", "controlRecallView2", "controlViewOptions2"})
        require(visited.contains(controls.findChild<QToolButton *>(name)), "each card and its menu are reachable by Tab");
    for (const auto &command : inspection)
        require(visited.contains(controls.findChild<QToolButton *>(command.button)), "inspection is reachable by Tab");
    const auto currentImage = pad->preview().cacheKey();
    press(inspection[1]);
    auto *divider = video.window()->findChild<QWidget *>("comparisonDivider");
    auto *notice = video.window()->findChild<QLabel *>("referenceFrameNotice");
    require(divider && divider->isVisible() && divider->accessibleName() == text("Comparison divider", "对比分隔线")
        && divider->accessibleDescription().contains(text("arrow keys", "左右方向键"))
        && notice && notice->isVisible() && notice->text().contains(text("Left · Reference", "左侧 · 参考帧"))
        && notice->text().contains(text("Right · Current", "右侧 · 当前帧"))
        && notice->text().contains("00:00:01.000") && notice->text().contains("00:00:01.040")
        && video.geometry().contains(notice->geometry()) && !pad->preview().isNull() && pad->preview().cacheKey() == currentImage,
        "translated divider instructions and frame times fit over the video");
    grab(controls, "inspection");
    grab(*video.window(), "comparison");
    actions.get(Id::ClearReferenceFrame)->trigger();
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_F7);
    require(QTest::qWaitFor([&] { return !controls.isVisible() && video.hasFocus(); }), "F7 restores video focus after map use");
}

void exercise(MainWindow &window, Player &player, const QDir &output, const QString &media, bool english, bool change)
{
    auto ui = window.sessionUi();
    const auto text = [english](const char *en, const char *zh) { return QString::fromUtf8(english ? en : zh); };
    auto *select = ui.actions.get(Id::ZoomToSelection);
    auto *undo = ui.actions.get(Id::UndoSelection);
    require(select->objectName() == "view.zoomToSelection" && undo->objectName() == "view.undoSelection"
        && select->text() == text("Zoom to Selection", "框选放大") && undo->text() == text("Undo Selection Zoom", "撤销框选"),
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
    auto *picture = menu->findChild<QMenu *>("pictureMenu");
    require(picture && picture->title() == text("Picture", "画面"), "translated Picture menu");
    auto *reference = picture->findChild<QMenu *>("referenceFrameMenu");
    require(reference && reference->title() == text("Reference Frame", "参考帧"), "translated Reference Frame menu");
    for (const auto &command : inspection) {
        auto *action = ui.actions.get(command.id);
        auto *parent = command.id == Id::ActualPixels ? picture : reference;
        require(parent->actions().contains(action) && action->objectName() == command.command
            && action->text() == text(command.en, command.zh) && action->shortcuts().isEmpty()
            && action->statusTip().contains(command.id == Id::ActualPixels
                ? text("screen pixel", "屏幕物理像素") : text("divider", "分隔线")),
            "translated inspection action in its picture submenu with a stable ID and no default key");
    }
    for (const auto &view : views) {
        auto *action = ui.actions.get(view.id);
        require(picture->actions().contains(action) && action->objectName() == view.command
            && action->text() == text(view.en, view.zh) && action->shortcuts().isEmpty(),
            "the Picture menu has the translated, unbound view command with its stable ID");
    }
    menu->close();
    focus();
    pressDialog(ui.video, Qt::Key_F1, [&](QDialog &help) {
        auto *table = help.findChild<QTableWidget *>("shortcutsTable");
        require(table && table->item(Id::Open, 0)->text() == text("Open File…", "打开文件…")
                && table->item(Id::Open, 2)->text() == text("Window", "窗口"), "shortcut help and scope");
        auto *hint = help.findChild<QLabel *>("shortcutsExplanation");
        require(hint && hint->text().contains(text("Saved views", "常看位置"))
            && hint->text().contains(text("drag the box", "拖动白框"))
            && hint->text().contains(text("Preview full frame", "预览全图"))
            && hint->text().contains(text("Actual Pixels", "实际像素"))
            && hint->text().contains(text("Slide to Compare", "滑动对比"))
            && hint->height() >= hint->heightForWidth(hint->width())
            && help.screen()->availableGeometry().contains(help.frameGeometry()),
            "F1 fits and explains both saved views and map navigation");
        for (const auto id : {Id::ZoomToSelection, Id::UndoSelection, Id::SaveView1, Id::RecallView1,
                              Id::SaveView2, Id::RecallView2, Id::ActualPixels, Id::CompareFrames}) {
            require(table->item(id, 0)->text() == ui.actions.get(id)->text()
                && table->item(id, 1)->text() == text("Unassigned", "未分配")
                && table->item(id, 2)->text() == text("Video Area", "观看")
                && table->item(id, 3)->text() == text("No", "否"), "viewing shortcuts start unassigned without repeat");
        }
        grab(help, "shortcuts");
        table->scrollToItem(table->item(Id::CompareFrames, 0));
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
        && choose->isVisible() && !back->isVisible() && hold->isVisible()
        && choose->geometry().bottom() < hold->geometry().top()
        && choose->text() == text("Zoom to area", "框选放大")
        && hold->text() == text("Preview full frame", "预览全图") && hold->accessibleName() == hold->text()
        && hold->accessibleDescription().contains(text("hold", "按住"))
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
    require(QTest::qWaitFor([&] { return player.paused() && toggle->text() == text("Play", "播放")
        && player.canSeek() && !player.seekInProgress() && ui.actions.get(Id::PinReferenceFrame)->isEnabled();
    }), "paused playback is seekable and the first video frame is ready");
    player.seek(1);
    require(QTest::qWaitFor([&] {
        return !player.seekInProgress() && player.position() == 1 && ui.actions.get(Id::PinReferenceFrame)->isEnabled();
    }), "known first frame for the translated comparison");
    focus();
    QTest::keyClick(&ui.video, Qt::Key_F7);
    require(QTest::qWaitFor([&] { return controls->isActiveWindow() && ui.actions.get(Id::SaveView1)->isEnabled(); }),
            "paused control window is ready to save a view");
    checkViews(*controls, ui.video, ui.actions, text, grab);
    require(player.paused(), "keyboard navigation and view commands leave playback paused");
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
            if (i == int(SettingsPage::Shortcuts)) {
                auto *table = settings->findChild<QTableWidget *>("shortcutTable");
                require(table && table->rowCount() == Id::Count, "all shortcuts are listed in settings");
                const auto checkRow = [&](const Command &view) {
                    const auto *item = table->item(view.id, 1);
                    require(item->data(Qt::UserRole) == view.command && item->text() == text(view.en, view.zh)
                        && table->item(view.id, 0)->text() == text("Picture", "画面")
                        && table->item(view.id, 2)->text().isEmpty(), "matching Picture command and empty binding");
                };
                for (const auto &view : views) checkRow(view);
                for (const auto &command : inspection) checkRow(command);
                table->scrollToItem(table->item(Id::CompareFrames, 0));
                grab(dialog, "bindings");
                auto *filter = settings->findChild<QLineEdit *>("shortcutFilter");
                const auto search = [&](const QString &term, const QSet<QString> &expected) {
                    filter->setText(term);
                    QSet<QString> found;
                    for (int row = 0; row < table->rowCount(); ++row)
                        found.insert(table->item(row, 1)->data(Qt::UserRole).toString());
                    require(found == expected, "the Picture panel label finds its exact shortcut commands");
                };
                search(text("Saved views", "常看位置"), {"view.save1", "view.save2", "view.recall1", "view.recall2"});
                search(text("Preview full frame", "预览全图"), {"view.holdFullView"});
                search(text("Frame comparison", "逐帧对比"), {"view.pinReferenceFrame", "view.clearReferenceFrame",
                    "view.toggleReferenceFrame", "view.compareFrames"});
                filter->clear();
            }
            if (i == int(SettingsPage::Framing)) {
                auto *rotate = settings->findChild<QCheckBox *>("autoRotateLandscapeCheck");
                require(rotate && rotate->isVisible() && rotate->width() >= rotate->minimumSizeHint().width()
                    && rotate->text() == text("Automatically rotate landscape videos 90° clockwise", "自动将横向视频顺时针旋转 90°"),
                    "automatic rotation fits the translated framing settings page");
                grab(dialog, "framing-settings");
            }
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
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    QApplication app(argc, argv);
    SettingsStore::setApplicationIdentity();
    const auto args = app.arguments();
    if (args.size() != 7) return 2;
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
        const auto dpr = window.devicePixelRatioF();
        std::printf("Window DPR %.3f, language %s\n", dpr, qPrintable(args[4]));
        require(qAbs(100 * dpr - args[6].toInt()) < .01, "actual window scale matches the requested test scale");
        exercise(window, player, output, args[1], english, args[5] == "switch");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL %s\n", error.what());
        status = 1;
    }
    window.close();
    player.shutdown();
    if (status == 0) std::puts("COMPLETE language checks");
    return status;
}
