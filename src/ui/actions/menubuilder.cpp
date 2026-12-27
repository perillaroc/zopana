#include "menubuilder.h"
#include "playeractions.h"
#include "playermenu.h"

#include <QCoreApplication>
#include <QAction>

PlayerMenus buildPlayerMenus(PlayerMenu &menu, PlayerActions &actions)
{
    using Id = PlayerActions::Id;
    menu.addAction(actions.get(Id::Open));
    auto *file = menu.submenu(QCoreApplication::translate("MenuBuilder", "File"), "fileMenu", "file-text");
    auto *recentFiles = file->submenu(QCoreApplication::translate("MenuBuilder", "Recent Files"), "recentFilesMenu");
    file->addAction(actions.get(Id::Retry));
    file->addSeparator();
    actions.addMenuActions(*file, {Id::FileLocation, Id::MediaInfo});

    menu.addSeparator();
    auto *play = menu.submenu(QCoreApplication::translate("MenuBuilder", "Playback"), "playMenu", "play");
    actions.addMenuActions(*play, {Id::PlayPause, Id::Stop, Id::Previous, Id::Next});
    play->addSeparator();
    auto *seek = play->submenu(QCoreApplication::translate("MenuBuilder", "Seek"), "seekMenu");
    actions.addMenuActions(*seek, {Id::BackSmall, Id::ForwardSmall, Id::BackMedium, Id::ForwardMedium, Id::BackLarge, Id::ForwardLarge});
    seek->addSeparator();
    actions.addMenuActions(*seek, {Id::SeekStart, Id::SeekEnd, Id::SeekGoto, Id::UndoSeek});
    seek->followActionAvailability();
    auto *chapters = play->submenu(QCoreApplication::translate("MenuBuilder", "Chapters"), "chaptersMenu");
    actions.addMenuActions(*chapters, {Id::PreviousChapter, Id::NextChapter});
    chapters->addSeparator();
    auto *rate = play->submenu(QCoreApplication::translate("MenuBuilder", "Speed"), "rateMenu");
    auto *frames = play->submenu(QCoreApplication::translate("MenuBuilder", "Frame Step"), "frameMenu");
    actions.addMenuActions(*frames, {Id::FrameForward, Id::FrameBackward});
    frames->followActionAvailability();
    auto *loop = play->submenu(QCoreApplication::translate("MenuBuilder", "A–B Loop"), "abLoopMenu");
    actions.addMenuActions(*loop, {Id::LoopA, Id::LoopB, Id::LoopClear});
    loop->followActionAvailability();
    auto *skip = play->submenu(QCoreApplication::translate("MenuBuilder", "Skip Intro and Outro"), "skipPlaybackMenu");
    actions.addMenuActions(*skip, {Id::SkipToggle, Id::SkipIntro, Id::SkipOutro});
    skip->addSeparator();
    skip->addAction(actions.get(Id::SkipSettings));
    play->addSeparator();
    auto *repeat = play->submenu(QCoreApplication::translate("MenuBuilder", "Repeat Mode"), "repeatModeMenu");
    actions.addRepeatModeActions(*repeat);
    auto *cycle = actions.get(Id::RepeatCycle);
    const auto updateRepeatTitle = [repeat, cycle] {
        repeat->setTitle(QCoreApplication::translate("MenuBuilder", "Repeat Mode (%1)").arg(cycle->iconText()));
    };
    QObject::connect(cycle, &QAction::changed, repeat, updateRepeatTitle);
    updateRepeatTitle();
    play->addAction(actions.get(Id::ShuffleToggle));

    auto *picture = menu.submenu(QCoreApplication::translate("MenuBuilder", "Picture"), "pictureMenu", "scan");
    actions.addMenuActions(*picture, {Id::ZoomIn, Id::ZoomOut, Id::ZoomToSelection, Id::UndoSelection,
                                      Id::ActualPixels, Id::ResetView});
    picture->addSeparator();
    actions.addMenuActions(*picture, {Id::SaveView1, Id::RecallView1, Id::SaveView2, Id::RecallView2});
    picture->addSeparator();
    auto *mode = picture->submenu(QCoreApplication::translate("MenuBuilder", "Mouse Mode"), "inputModeMenu");
    actions.addMenuActions(*mode, {Id::FeatureMode, Id::StandardMode, Id::InputMode});
    auto *rotation = picture->submenu(QCoreApplication::translate("MenuBuilder", "Extra Rotation (0°)"), "videoRotationMenu");
    actions.addMenuActions(*rotation, {Id::RotateNext, Id::RotatePrevious, Id::RotateReset});
    rotation->followActionAvailability();
    auto *reference = picture->submenu(QCoreApplication::translate("MenuBuilder", "Reference Frame"), "referenceFrameMenu");
    actions.addMenuActions(*reference, {Id::PinReferenceFrame, Id::ToggleReferenceFrame, Id::CompareFrames,
                                        Id::ClearReferenceFrame});
    reference->followActionAvailability();
    picture->addSeparator();
    auto *capture = picture->submenu(QCoreApplication::translate("MenuBuilder", "Screenshots and Copy"), "captureMenu");
    actions.addMenuActions(*capture, {Id::CaptureSource, Id::CaptureViewport, Id::CopyViewport});
    capture->addSeparator();
    actions.addMenuActions(*capture, {Id::CaptureFolder, Id::CaptureSettings});

    auto *audio = menu.submenu(QCoreApplication::translate("MenuBuilder", "Audio"), "audioMenu", "volume-2");
    actions.addMenuActions(*audio, {Id::Mute, Id::VolumeUp, Id::VolumeDown});
    audio->addSeparator();
    auto *audioTracks = audio->submenu(QCoreApplication::translate("MenuBuilder", "Audio Tracks"), "audioTracksMenu");
    audio->addAction(actions.get(Id::AudioNext));
    auto *audioDelay = audio->submenu(QCoreApplication::translate("MenuBuilder", "Audio Delay"), "audioDelayMenu");
    audio->addSeparator();
    audio->addAction(actions.get(Id::LanguageSettings));
    auto *sub = menu.submenu(QCoreApplication::translate("MenuBuilder", "Subtitles"), "subtitleMenu", "captions");
    actions.addMenuActions(*sub, {Id::SubToggle, Id::SubLoad});
    sub->addSeparator();
    auto *subtitleTracks = sub->submenu(QCoreApplication::translate("MenuBuilder", "Subtitle Tracks"), "subtitleTracksMenu");
    sub->addAction(actions.get(Id::SubNext));
    auto *subtitleDelay = sub->submenu(QCoreApplication::translate("MenuBuilder", "Subtitle Delay"), "subtitleDelayMenu");
    auto *subtitleScale = sub->submenu(QCoreApplication::translate("MenuBuilder", "Font Scale"), "subtitleScaleMenu");
    sub->addSeparator();
    sub->addAction(actions.get(Id::LanguageSettings));

    menu.addSeparator();
    auto *queue = menu.submenu(QCoreApplication::translate("MenuBuilder", "Playlist"), "playlistMenu", "list-ordered");
    actions.addMenuActions(*queue, {Id::QueuePlay, Id::QueueUp, Id::QueueDown, Id::QueueRemove});
    queue->addSeparator();
    actions.addMenuActions(*queue, {Id::Add, Id::AddFolder, Id::CancelScan});
    queue->addSeparator();
    auto *sort = actions.playlistSortMenu(queue);
    queue->addMenu(sort);
    sort->followActionAvailability();
    actions.addPlaylistFileMenu(*queue);
    queue->addSeparator();
    queue->addAction(actions.get(Id::QueueClear));
    auto *window = menu.submenu(QCoreApplication::translate("MenuBuilder", "Window"), "windowMenu", "maximize");
    actions.addMenuActions(*window, {Id::Fullscreen, Id::AlwaysOnTop});
    auto *sizing = window->submenu(QCoreApplication::translate("MenuBuilder", "Window Size"), "videoWindowSizeMenu");
    actions.addMenuActions(*sizing, {Id::Scale50, Id::Scale100, Id::Scale150, Id::Scale200, Id::ScaleFit});
    sizing->followActionAvailability();
    window->addSeparator();
    actions.addMenuActions(*window, {Id::Playlist, Id::PlaylistMode, Id::ControlWindowToggle});

    menu.addSeparator();
    menu.addAction(actions.get(Id::Settings));
    auto *help = menu.submenu(QCoreApplication::translate("MenuBuilder", "Help"), "helpMenu", "info");
    actions.addMenuActions(*help, {Id::Shortcuts, Id::About});
    menu.addSeparator();
    menu.addAction(actions.get(Id::Quit));

    return {
        .recentFiles = *recentFiles,
        .chapters = *chapters,
        .rate = *rate,
        .rotation = *rotation,
        .audioTracks = *audioTracks,
        .audioDelay = *audioDelay,
        .subtitleTracks = *subtitleTracks,
        .subtitleDelay = *subtitleDelay,
        .subtitleScale = *subtitleScale,
    };
}
