#include "playeractions.h"
#include "playermenu.h"
#include "settings/preferences.h"
#include "ui/theme.h"
#include "video/videowidget.h"

#include <QCoreApplication>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QScopedValueRollback>
#include <QSet>
#include <QToolButton>
#include <QWidget>
#include <algorithm>

namespace {
struct Definition { const char *id; const char *text; const char *icon; };
constexpr Definition definitions[] = {
    {"file.open", QT_TRANSLATE_NOOP("PlayerActions", "Open File…"), "folder-open"},
    {"file.retry", QT_TRANSLATE_NOOP("PlayerActions", "Retry Current File"), "refresh-cw"},
    {"play.toggle", QT_TRANSLATE_NOOP("PlayerActions", "Play"), "play"},
    {"view.reset", QT_TRANSLATE_NOOP("PlayerActions", "Fit to Window"), "scan"},
    {"window.fullscreen", QT_TRANSLATE_NOOP("PlayerActions", "Full Screen"), "maximize"},
    {"window.escape", QT_TRANSLATE_NOOP("PlayerActions", "Go Back or Pause and Minimize"), ""},
    {"view.mode.feature", QT_TRANSLATE_NOOP("PlayerActions", "Zoom and Pan"), "move"},
    {"view.mode.standard", QT_TRANSLATE_NOOP("PlayerActions", "Normal Playback"), "mouse-pointer-2"},
    {"app.quit", QT_TRANSLATE_NOOP("PlayerActions", "Quit"), ""},
    {"window.about", QT_TRANSLATE_NOOP("PlayerActions", "About zopana"), "info"},
    {"play.stop", QT_TRANSLATE_NOOP("PlayerActions", "Stop"), "square"},
    {"seek.backSmall", QT_TRANSLATE_NOOP("PlayerActions", "Seek Back"), "skip-back"},
    {"seek.forwardSmall", QT_TRANSLATE_NOOP("PlayerActions", "Seek Forward"), "skip-forward"},
    {"seek.backMedium", QT_TRANSLATE_NOOP("PlayerActions", "Seek Back"), ""},
    {"seek.forwardMedium", QT_TRANSLATE_NOOP("PlayerActions", "Seek Forward"), ""},
    {"seek.backLarge", QT_TRANSLATE_NOOP("PlayerActions", "Seek Back"), "chevrons-left"},
    {"seek.forwardLarge", QT_TRANSLATE_NOOP("PlayerActions", "Seek Forward"), "chevrons-right"},
    {"seek.start", QT_TRANSLATE_NOOP("PlayerActions", "Jump to Start"), ""},
    {"seek.end", QT_TRANSLATE_NOOP("PlayerActions", "Jump to Last Frame"), ""},
    {"seek.goto", QT_TRANSLATE_NOOP("PlayerActions", "Go to Time…"), ""},
    {"audio.volumeUp", QT_TRANSLATE_NOOP("PlayerActions", "Volume Up"), ""},
    {"audio.volumeDown", QT_TRANSLATE_NOOP("PlayerActions", "Volume Down"), ""},
    {"audio.mute", QT_TRANSLATE_NOOP("PlayerActions", "Mute"), "volume-2"},
    {"view.inputMode", QT_TRANSLATE_NOOP("PlayerActions", "Switch Mouse Mode"), ""},
    {"view.zoomIn", QT_TRANSLATE_NOOP("PlayerActions", "Zoom In"), "zoom-in"},
    {"view.zoomOut", QT_TRANSLATE_NOOP("PlayerActions", "Zoom Out"), "zoom-out"},
    {"window.shortcuts", QT_TRANSLATE_NOOP("PlayerActions", "Keyboard Shortcuts"), "keyboard"},
    {"file.add", QT_TRANSLATE_NOOP("PlayerActions", "Add Files…"), "list-plus"},
    {"file.addFolder", QT_TRANSLATE_NOOP("PlayerActions", "Add Folder…"), "folder-plus"},
    {"file.cancelScan", QT_TRANSLATE_NOOP("PlayerActions", "Cancel Scan"), ""},
    {"play.previous", QT_TRANSLATE_NOOP("PlayerActions", "Previous Item"), "skip-back"},
    {"play.next", QT_TRANSLATE_NOOP("PlayerActions", "Next Item"), "skip-forward"},
    {"window.playlist", QT_TRANSLATE_NOOP("PlayerActions", "Show Playlist"), "list-video"},
    {"window.playlistMode", QT_TRANSLATE_NOOP("PlayerActions", "Detach Playlist"), "panel-right-close"},
    {"window.closePlaylist", QT_TRANSLATE_NOOP("PlayerActions", "Hide Playlist"), ""},
    {"queue.playSelected", QT_TRANSLATE_NOOP("PlayerActions", "Play Selected"), "play"},
    {"queue.removeSelected", QT_TRANSLATE_NOOP("PlayerActions", "Remove Selected"), ""},
    {"queue.moveUp", QT_TRANSLATE_NOOP("PlayerActions", "Move Up"), ""},
    {"queue.moveDown", QT_TRANSLATE_NOOP("PlayerActions", "Move Down"), ""},
    {"queue.clear", QT_TRANSLATE_NOOP("PlayerActions", "Clear Playlist"), ""},
    {"queue.order.sequential", QT_TRANSLATE_NOOP("PlayerActions", "Repeat Off"), ""},
    {"queue.order.single", QT_TRANSLATE_NOOP("PlayerActions", "Repeat One"), ""},
    {"queue.order.list", QT_TRANSLATE_NOOP("PlayerActions", "Repeat All"), ""},
    {"queue.order.random", QT_TRANSLATE_NOOP("PlayerActions", "Legacy Shuffle (Repeat All and Shuffle)"), ""},
    {"queue.repeat.cycle", QT_TRANSLATE_NOOP("PlayerActions", "Cycle Repeat Mode"), "repeat"},
    {"queue.shuffle.toggle", QT_TRANSLATE_NOOP("PlayerActions", "Shuffle"), ""},
    {"audio.nextTrack", QT_TRANSLATE_NOOP("PlayerActions", "Next Audio Track"), ""},
    {"audio.delayLess", QT_TRANSLATE_NOOP("PlayerActions", "Advance Audio by 0.1 s"), ""},
    {"audio.delayMore", QT_TRANSLATE_NOOP("PlayerActions", "Delay Audio by 0.1 s"), ""},
    {"audio.delayReset", QT_TRANSLATE_NOOP("PlayerActions", "Reset Audio Delay"), ""},
    {"sub.load", QT_TRANSLATE_NOOP("PlayerActions", "Load External Subtitles…"), "captions"},
    {"sub.toggle", QT_TRANSLATE_NOOP("PlayerActions", "Show Subtitles"), ""},
    {"sub.nextTrack", QT_TRANSLATE_NOOP("PlayerActions", "Next Subtitle Track"), ""},
    {"sub.delayLess", QT_TRANSLATE_NOOP("PlayerActions", "Advance Subtitles by 0.1 s"), ""},
    {"sub.delayMore", QT_TRANSLATE_NOOP("PlayerActions", "Delay Subtitles by 0.1 s"), ""},
    {"sub.delayReset", QT_TRANSLATE_NOOP("PlayerActions", "Reset Subtitle Delay"), ""},
    {"sub.scaleUp", QT_TRANSLATE_NOOP("PlayerActions", "Increase Subtitle Scale by 0.1"), ""},
    {"sub.scaleDown", QT_TRANSLATE_NOOP("PlayerActions", "Decrease Subtitle Scale by 0.1"), ""},
    {"sub.scaleReset", QT_TRANSLATE_NOOP("PlayerActions", "Reset Subtitle Scale to 1.0"), ""},
    {"rate.decrease", QT_TRANSLATE_NOOP("PlayerActions", "Decrease Speed by 0.25×"), "minus"},
    {"rate.increase", QT_TRANSLATE_NOOP("PlayerActions", "Increase Speed by 0.25×"), "plus"},
    {"rate.reset", "1.0×", ""},
    {"rate.preset.050", "0.5×", ""},
    {"rate.preset.075", "0.75×", ""},
    {"rate.preset.125", "1.25×", ""},
    {"rate.preset.150", "1.5×", ""},
    {"rate.preset.200", "2.0×", ""},
    {"rate.preset.300", "3.0×", ""},
    {"audio.pitchCorrection", QT_TRANSLATE_NOOP("PlayerActions", "Preserve Pitch"), ""},
    {"frame.forward", QT_TRANSLATE_NOOP("PlayerActions", "Pause and Step Forward"), "step-forward"},
    {"frame.backward", QT_TRANSLATE_NOOP("PlayerActions", "Step Back One Frame"), "step-back"},
    {"loop.setA", QT_TRANSLATE_NOOP("PlayerActions", "Set Point A"), ""},
    {"loop.setB", QT_TRANSLATE_NOOP("PlayerActions", "Set Point B"), ""},
    {"loop.clear", QT_TRANSLATE_NOOP("PlayerActions", "Clear A–B Loop"), "x"},
    {"capture.source", QT_TRANSLATE_NOOP("PlayerActions", "Full Frame Screenshot"), "camera"},
    {"capture.viewport", QT_TRANSLATE_NOOP("PlayerActions", "Current View Screenshot"), "camera"},
    {"capture.openFolder", QT_TRANSLATE_NOOP("PlayerActions", "Open Screenshot Folder"), "folder-open"},
    {"window.mediaInfo", QT_TRANSLATE_NOOP("PlayerActions", "Media Information"), "info"},
    {"file.location", QT_TRANSLATE_NOOP("PlayerActions", "Open File Location"), "folder-open"},
    {"window.alwaysOnTop", QT_TRANSLATE_NOOP("PlayerActions", "Always on Top"), "pin"},
    {"window.settings", QT_TRANSLATE_NOOP("PlayerActions", "Settings…"), "sliders-horizontal"},
    {"file.clearHistory", QT_TRANSLATE_NOOP("PlayerActions", "Clear Recent Files and Positions"), ""},
    {"play.skip.toggle", QT_TRANSLATE_NOOP("PlayerActions", "Enable Intro and Outro Skipping"), ""},
    {"play.skip.intro", QT_TRANSLATE_NOOP("PlayerActions", "Skip Intro"), ""},
    {"play.skip.outro", QT_TRANSLATE_NOOP("PlayerActions", "Skip Outro"), ""},
    {"play.skip.settings", QT_TRANSLATE_NOOP("PlayerActions", "Skip Settings…"), ""},
    {"view.rotate.next", QT_TRANSLATE_NOOP("PlayerActions", "Rotate 90° Clockwise"), ""},
    {"view.rotate.previous", QT_TRANSLATE_NOOP("PlayerActions", "Rotate 90° Counterclockwise"), ""},
    {"view.rotate.reset", QT_TRANSLATE_NOOP("PlayerActions", "Reset Extra Rotation"), ""},
    {"window.scale.050", QT_TRANSLATE_NOOP("PlayerActions", "Window 50%"), ""},
    {"window.scale.100", QT_TRANSLATE_NOOP("PlayerActions", "Window 100%"), ""},
    {"window.scale.150", QT_TRANSLATE_NOOP("PlayerActions", "Window 150%"), ""},
    {"window.scale.200", QT_TRANSLATE_NOOP("PlayerActions", "Window 200%"), ""},
    {"window.scale.fit", QT_TRANSLATE_NOOP("PlayerActions", "Fit Window to Work Area"), ""},
    {"queue.sort.fileName.asc", QT_TRANSLATE_NOOP("PlayerActions", "File Name"), ""},
    {"queue.sort.title.asc", QT_TRANSLATE_NOOP("PlayerActions", "Media Title"), ""},
    {"queue.sort.extension.asc", QT_TRANSLATE_NOOP("PlayerActions", "Extension"), ""},
    {"queue.sort.folder.asc", QT_TRANSLATE_NOOP("PlayerActions", "Folder"), ""},
    {"queue.sort.path.asc", QT_TRANSLATE_NOOP("PlayerActions", "Full Path"), ""},
    {"queue.sort.fileSize.asc", QT_TRANSLATE_NOOP("PlayerActions", "File Size"), ""},
    {"queue.sort.modifiedTime.asc", QT_TRANSLATE_NOOP("PlayerActions", "Date Modified"), ""},
    {"queue.sort.createdTime.asc", QT_TRANSLATE_NOOP("PlayerActions", "Date Created"), ""},
    {"queue.sort.duration.asc", QT_TRANSLATE_NOOP("PlayerActions", "Duration"), ""},
    {"queue.sort.resolution.asc", QT_TRANSLATE_NOOP("PlayerActions", "Resolution"), ""},
    {"queue.sort.addedOrder.asc", QT_TRANSLATE_NOOP("PlayerActions", "Order Added"), ""},
    {"queue.sort.fileName.desc", QT_TRANSLATE_NOOP("PlayerActions", "File Name"), ""},
    {"queue.sort.title.desc", QT_TRANSLATE_NOOP("PlayerActions", "Media Title"), ""},
    {"queue.sort.extension.desc", QT_TRANSLATE_NOOP("PlayerActions", "Extension"), ""},
    {"queue.sort.folder.desc", QT_TRANSLATE_NOOP("PlayerActions", "Folder"), ""},
    {"queue.sort.path.desc", QT_TRANSLATE_NOOP("PlayerActions", "Full Path"), ""},
    {"queue.sort.fileSize.desc", QT_TRANSLATE_NOOP("PlayerActions", "File Size"), ""},
    {"queue.sort.modifiedTime.desc", QT_TRANSLATE_NOOP("PlayerActions", "Date Modified"), ""},
    {"queue.sort.createdTime.desc", QT_TRANSLATE_NOOP("PlayerActions", "Date Created"), ""},
    {"queue.sort.duration.desc", QT_TRANSLATE_NOOP("PlayerActions", "Duration"), ""},
    {"queue.sort.resolution.desc", QT_TRANSLATE_NOOP("PlayerActions", "Resolution"), ""},
    {"queue.sort.addedOrder.desc", QT_TRANSLATE_NOOP("PlayerActions", "Order Added"), ""},
    {"queue.sort.again", QT_TRANSLATE_NOOP("PlayerActions", "Sort Again"), "list-ordered"},
    {"queue.sort.reverse", QT_TRANSLATE_NOOP("PlayerActions", "Reverse Current Order"), ""},
    {"queue.sort.shuffle", QT_TRANSLATE_NOOP("PlayerActions", "Shuffle Playlist Order"), ""},
    {"queue.sort.cancel", QT_TRANSLATE_NOOP("PlayerActions", "Cancel Sort"), ""},
    {"window.controls", QT_TRANSLATE_NOOP("PlayerActions", "Control Window"), "settings"},
    {"chapter.previous", QT_TRANSLATE_NOOP("PlayerActions", "Previous Chapter"), ""},
    {"chapter.next", QT_TRANSLATE_NOOP("PlayerActions", "Next Chapter"), ""},
    {"seek.undo", QT_TRANSLATE_NOOP("PlayerActions", "Undo Last Seek"), ""},
    {"file.openPlaylist", QT_TRANSLATE_NOOP("PlayerActions", "Open Playlist…"), ""},
    {"file.appendPlaylist", QT_TRANSLATE_NOOP("PlayerActions", "Append Playlist…"), ""},
    {"file.exportPlaylist", QT_TRANSLATE_NOOP("PlayerActions", "Export Playlist…"), ""},
    {"view.holdFullView", QT_TRANSLATE_NOOP("PlayerActions", "Hold for Full Frame"), ""},
    {"capture.copyViewport", QT_TRANSLATE_NOOP("PlayerActions", "Copy Current View"), "copy"},
    {"view.pinReferenceFrame", QT_TRANSLATE_NOOP("PlayerActions", "Pin Current Frame"), "pin"},
    {"view.toggleReferenceFrame", QT_TRANSLATE_NOOP("PlayerActions", "Show Reference Frame"), "eye"},
    {"view.clearReferenceFrame", QT_TRANSLATE_NOOP("PlayerActions", "Clear Reference Frame"), "pin-off"},
    {"capture.settings", QT_TRANSLATE_NOOP("PlayerActions", "Screenshot Settings…"), ""},
    {"tracks.languageSettings", QT_TRANSLATE_NOOP("PlayerActions", "Preferred Language Settings…"), ""},
    {"window.opacity.up", QT_TRANSLATE_NOOP("PlayerActions", "Increase Window Opacity"), ""},
    {"window.opacity.down", QT_TRANSLATE_NOOP("PlayerActions", "Decrease Window Opacity"), ""},
    {"window.opacity.toggle", QT_TRANSLATE_NOOP("PlayerActions", "Toggle Full Opacity"), ""},
    {"view.zoomToSelection", QT_TRANSLATE_NOOP("PlayerActions", "Zoom to Selection"), "zoom-selection"},
    {"view.undoSelection", QT_TRANSLATE_NOOP("PlayerActions", "Undo Selection Zoom"), "undo-selection"},
    {"view.save1", QT_TRANSLATE_NOOP("PlayerActions", "Save to View 1"), ""},
    {"view.recall1", QT_TRANSLATE_NOOP("PlayerActions", "Go to View 1"), ""},
    {"view.save2", QT_TRANSLATE_NOOP("PlayerActions", "Save to View 2"), ""},
    {"view.recall2", QT_TRANSLATE_NOOP("PlayerActions", "Go to View 2"), ""},
    {"view.actualPixels", QT_TRANSLATE_NOOP("PlayerActions", "Actual Pixels"), "actual-pixels"},
    {"view.compareFrames", QT_TRANSLATE_NOOP("PlayerActions", "Slide to Compare"), "compare-frames"}
};
constexpr PlayerActions::Id seekPairs[][2] = {
    {PlayerActions::BackSmall, PlayerActions::ForwardSmall},
    {PlayerActions::BackMedium, PlayerActions::ForwardMedium},
    {PlayerActions::BackLarge, PlayerActions::ForwardLarge}
};
constexpr std::array repeatActions{PlayerActions::OrderSequential, PlayerActions::OrderSingle, PlayerActions::OrderList};
constexpr int sortFields = int(SortField::AddedOrder) + 1;
static_assert(PlayerActions::SortFileNameDesc - PlayerActions::SortFileNameAsc == sortFields);
static_assert(PlayerActions::SortAgain - PlayerActions::SortFileNameDesc == sortFields);

PlayerActions::Id sortAction(PlaylistSort sort)
{
    const auto base = sort.direction == SortDirection::Ascending ? PlayerActions::SortFileNameAsc : PlayerActions::SortFileNameDesc;
    return PlayerActions::Id(base + int(sort.field));
}

QString directionText(SortDirection direction)
{
    return direction == SortDirection::Ascending ? QCoreApplication::translate("PlayerActions", "Ascending") : QCoreApplication::translate("PlayerActions", "Descending");
}

bool timelineNavigationKey(QKeyCombination key)
{
    if (key.keyboardModifiers() & ~Qt::KeypadModifier) return false;
    return key.key() == Qt::Key_Home || key.key() == Qt::Key_End
        || key.key() == Qt::Key_PageUp || key.key() == Qt::Key_PageDown;
}
}

PlayerActions::Scope PlayerActions::shortcutScope(const QAction *action)
{
    return action->property("scope").value<Scope>();
}

QString PlayerActions::scopeLabel(Scope scope)
{
    switch (scope) {
    case Scope::Window: return tr("Window");
    case Scope::Viewing: return tr("Video Area");
    case Scope::Queue: return tr("Queue");
    case Scope::DetachedPlaylist: return tr("Detached Playlist");
    case Scope::CurrentLayer: return tr("Current Layer");
    case Scope::FullscreenKeys: return tr("Window: F11, Video: Enter");
    }
    return {};
}

PlayerActions::PlayerActions(QWidget &window, VideoWidget &video, QWidget &surface)
    : QObject(&window), window_(window), surface_(surface), video_(&video),
      sortDirectionActions_(new QActionGroup(this)), sortFieldActions_(new QActionGroup(this))
{
    static_assert(std::size(definitions) == Count);
    for (int i = 0; i < Count; ++i) {
        const auto &definition = definitions[i];
        auto *action = new QAction(tr(definition.text), this);
        action->setObjectName(QString::fromLatin1(definition.id));
        action->setProperty("iconName", definition.icon);
        const auto sortCommand = i >= SortFileNameAsc && i <= CancelSort;
        action->setShortcutContext(sortCommand ? Qt::WidgetShortcut : Qt::WindowShortcut);
        action->setAutoRepeat(false);
        action->setShortcutVisibleInContextMenu(true);
        if (i != ClosePlaylist && !(i >= QueuePlay && i <= QueueDown) && !sortCommand) window.addAction(action);
        actions_[i] = action;
        action->setProperty("scope", QVariant::fromValue(sortCommand ? Scope::Queue : Scope::Window));
        connect(action, &QAction::triggered, this, &PlayerActions::invoked);
    }
    get(Open)->setShortcuts(QKeySequence::Open);
    get(PlayPause)->setShortcut(QKeySequence(Qt::Key_Space));
    get(ResetView)->setShortcut(QKeySequence(Qt::Key_R));
    get(Fullscreen)->setShortcuts({QKeySequence(Qt::Key_F11), QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    get(Escape)->setShortcut(QKeySequence(Qt::Key_Escape));
    get(Escape)->setProperty("scope", QVariant::fromValue(Scope::CurrentLayer));
    const auto view = [this](Id id, QList<QKeySequence> keys, bool repeat = false) {
        get(id)->setShortcuts(keys); get(id)->setAutoRepeat(repeat);
        get(id)->setProperty("scope", QVariant::fromValue(Scope::Viewing));
    };
    view(PlayPause, {QKeySequence(Qt::Key_Space)});
    view(ResetView, {QKeySequence(Qt::Key_R)});
    view(ActualPixels, {});
    get(ActualPixels)->setEnabled(false);
    get(ActualPixels)->setStatusTip(tr("Show one display pixel per screen pixel without resizing the window"));
    view(ZoomToSelection, {});
    get(ZoomToSelection)->setCheckable(true);
    get(ZoomToSelection)->setEnabled(false);
    get(ZoomToSelection)->setStatusTip(tr("Drag a rectangle on the video to zoom in. Press Esc to cancel."));
    view(UndoSelection, {});
    get(UndoSelection)->setEnabled(false);
    get(UndoSelection)->setStatusTip(tr("Return to the view before the last selection"));
    for (auto id : {SaveView1, RecallView1, SaveView2, RecallView2}) {
        view(id, {});
        get(id)->setEnabled(false);
    }
    view(HoldFullView, {});
    get(HoldFullView)->setEnabled(false);
    get(HoldFullView)->setStatusTip(tr("Hold to view the full frame. Release to return to your previous view"));
    get(ToggleReferenceFrame)->setCheckable(true);
    view(CompareFrames, {});
    get(CompareFrames)->setCheckable(true);
    get(CompareFrames)->setEnabled(false);
    get(CompareFrames)->setStatusTip(tr("Pause and drag the divider to compare the pinned and current frames"));
    view(Stop, {QKeySequence(Qt::Key_S)});
    view(BackSmall, {QKeySequence(Qt::Key_Left)}, true); view(ForwardSmall, {QKeySequence(Qt::Key_Right)}, true);
    view(BackMedium, {QKeySequence(Qt::SHIFT | Qt::Key_Left)}, true); view(ForwardMedium, {QKeySequence(Qt::SHIFT | Qt::Key_Right)}, true);
    view(BackLarge, {QKeySequence(Qt::CTRL | Qt::Key_Left)}, true); view(ForwardLarge, {QKeySequence(Qt::CTRL | Qt::Key_Right)}, true);
    for (size_t step = 0; step < seekSteps_.size(); ++step) {
        connect(get(seekPairs[step][0]), &QAction::triggered, this, [this, step] { emit seekRelativeRequested(-seekSteps_[step], continuingSeekKey_); });
        connect(get(seekPairs[step][1]), &QAction::triggered, this, [this, step] { emit seekRelativeRequested(seekSteps_[step], continuingSeekKey_); });
    }
    const Preferences defaults;
    setSeekSteps(defaults.seekSmallSeconds, defaults.seekMediumSeconds, defaults.seekLargeSeconds);
    view(SeekStart, {QKeySequence(Qt::Key_Home)}); view(SeekEnd, {QKeySequence(Qt::Key_End)});
    get(SeekGoto)->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
    view(VolumeUp, {QKeySequence(Qt::Key_Up)}, true); view(VolumeDown, {QKeySequence(Qt::Key_Down)}, true);
    view(Mute, {QKeySequence(Qt::Key_M)}); get(Mute)->setCheckable(true);
    view(InputMode, {QKeySequence(Qt::Key_V)});
    view(ZoomIn, {QKeySequence(Qt::Key_Equal), QKeySequence(Qt::Key_Plus), QKeySequence(Qt::SHIFT | Qt::Key_Plus)}, true);
    view(ZoomOut, {QKeySequence(Qt::Key_Minus)}, true);
    get(Shortcuts)->setShortcut(QKeySequence(Qt::Key_F1));
    get(Add)->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    view(Previous, {QKeySequence(Qt::Key_PageUp)}); view(Next, {QKeySequence(Qt::Key_PageDown)});
    view(Playlist, {QKeySequence(Qt::Key_P)}); get(Playlist)->setCheckable(true);
    get(ControlWindowToggle)->setShortcut(QKeySequence(Qt::Key_F7));
    get(OpacityUp)->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_PageUp));
    get(OpacityDown)->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_PageDown));
    get(OpacityToggle)->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_0));
    get(OpacityUp)->setAutoRepeat(true);
    get(OpacityDown)->setAutoRepeat(true);
    get(OpacityToggle)->setStatusTip(tr("Toggle between full opacity and the last translucent setting"));
    get(ControlWindowToggle)->setCheckable(true);
    get(ClosePlaylist)->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_W)); get(ClosePlaylist)->setProperty("scope", QVariant::fromValue(Scope::DetachedPlaylist));
    for (auto id : {QueuePlay, QueueRemove, QueueUp, QueueDown}) { get(id)->setShortcutContext(Qt::WidgetShortcut); get(id)->setProperty("scope", QVariant::fromValue(Scope::Queue)); }
    get(QueuePlay)->setShortcuts({QKeySequence(Qt::Key_Enter), QKeySequence(Qt::Key_Return)});
    get(QueueRemove)->setShortcut(QKeySequence(Qt::Key_Delete));
    get(QueueUp)->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Up)); get(QueueDown)->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Down));
    auto *repeat = new QActionGroup(this);
    for (auto id : repeatActions) { get(id)->setCheckable(true); repeat->addAction(get(id)); }
    view(RepeatCycle, {QKeySequence(Qt::CTRL | Qt::Key_R)});
    view(ShuffleToggle, {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R)});
    get(ShuffleToggle)->setCheckable(true);
    setPlaybackOrderState(RepeatMode::None, false);
    auto *sortCommands = new QActionGroup(this);
    for (auto direction : {SortDirection::Ascending, SortDirection::Descending}) {
        auto *directionAction = sortDirectionActions_->addAction(directionText(direction));
        directionAction->setCheckable(true);
        directionAction->setData(int(direction));
        for (int field = 0; field < sortFields; ++field) {
            const PlaylistSort choice{SortField(field), direction};
            auto *action = get(sortAction(choice));
            action->setCheckable(true);
            action->setText(tr("%1 (%2)").arg(action->text(), directionText(direction)));
            sortCommands->addAction(action);
            connect(action, &QAction::triggered, this, [this, choice] { emit playlistSortRequested(choice); });
        }
    }
    for (int field = 0; field < sortFields; ++field) {
        auto *action = sortFieldActions_->addAction(tr(definitions[SortFileNameAsc + field].text));
        action->setCheckable(true);
        action->setData(field);
    }
    const auto sortBySelection = [this] {
        const auto field = SortField(sortFieldActions_->checkedAction()->data().toInt());
        const auto direction = SortDirection(sortDirectionActions_->checkedAction()->data().toInt());
        get(sortAction({field, direction}))->trigger();
    };
    connect(sortDirectionActions_, &QActionGroup::triggered, this, sortBySelection);
    connect(sortFieldActions_, &QActionGroup::triggered, this, sortBySelection);
    setPlaylistSortState({}, 0);
    get(CancelSort)->setEnabled(false);
    view(AudioNext,{QKeySequence(Qt::Key_J)});
    view(AudioDelayLess,{QKeySequence(Qt::SHIFT|Qt::Key_Comma),QKeySequence(Qt::SHIFT|Qt::Key_Less)},true);
    view(AudioDelayMore,{QKeySequence(Qt::SHIFT|Qt::Key_Period),QKeySequence(Qt::SHIFT|Qt::Key_Greater)},true);
    get(SubLoad)->setShortcut(QKeySequence(Qt::CTRL|Qt::Key_L));
    view(SubToggle,{QKeySequence(Qt::Key_H)}); get(SubToggle)->setCheckable(true);
    view(SubNext,{QKeySequence(Qt::Key_K)});
    view(SubDelayLess,{QKeySequence(Qt::Key_Comma)},true); view(SubDelayMore,{QKeySequence(Qt::Key_Period)},true);
    view(SubScaleUp,{QKeySequence(Qt::CTRL|Qt::Key_Equal),QKeySequence(Qt::CTRL|Qt::Key_Plus),QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_Plus)},true);
    view(SubScaleDown,{QKeySequence(Qt::CTRL|Qt::Key_Minus)},true); view(SubScaleReset,{QKeySequence(Qt::CTRL|Qt::Key_0)});
    view(RateLess,{QKeySequence(Qt::Key_BracketLeft)},true); view(RateMore,{QKeySequence(Qt::Key_BracketRight)},true);
    view(RateReset,{QKeySequence(Qt::Key_Backspace)});
    for (auto id : {RateReset,RateHalf,RateThreeQuarter,Rate125,Rate150,Rate200,Rate300,Pitch}) get(id)->setCheckable(true);
    view(FrameForward,{QKeySequence(Qt::Key_D)}); view(FrameBackward,{});
    view(LoopA,{QKeySequence(Qt::Key_A)}); view(LoopB,{QKeySequence(Qt::Key_B)}); view(LoopClear,{QKeySequence(Qt::CTRL|Qt::Key_B)});
    get(CaptureSource)->setShortcut(QKeySequence(Qt::CTRL|Qt::Key_S)); get(CaptureViewport)->setShortcut(QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_S));
    view(MediaInfo,{QKeySequence(Qt::Key_I)}); view(AlwaysOnTop,{QKeySequence(Qt::Key_T)}); get(AlwaysOnTop)->setCheckable(true);
    get(Settings)->setShortcut(QKeySequence(Qt::Key_F5));
    for (auto id : {Settings, ClearHistory, CaptureSettings, LanguageSettings}) get(id)->setEnabled(false);
    view(SkipToggle, {QKeySequence(Qt::SHIFT | Qt::Key_Apostrophe)});
    view(SkipSettings, {QKeySequence(Qt::Key_Apostrophe)});
    for (auto id : {SkipToggle, SkipIntro, SkipOutro}) get(id)->setCheckable(true);
    for (auto id : {SkipToggle, SkipIntro, SkipOutro, SkipSettings}) get(id)->setEnabled(false);
    view(RotateNext, {QKeySequence(Qt::ALT | Qt::Key_K)});
    view(RotatePrevious, {QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_K)});
    view(RotateReset, {QKeySequence(Qt::ALT | Qt::CTRL | Qt::Key_K)});
    for (int i = 0; i < 5; ++i) {
        const auto id = Id(Scale50 + i);
        const auto key = Qt::Key(Qt::Key_1 + i);
        view(id, {QKeySequence(key), QKeySequence(Qt::KeypadModifier | key)});
    }
    get(Fullscreen)->setProperty("scope", QVariant::fromValue(Scope::FullscreenKeys));
    auto *mode = new QActionGroup(this);
    for (auto id : {FeatureMode, StandardMode}) { get(id)->setCheckable(true); mode->addAction(get(id)); }
    get(FeatureMode)->setChecked(true);
    get(FeatureMode)->setStatusTip(tr("Scroll over the video to zoom. Drag with the left mouse button to pan"));
    get(StandardMode)->setStatusTip(tr("Scroll to adjust volume, double-click to play or pause, drag to move the window, or Ctrl+drag to pan"));
    for (auto *action : actions_) if (action->isCheckable()) action->setIconVisibleInMenu(false);
    for(auto *action:actions_) { QStringList keys; for(const auto &key:action->shortcuts()) keys.append(key.toString(QKeySequence::PortableText)); defaults_[action->objectName()]=keys; }
    qApp->installEventFilter(this);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (now != composing_) composing_.clear();
        seekKey_ = 0;
        if (video_) video_->endFullViewPreview(VideoWidget::FullViewInput::ViewingKey);
    });
    refreshIcons();
}

QAction *PlayerActions::repeatModeAction(RepeatMode mode) const
{
    return get(repeatActions[static_cast<size_t>(mode)]);
}

void PlayerActions::bindButton(QToolButton &button, QAction *action)
{
    // Qt 6.11 rebinds the default action on every ActionChanged. Leaving
    // automatic menu detection on adds another changed connection each time.
    // Our buttons with menus explicitly set their own popup mode afterwards.
    button.setPopupMode(QToolButton::DelayedPopup);
    button.setDefaultAction(action);
}

void PlayerActions::addMenuActions(QMenu &menu, std::initializer_list<Id> ids) const
{
    for (auto id : ids) menu.addAction(get(id));
}

void PlayerActions::addRepeatModeActions(QMenu &menu) const
{
    for (auto id : repeatActions) menu.addAction(get(id));
    menu.addSeparator();
    menu.addAction(get(RepeatCycle));
}

void PlayerActions::addPlaylistFileMenu(PlayerMenu &parent) const
{
    auto *menu = parent.submenu(tr("Local Playlist"), "playlistFileMenu", "file-text");
    addMenuActions(*menu, {OpenPlaylistFile, AppendPlaylistFile, ExportPlaylistFile});
}

QString PlayerActions::sortLabel(std::optional<PlaylistSort> sort)
{
    if (!sort) return tr("Manual Order");
    return QStringLiteral("%1 · %2").arg(tr(definitions[sortAction(*sort)].text), directionText(sort->direction));
}

PlayerMenu *PlayerActions::playlistSortMenu(QWidget *parent) const
{
    auto *menu = new PlayerMenu(tr("Sort Playlist"), parent);
    menu->setObjectName("playlistSortMenu");
    auto *sortAgain = get(SortAgain);
    const auto updateIcon = [menu, sortAgain] { menu->setIcon(sortAgain->icon()); };
    connect(sortAgain, &QAction::changed, menu, updateIcon);
    updateIcon();
    menu->addActions(sortDirectionActions_->actions());
    menu->addSeparator();
    menu->addActions(sortFieldActions_->actions());
    menu->addSeparator();
    for (auto id : {SortAgain, ReverseQueue, ShuffleQueue, CancelSort}) menu->addAction(get(id));
    return menu;
}

void PlayerActions::setPlaylistSortState(PlaylistSort last, int count)
{
    get(sortAction(last))->setChecked(true);
    sortDirectionActions_->actions().at(int(last.direction))->setChecked(true);
    sortFieldActions_->actions().at(int(last.field))->setChecked(true);
    sortDirectionActions_->setEnabled(count > 0);
    sortFieldActions_->setEnabled(count > 0);
    get(SortAgain)->setText(tr("Sort Again (%1)").arg(sortLabel(last)));
    for (int id = SortFileNameAsc; id <= SortAgain; ++id) actions_[id]->setEnabled(count > 0);
    for (auto id : {ReverseQueue, ShuffleQueue}) get(id)->setEnabled(count > 1);
}

void PlayerActions::setPlaybackOrderState(RepeatMode mode, bool shuffleEnabled)
{
    auto *selected = repeatModeAction(mode);
    selected->setChecked(true);
    auto *cycle = get(RepeatCycle);
    cycle->setIconText(selected->text());
    cycle->setStatusTip(tr("Cycle repeat mode. Current mode: %1").arg(selected->text()));
    auto *shuffle = get(ShuffleToggle);
    shuffle->setChecked(shuffleEnabled);
    shuffle->setIconText(shuffleEnabled ? tr("Shuffle: On") : tr("Shuffle: Off"));
    shuffle->setStatusTip(shuffle->iconText());
}

namespace {
QKeyCombination normalized(const QKeySequence &sequence)
{
    auto key=sequence[0].key(); auto modifiers=sequence[0].keyboardModifiers() & ~Qt::KeypadModifier;
    if(key==Qt::Key_Plus) { key=Qt::Key_Equal; modifiers|=Qt::ShiftModifier; }
    if(key==Qt::Key_Less) { key=Qt::Key_Comma; modifiers|=Qt::ShiftModifier; }
    if(key==Qt::Key_Greater) { key=Qt::Key_Period; modifiers|=Qt::ShiftModifier; }
    if(key==Qt::Key_QuoteDbl) { key=Qt::Key_Apostrophe; modifiers|=Qt::ShiftModifier; }
    if(key==Qt::Key_Enter) key=Qt::Key_Return;
    return QKeyCombination(modifiers,key);
}
}
QString PlayerActions::normalizedKey(const QString &key) { return QKeySequence(normalized(QKeySequence::fromString(key,QKeySequence::PortableText))).toString(QKeySequence::PortableText); }

bool PlayerActions::viewingInputAllowed() const
{
    return QApplication::activeWindow() == &window_ && !composing_
        && !QApplication::activePopupWidget() && !QApplication::activeModalWidget();
}

QAction *PlayerActions::timelineAction(const QKeyEvent &event) const
{
    if (timelineNavigationKey(event.keyCombination())) {
        if (event.key() == Qt::Key_Home) return get(SeekStart);
        if (event.key() == Qt::Key_End) return get(SeekEnd);
        return nullptr;
    }
    return relativeSeekAction(event);
}

QAction *PlayerActions::relativeSeekAction(const QKeyEvent &event) const
{
    const auto pressed = normalized(QKeySequence(event.keyCombination()));
    for (const auto &pair : seekPairs) {
        for (auto id : pair) {
            for (const auto &key : get(id)->shortcuts()) {
                if (normalized(key) == pressed) return get(id);
            }
        }
    }
    return nullptr;
}

bool PlayerActions::continuesSeekKey(const QKeyEvent &event)
{
    const bool continuing = event.isAutoRepeat() && seekKey_ == event.key();
    seekKey_ = event.key();
    return continuing;
}

void PlayerActions::triggerSeekKey(QAction &action, const QKeyEvent &event)
{
    if (!action.isEnabled() || (event.isAutoRepeat() && !action.autoRepeat())) return;
    const QScopedValueRollback repeat(continuingSeekKey_, continuesSeekKey(event));
    action.trigger();
}

void PlayerActions::seekTimelineStep(int seconds, const QKeyEvent &event)
{
    const bool continuing = continuesSeekKey(event);
    emit invoked();
    emit seekRelativeRequested(seconds, continuing);
}

QString PlayerActions::timelineDescription() const
{
    QStringList commands;
    for (const auto &pair : seekPairs) {
        for (auto id : pair) {
            const auto *action = get(id);
            QStringList keys;
            for (const auto &key : action->shortcuts()) {
                if (!timelineNavigationKey(key[0])) keys.append(key.toString(QKeySequence::NativeText));
            }
            if (!keys.isEmpty()) commands.append(tr("%1 (%2)").arg(action->text(), keys.join(" / ")));
        }
    }
    commands.append(tr("PageUp / PageDown seek by 10 seconds"));
    commands.append(tr("Home / End jump to the start or end"));
    return commands.join('\n');
}

QString PlayerActions::bindingError(const QString &id,const QStringList &keys) const
{
    QAction *action=nullptr; for(auto *a:actions_) if(a->objectName()==id) action=a;
    if(!action) return tr("Unknown command");
    if(action==get(Fullscreen) || action==get(Escape)) return tr("F11, Enter and Esc are reserved");
    if(keys.size()>2 && keys!=defaults_.value(id).toStringList()) return tr("Each command supports up to two shortcuts");
    for(const auto &text:keys) {
        const auto sequence=QKeySequence::fromString(text,QKeySequence::PortableText);
        if(sequence.count()!=1 || sequence.isEmpty()) return tr("Enter one valid key combination");
        const auto combination=normalized(sequence); const auto key=combination.key(); const auto modifiers=combination.keyboardModifiers();
        if(key==Qt::Key_unknown || key==Qt::Key_Control || key==Qt::Key_Shift || key==Qt::Key_Alt || key==Qt::Key_Meta || key==Qt::Key_AltGr || key==Qt::Key_Escape || key==Qt::Key_Tab || key==Qt::Key_Backtab || key==Qt::Key_F11
            || modifiers.testFlag(Qt::MetaModifier) || (modifiers.testFlag(Qt::AltModifier) && (key==Qt::Key_F4 || key==Qt::Key_Space)) || (modifiers.testFlag(Qt::ControlModifier) && modifiers.testFlag(Qt::AltModifier) && key==Qt::Key_Delete)) return tr("This key is reserved for the system or focus navigation");
        if(shortcutScope(action)==Scope::Window) {
            const bool platformAlias=defaults_.value(id).toStringList().contains(text);
            if(modifiers==Qt::NoModifier && !(key>=Qt::Key_F1 && key<=Qt::Key_F35) && !platformAlias) return tr("Window commands require a function key or a modifier");
            if(modifiers.testFlag(Qt::ControlModifier) && !modifiers.testFlag(Qt::AltModifier) && (key==Qt::Key_A || key==Qt::Key_C || key==Qt::Key_V || key==Qt::Key_X || key==Qt::Key_Y || key==Qt::Key_Z || key==Qt::Key_Left || key==Qt::Key_Right || key==Qt::Key_Home || key==Qt::Key_End)) return tr("This combination is reserved for text editing");
        }
    }
    return {};
}
QStringList PlayerActions::conflicts(const QString &id,const QStringList &keys,const QVariantMap &overrides) const
{
    return bindingConflicts(id, keys, resolvedBindings(overrides));
}

QStringList PlayerActions::bindingConflicts(const QString &id, const QStringList &keys, const QVariantMap &bindings) const
{
    if (keys.isEmpty()) return {};
    QAction *selected=nullptr; for(auto *a:actions_) if(a->objectName()==id) selected=a;
    if(!selected) return {};
    QSet<QString> normalizedKeys;
    for(const auto &key:keys) normalizedKeys.insert(normalizedKey(key));
    QStringList result; const auto scope=shortcutScope(selected);
    for(auto *action:actions_) {
        if(action==selected) continue; const auto other=shortcutScope(action);
        if((scope==Scope::Viewing && other==Scope::Queue) || (scope==Scope::Queue && other==Scope::Viewing)) continue;
        for(const auto &binding:bindings.value(action->objectName()).toStringList()) {
            if(normalizedKeys.contains(normalizedKey(binding))) { result.append(action->objectName()); break; }
        }
    }
    return result;
}
QVariantMap PlayerActions::resolvedBindings(const QVariantMap &overrides, QStringList *ignored) const
{
    // Protected shortcuts always win. Process non-default customizations first
    // so legacy rows that repeat their defaults cannot displace them.
    const auto fullscreen=get(Fullscreen)->objectName(), escape=get(Escape)->objectName();
    QVariantMap bindings{{fullscreen,defaults_.value(fullscreen)},{escape,defaults_.value(escape)}};
    const auto queuePlay=get(QueuePlay)->objectName();
    bindings.insert(queuePlay, defaults_.value(queuePlay));
    QVariantMap custom, overridesMatchingDefaults;
    const auto report=[ignored](const QString &id) { if(ignored && !ignored->contains(id)) ignored->append(id); };
    for(auto it=overrides.cbegin();it!=overrides.cend();++it) {
        const auto id=it.key();
        if(!defaults_.contains(id)) continue;
        const auto type=it.value().metaType().id();
        const auto keys=it.value().toStringList();
        // QSettings serializes an empty QStringList as @Invalid() in INI files.
        if((it.value().isValid() && type!=QMetaType::QString && type!=QMetaType::QStringList) || !bindingError(id,keys).isEmpty()
            || !bindingConflicts(id,keys,bindings).isEmpty()) {
            report(id);
        } else if(keys!=defaults_.value(id).toStringList()) {
            custom.insert(id,keys);
        } else {
            overridesMatchingDefaults.insert(id,keys);
        }
    }
    bindings.remove(queuePlay);
    for(auto it=custom.cbegin();it!=custom.cend();++it) {
        if(bindingConflicts(it.key(),it.value().toStringList(),custom).isEmpty()) bindings.insert(it.key(),it.value());
        else report(it.key());
    }
    for(auto it=overridesMatchingDefaults.cbegin(); it!=overridesMatchingDefaults.cend(); ++it) {
        if(bindingConflicts(it.key(),it.value().toStringList(),bindings).isEmpty()) bindings.insert(it.key(),it.value());
        else report(it.key());
    }
    for(auto *action:actions_) {
        const auto id=action->objectName();
        if(bindings.contains(id)) continue;
        if(id==queuePlay) {
            // The queue's default Enter/Return operates on list focus; the
            // same keys enter fullscreen in the viewing area.
            bindings.insert(id, defaults_.value(id));
            continue;
        }
        const auto defaults=defaults_.value(id).toStringList();
        auto keys=defaults;
        keys.removeIf([&](const QString &key) { return !bindingConflicts(id,{key},bindings).isEmpty(); });
        if(keys!=defaults) report(id);
        bindings.insert(id,keys);
    }
    return bindings;
}

QStringList PlayerActions::applyBindings(const QVariantMap &overrides)
{
    QStringList ignored;
    const auto bindings=resolvedBindings(overrides,&ignored);
    for(auto *action:actions_) {
        QList<QKeySequence> keys; for(const auto &text:bindings.value(action->objectName()).toStringList()) { const auto sequence=QKeySequence::fromString(text,QKeySequence::PortableText); if(!keys.contains(sequence)) keys.append(sequence); }
        action->setShortcuts(keys);
    }
    refreshIcons(); emit bindingsChanged(); return ignored;
}

void PlayerActions::attachPlaylist(QWidget &window, QWidget &view)
{
    playlistWindow_ = &window; queue_ = &view;
    for (auto *action : actions_) {
        const auto scope = shortcutScope(action);
        if (scope == Scope::Queue) view.addAction(action);
        else if (scope != Scope::Viewing && action != get(Quit)) window.addAction(action);
    }
}

bool PlayerActions::watching() const
{
    auto *focus = QApplication::focusWidget();
    return viewingInputAllowed() && (!focus || focus == video_ || focus == &surface_ || focus == &window_);
}

bool PlayerActions::eventFilter(QObject *object, QEvent *event)
{
    using Input = VideoWidget::FullViewInput;
    if (event->type() == QEvent::InputMethod) {
        const auto *input = static_cast<QInputMethodEvent *>(event);
        if (input->preeditString().isEmpty()) { if (composing_ == object) composing_.clear(); }
        else composing_ = object;
    }
    if (event->type() == QEvent::KeyRelease) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (!key->isAutoRepeat() && key->key() == seekKey_) seekKey_ = 0;
        const bool fullViewRelease = fullViewKey_ && (fullViewScanCode_ && key->nativeScanCode()
            ? fullViewScanCode_ == key->nativeScanCode()
            : fullViewKey_ == normalized(QKeySequence(key->keyCombination())).key());
        if (fullViewRelease) {
            if (!key->isAutoRepeat()) {
                fullViewKey_ = 0;
                if (video_) video_->endFullViewPreview(Input::ViewingKey);
            }
            if (watching()) { key->accept(); return true; }
        }
    } else if (object == &window_ && (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide)) {
        seekKey_ = 0;
        if (video_) video_->endFullViewPreview(Input::ViewingKey);
    }
    if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) && watching()) {
        auto *key = static_cast<QKeyEvent *>(event);
        const auto pressed = normalized(QKeySequence(key->keyCombination()));
        const auto *preview = get(HoldFullView);
        if (std::ranges::any_of(preview->shortcuts(), [pressed](const auto &sequence) { return normalized(sequence) == pressed; })) {
            key->accept();
            if (event->type() == QEvent::KeyPress && !key->isAutoRepeat() && preview->isEnabled()
                && video_ && video_->beginFullViewPreview(Input::ViewingKey)) {
                fullViewKey_ = pressed.key();
                fullViewScanCode_ = key->nativeScanCode();
            }
            return true;
        }
        if (auto *action = relativeSeekAction(*key)) {
            key->accept();
            if (event->type() == QEvent::KeyPress) triggerSeekKey(*action, *key);
            return true;
        }
    }
    if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) && queue_
        && QApplication::focusWidget() == queue_) {
        auto *key = static_cast<QKeyEvent *>(event);
        const QKeySequence pressed(QKeyCombination(key->modifiers() & ~Qt::KeypadModifier, Qt::Key(key->key())));
        for (auto id : {QueuePlay, QueueRemove, QueueUp, QueueDown}) for (const auto &sequence : get(id)->shortcuts()) {
            if (sequence.matches(pressed) != QKeySequence::ExactMatch) continue;
            key->accept();
            const bool allowed = !QApplication::activeModalWidget() && !QApplication::activePopupWidget() && !composing_
                && (QApplication::activeWindow() == &window_ || QApplication::activeWindow() == playlistWindow_);
            if (event->type() == QEvent::KeyPress && !allowed) return QObject::eventFilter(object, event);
            if (event->type() == QEvent::KeyPress && allowed && !key->isAutoRepeat() && get(id)->isEnabled()) get(id)->trigger();
            return true;
        }
    }
    if (event->type() == QEvent::ShortcutOverride) {
        auto *key = static_cast<QKeyEvent *>(event);
        const auto modifiers = key->modifiers() & ~Qt::KeypadModifier;
        const QKeySequence pressed = normalized(QKeySequence(QKeyCombination(modifiers, Qt::Key(key->key()))));
        bool viewKey = modifiers == Qt::NoModifier && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter);
        for (auto *action : actions_) {
            if (shortcutScope(action) != Scope::Viewing) continue;
            for (const auto &sequence : action->shortcuts()) viewKey |= QKeySequence(normalized(sequence)).matches(pressed) == QKeySequence::ExactMatch;
        }
        if (viewKey && !watching()) { key->accept(); return true; }
        if (key->key() == Qt::Key_Escape && (QApplication::activePopupWidget() || QApplication::activeModalWidget())) {
            key->accept(); return true;
        }
    }
    return QObject::eventFilter(object, event);
}

void PlayerActions::setMediaState(bool loaded, bool paused, bool replayable, bool hasVideo, bool retryable)
{
    get(PlayPause)->setEnabled(loaded || replayable);
    get(PlayPause)->setText(loaded && !paused ? tr("Pause") : replayable ? tr("Replay") : tr("Play"));
    get(PlayPause)->setProperty("iconName", loaded && !paused ? "pause" : "play");
    const bool canFrame = hasVideo && !video_->fitOnly();
    for (auto id : {ResetView, ZoomIn, ZoomOut}) get(id)->setEnabled(canFrame);
    get(Stop)->setEnabled(loaded);
    for (auto id : {Scale50, Scale100, Scale150, Scale200, ScaleFit}) get(id)->setEnabled(hasVideo);
    for (auto id : {RotateNext, RotatePrevious, RotateReset}) get(id)->setEnabled(!loaded || hasVideo);
    get(ResetView)->setStatusTip(hasVideo ? tr("Fit and center the full picture") : tr("No video to reset"));
    get(Retry)->setEnabled(retryable);
    refreshIcons();
}

void PlayerActions::setSeekable(bool seekable)
{
    if (get(SeekGoto)->isEnabled() == seekable) return;
    for (auto id : {BackSmall, ForwardSmall, BackMedium, ForwardMedium, BackLarge, ForwardLarge, SeekStart, SeekEnd, SeekGoto}) {
        auto *action = get(id);
        action->setStatusTip(seekable ? action->text() : tr("Seeking is not available yet"));
        action->setEnabled(seekable);
    }
    refreshIcons();
}

void PlayerActions::setSeekSteps(int small, int medium, int large)
{
    const std::array steps{small, medium, large};
    if (seekSteps_ == steps) return;
    seekSteps_ = steps;
    for (size_t step = 0; step < seekSteps_.size(); ++step) {
        for (auto id : seekPairs[step]) {
            auto *action = get(id);
            const bool backward = id == seekPairs[step][0];
            const auto name = backward ? tr("Seek Back %1 s") : tr("Seek Forward %1 s");
            action->setText(name.arg(seekSteps_[step]));
            const auto label = backward ? tr("−%1 s") : tr("+%1 s");
            action->setIconText(label.arg(seekSteps_[step]));
            if (action->isEnabled()) action->setStatusTip(action->text());
        }
    }
    refreshIcons();
    emit seekStepsChanged();
}

void PlayerActions::setVolumeEnabled(bool enabled)
{
    if (get(Mute)->isEnabled() == enabled) return;
    for (auto id : {VolumeUp, VolumeDown, Mute}) {
        get(id)->setEnabled(enabled);
        get(id)->setStatusTip(enabled ? QString() : tr("No audio track available"));
    }
    refreshIcons();
}

void PlayerActions::setMuted(bool muted)
{
    get(Mute)->setChecked(muted);
    get(Mute)->setProperty("iconName", muted ? "volume-x" : "volume-2");
    get(Mute)->setText(muted ? tr("Unmute") : tr("Mute"));
    refreshIcons();
}

void PlayerActions::setFullscreen(bool fullscreen)
{
    get(Fullscreen)->setText(fullscreen ? tr("Exit Full Screen") : tr("Full Screen"));
    get(Fullscreen)->setProperty("iconName", fullscreen ? "minimize" : "maximize");
    get(Fullscreen)->setCheckable(true);
    get(Fullscreen)->setIconVisibleInMenu(false);
    get(Fullscreen)->setChecked(fullscreen);
    refreshIcons();
}

void PlayerActions::refreshIcons()
{
    const auto &palette = window_.palette();
    const bool paletteChanged = iconPaletteKey_ != palette.cacheKey();
    iconPaletteKey_ = palette.cacheKey();
    for (size_t index = 0; index < actions_.size(); ++index) {
        auto *action = actions_[index];
        const auto name = action->property("iconName").toString();
        if (!name.isEmpty() && (paletteChanged || appliedIconNames_[index] != name)) {
            action->setIcon(Theme::icon(name, palette));
            appliedIconNames_[index] = name;
        }
        refreshToolTip(*action);
    }
}

void PlayerActions::refreshToolTip(QAction &action)
{
    QStringList keys;
    for (const auto &key : action.shortcuts()) keys.append(key.toString(QKeySequence::NativeText));
    const auto tip = action.statusTip().isEmpty() ? action.text() : action.statusTip();
    action.setToolTip(keys.isEmpty() ? tip : tip + tr("(%1)").arg(keys.join(" / ")));
}
