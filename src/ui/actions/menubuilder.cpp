#include "menubuilder.h"
#include "playeractions.h"
#include "playermenu.h"

#include <QAction>

PlayerMenus buildPlayerMenus(PlayerMenu &menu, PlayerActions &actions)
{
    using Id = PlayerActions::Id;
    menu.addAction(actions.get(Id::Open));
    auto *file = menu.submenu(QStringLiteral("文件"), "fileMenu", "file-text");
    auto *recentFiles = file->submenu(QStringLiteral("最近文件"), "recentFilesMenu");
    file->addAction(actions.get(Id::Retry));
    file->addSeparator();
    actions.addMenuActions(*file, {Id::FileLocation, Id::MediaInfo});

    menu.addSeparator();
    auto *play = menu.submenu(QStringLiteral("播放"), "playMenu", "play");
    actions.addMenuActions(*play, {Id::PlayPause, Id::Stop, Id::Previous, Id::Next});
    play->addSeparator();
    auto *seek = play->submenu(QStringLiteral("定位"), "seekMenu");
    actions.addMenuActions(*seek, {Id::BackSmall, Id::ForwardSmall, Id::BackMedium, Id::ForwardMedium, Id::BackLarge, Id::ForwardLarge});
    seek->addSeparator();
    actions.addMenuActions(*seek, {Id::SeekStart, Id::SeekEnd, Id::SeekGoto, Id::UndoSeek});
    seek->followActionAvailability();
    auto *chapters = play->submenu(QStringLiteral("章节"), "chaptersMenu");
    actions.addMenuActions(*chapters, {Id::PreviousChapter, Id::NextChapter});
    chapters->addSeparator();
    auto *rate = play->submenu(QStringLiteral("倍速"), "rateMenu");
    auto *frames = play->submenu(QStringLiteral("逐帧"), "frameMenu");
    actions.addMenuActions(*frames, {Id::FrameForward, Id::FrameBackward});
    frames->followActionAvailability();
    auto *loop = play->submenu(QStringLiteral("A–B 循环"), "abLoopMenu");
    actions.addMenuActions(*loop, {Id::LoopA, Id::LoopB, Id::LoopClear});
    loop->followActionAvailability();
    auto *skip = play->submenu(QStringLiteral("跳略播放"), "skipPlaybackMenu");
    actions.addMenuActions(*skip, {Id::SkipToggle, Id::SkipIntro, Id::SkipOutro});
    skip->addSeparator();
    skip->addAction(actions.get(Id::SkipSettings));
    play->addSeparator();
    auto *repeat = play->submenu(QStringLiteral("循环模式"), "repeatModeMenu");
    actions.addRepeatModeActions(*repeat);
    auto *cycle = actions.get(Id::RepeatCycle);
    const auto updateRepeatTitle = [repeat, cycle] {
        repeat->setTitle(QStringLiteral("循环模式（%1）").arg(cycle->iconText()));
    };
    QObject::connect(cycle, &QAction::changed, repeat, updateRepeatTitle);
    updateRepeatTitle();
    play->addAction(actions.get(Id::ShuffleToggle));

    auto *picture = menu.submenu(QStringLiteral("画面"), "pictureMenu", "scan");
    actions.addMenuActions(*picture, {Id::ZoomIn, Id::ZoomOut, Id::ResetView});
    picture->addSeparator();
    auto *mode = picture->submenu(QStringLiteral("鼠标模式"), "inputModeMenu");
    actions.addMenuActions(*mode, {Id::FeatureMode, Id::StandardMode, Id::InputMode});
    auto *rotation = picture->submenu(QStringLiteral("额外旋转（0°）"), "videoRotationMenu");
    actions.addMenuActions(*rotation, {Id::RotateNext, Id::RotatePrevious, Id::RotateReset});
    rotation->followActionAvailability();
    auto *reference = picture->submenu(QStringLiteral("参考帧"), "referenceFrameMenu");
    actions.addMenuActions(*reference, {Id::PinReferenceFrame, Id::ToggleReferenceFrame, Id::ClearReferenceFrame});
    reference->followActionAvailability();
    picture->addSeparator();
    auto *capture = picture->submenu(QStringLiteral("截图与复制"), "captureMenu");
    actions.addMenuActions(*capture, {Id::CaptureSource, Id::CaptureViewport, Id::CopyViewport});
    capture->addSeparator();
    actions.addMenuActions(*capture, {Id::CaptureFolder, Id::CaptureSettings});

    auto *audio = menu.submenu(QStringLiteral("音频"), "audioMenu", "volume-2");
    actions.addMenuActions(*audio, {Id::Mute, Id::VolumeUp, Id::VolumeDown});
    audio->addSeparator();
    auto *audioTracks = audio->submenu(QStringLiteral("音轨"), "audioTracksMenu");
    audio->addAction(actions.get(Id::AudioNext));
    auto *audioDelay = audio->submenu(QStringLiteral("音频延迟"), "audioDelayMenu");
    audio->addSeparator();
    audio->addAction(actions.get(Id::LanguageSettings));
    auto *sub = menu.submenu(QStringLiteral("字幕"), "subtitleMenu", "captions");
    actions.addMenuActions(*sub, {Id::SubToggle, Id::SubLoad});
    sub->addSeparator();
    auto *subtitleTracks = sub->submenu(QStringLiteral("字幕轨道"), "subtitleTracksMenu");
    sub->addAction(actions.get(Id::SubNext));
    auto *subtitleDelay = sub->submenu(QStringLiteral("字幕延迟"), "subtitleDelayMenu");
    auto *subtitleScale = sub->submenu(QStringLiteral("字体缩放"), "subtitleScaleMenu");
    sub->addSeparator();
    sub->addAction(actions.get(Id::LanguageSettings));

    menu.addSeparator();
    auto *queue = menu.submenu(QStringLiteral("播放列表"), "playlistMenu", "list-ordered");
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
    auto *window = menu.submenu(QStringLiteral("窗口"), "windowMenu", "maximize");
    actions.addMenuActions(*window, {Id::Fullscreen, Id::AlwaysOnTop});
    auto *sizing = window->submenu(QStringLiteral("窗口大小"), "videoWindowSizeMenu");
    actions.addMenuActions(*sizing, {Id::Scale50, Id::Scale100, Id::Scale150, Id::Scale200, Id::ScaleFit});
    sizing->followActionAvailability();
    window->addSeparator();
    actions.addMenuActions(*window, {Id::Playlist, Id::PlaylistMode, Id::ControlWindowToggle});

    menu.addSeparator();
    menu.addAction(actions.get(Id::Settings));
    auto *help = menu.submenu(QStringLiteral("帮助"), "helpMenu", "info");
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
