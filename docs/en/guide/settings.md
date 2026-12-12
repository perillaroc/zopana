# Screenshots and settings

## Save screenshots and inspect media

| Action | Result |
| --- | --- |
| **Ctrl+S** | Save the full frame in its playback orientation with pixel aspect ratio correction, before subtitle overlay and viewport cropping. |
| **Ctrl+Shift+S** | Save the current view, including the visible picture, subtitles, and black bars. |
| **I** | Open **Media Information** (媒体信息) to see details grouped by file and container, video, pixels and color, audio, and playback and sync. The same command is under **File** (文件). |
| **T** | Quickly turn [Always on Top](#always-on-top) on or off. |

Both screenshot types capture the picture before app notifications. PNG files are encoded in the background. By default they go in the `zopana` folder under Pictures. Filenames avoid overwriting existing files. A rapid change of file or orientation discards old captures that have yet to be saved. When a capture is saved, the notification shows its path and offers **Open Folder** (打开文件夹). To change the directory, choose **Picture → Screenshots and Copy → Screenshot Settings** (画面 → 截图与复制 → 截图保存设置).

### Copy the current view {#copy-viewport}

Choose **Picture → Screenshots and Copy → Copy Current View** (画面 → 截图与复制 → 复制当前取景). You can also open the control window with **F7**, select **Zoom and Pan** (缩放与平移), and click the copy icon to the right of Reference Frame (参考帧). Press **Ctrl+V** in Paint or another app that accepts images.

The copied image has the same pixel dimensions as a current-view screenshot of the same frame. It includes visible subtitles, the current crop, and any black bars. Copying writes to the clipboard. Use **Current View Screenshot** (当前取景截图) to save a PNG.

## Set seek steps, track language preferences, and shortcuts {#seek-and-shortcuts}

Press **F5** or choose **Settings…** (设置…) from the main menu. The first visit opens **Playback → Seek Steps** (播放 → 定位步长). Later visits reopen the last page you viewed.

On **Seek Steps**, set the small, medium, and large steps. Each accepts a whole number of seconds from 1 to 3600. The defaults are 5, 30, and 60 seconds. Click **Apply** (应用) or **OK** (确定) to use the values immediately and save them for the next launch. **Playback → Seek** (播放 → 定位), bottom bar tooltips, the progress bar, and **F1** shortcut help show the current values. [Playback and seeking](./playback.md#seek-controls)

On **Audio and Subtitles** (音频与字幕), enter preferred languages as comma-separated codes such as `jpn,eng,zho`. The player checks them in order when opening the next file. Leave a field empty to use the file's default track. **Preferred Language Settings…** (优先语言设置…) in either the Audio or Subtitle menu opens this page directly.

On the **Shortcuts** (快捷键) page, filter by category, command, or key. Select an action, record up to two key combinations, and click **Set Binding** (设置绑定). Resolve conflicts by confirming a replacement. **Clear This Binding** (清空此项) clears the action's shortcuts. **Restore Default** (恢复此项) restores its default binding. **F11**, **Enter** over the video, **Esc**, **Tab**, and system-reserved keys are protected. When the playlist has focus, **Enter** plays the selected item by default.

## Apply or reset settings

**Apply** saves the changes and keeps the dialog open. **OK** saves and closes it. **Cancel** discards unapplied edits. If a write fails, the player shows a notice and keeps the active settings.

| Button | Result |
| --- | --- |
| **Reset This Page** (恢复本页默认) | Restore the defaults for the page shown on the right and keep them in the draft. |
| **Reset All Settings** (恢复全部设置) | After confirmation, reset playback preferences, framing, window layout, and shortcuts. Playback history, media files, and screenshots are kept. |

Click **Apply** or **OK** to apply a reset.

## Picture and window {#video-and-window}

Under **Picture and Window → Window Size** (画面与窗口 → 窗口大小), the default is **Keep window size** (保持窗口大小). The next video fits the existing window. You can also choose **Size to video scale** (按视频比例开窗) and set a scale, or choose **Fit to Work Area** (适合工作区). During playback, **1–5** resize the current window once.

On **Picture and Window → Rotation and Framing** (画面与窗口 → 旋转与取景), set extra rotation and choose whether to fit the picture when opening a file. The default angle is 0°. During a session, later files inherit the current view. After a restart, the picture starts centered at 1×.

Extra rotation is restored after a restart. Before you open media, the player uses the last regular window geometry. It applies the saved scale or fit policy when it learns the new video's effective size. [Rotation and framing](./zoom-and-pan.md#video-rotation) · [Window size and scale](./playback.md#window-and-fullscreen)

### Always on Top {#always-on-top}

Click the pin to the right of the opacity slider in the top bar to cycle through the modes below. The icon shows the selected mode. The button background is highlighted while the main window is on top.

| Mode | Icon | Behavior |
| --- | --- | --- |
| Off (关闭) | Tilted outline pin | The window follows the normal stacking order by default. |
| Always (总在最前) | Upright outline pin | The main window stays on top. |
| While playing (播放总在最前) | Pin and play triangle | The window stays on top during playback. Pausing, stopping, or reaching the end releases it. |
| In fullscreen (全屏总在最前) | Pin inside four corners | The window stays on top in immersive **F11** fullscreen. Exiting fullscreen or switching to the maximized view with controls releases it. |

The player remembers the selected mode. Press **T** or choose **Window → Always on Top** (窗口 → 窗口置顶) to switch from Off to Always, or from any enabled mode to Off.

### Window opacity {#window-opacity}

Drag the slider on the right side of the top bar or click its track to change the opacity of the entire player. Move left to see through the window at **30%**, or right to make it fully opaque at **100%**. In fullscreen, move the pointer to the top edge to reveal the slider.

Hover over the slider to check the current value. As you drag, the percentage appears in the upper-left corner of the video and disappears shortly after you release the slider.

| Action | Result |
| --- | --- |
| Press **Ctrl+Alt+0** | Switch between 100% and the last translucent setting. The first toggle uses 70%. |
| Double-click the slider | Restore 100% and keep the last translucent setting. |
| Scroll over the slider or press **Ctrl+Alt+PageUp** / **Ctrl+Alt+PageDown** | Increase or decrease opacity by 5 percentage points. |
| Press **Tab** to focus the slider, then press **← / →** | Decrease or increase opacity by 1 percentage point. |

You can combine opacity with [Always on Top](#always-on-top). Mouse clicks still go to the player. Video, subtitles, toolbars, and the embedded playlist share the same opacity. Separate windows and menus stay opaque. Screenshots and copied images exclude the desktop behind the player.

Opacity persists across files, fullscreen changes, and restarts. Applying **Reset all settings** restores 100% opacity and the initial toggle value of 70%.

## Recent files and resume playback {#resume-playback}

Playback history starts off. Enable **Record recent files and playback position** (记录最近文件和播放进度) in **Settings → Playback → History and Resume** (设置 → 播放 → 历史与续播) to save up to 50 entries. **File → Recent Files** (文件 → 最近文件) shows the latest 10. Missing files are grayed out. A file with a changed size or modification time starts from the beginning.

A resume position qualifies when it is more than 30 seconds from both the start and the end. By default, the player pauses on the first frame and asks what to do. **Resume** (继续) returns to the saved position. **Play from Beginning** (从头播放), pressing Play, or waiting 8 seconds uses the configured intro position, or 0 seconds if intro skipping is off. Seeking uses the specified position. You can also choose to always resume or always start from the beginning. Stopping preserves a saved position, and pressing Play again in the same session uses the intro setting. Finishing normally or automatically skipping the outro clears that item's resume position. [Skip intros and outros](./playback.md#skip-playback)

The player batches progress saves every five seconds and saves on pause, file change, and exit. Turning off recording keeps entries already saved. In Settings, click **Clear Recent Files and Playback Positions Now** (立即清除最近文件和进度) to erase the history immediately. Opening a file again can record a new entry.

## Preferences the player remembers {#remembered-preferences}

Before opening a file, you can use the Playback, Audio, and Subtitles menus to set speed, pitch correction, audio delay, subtitle visibility, subtitle scale, and subtitle delay. These settings apply across file changes and restarts. The player also saves volume, mute state, and mouse mode. [Audio tracks, subtitles, and speed](./media.md)

The player restores repeat mode and shuffle on launch. Shuffle playback history belongs to the current session. The player saves the last playlist sort field and direction and starts with an empty queue. [Repeat and shuffle](./playlist.md#playback-order) · [Playlist sorting](./playlist.md#sort-playlist)

The player also remembers the main skip switch, the intro and outro switches, and both durations. Turn off the main switch to suspend skipping while keeping the configured durations. [Skip intros and outros](./playback.md#skip-playback)

The player saves the main window's position, size, maximized state, and Always on Top preference. For the playlist it saves docked or separate state, visibility, dock width, and the separate window's position and size. Launch restores a regular or maximized window. Queue contents belong to the current session.

The player stores these preferences and applied settings separately from playback history. The portable build uses the current Windows user's configuration directory as well. [Settings and history files](../development/reference.md#settings-files)
