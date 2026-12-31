# Screenshots and settings

## Save screenshots and inspect media

| Action | Result |
| --- | --- |
| **Ctrl+S** | Save the full frame in its playback orientation with pixel aspect ratio correction, before subtitle overlay and viewport cropping. |
| **Ctrl+Shift+S** | Save the current view, including the visible picture, subtitles, and black bars. |
| **I** | Open **Media Information** to see details grouped by file and container, video, pixels and color, audio, and playback and sync. The same command is under **File**. |
| **T** | Quickly turn [Always on Top](#always-on-top) on or off. |

Both screenshot types capture the picture before app notifications. PNG files are encoded in the background. By default they go in the `zopana` folder under Pictures. Filenames avoid overwriting existing files. A rapid change of file or orientation discards old captures that have yet to be saved. When a capture is saved, the notification shows its path and offers **Open Screenshot Folder**. To change the directory, choose **Picture → Screenshots and Copy → Screenshot Settings**.

### Copy the current view {#copy-viewport}

Choose **Picture → Screenshots and Copy → Copy Current View**, then press **Ctrl+V** in Paint or another app that accepts images. To assign a key, search for “Copy Current View” under **F5 → Shortcuts**.

The copied image has the same pixel dimensions as a current-view screenshot of the same frame. It includes visible subtitles, the current crop, and any black bars. Copying writes to the clipboard. Use **Current View Screenshot** to save a PNG.

During [Slide to Compare](./zoom-and-pan.md#slide-to-compare), both commands join the reference on the left and the current frame on the right at the divider's position when you invoke the command. The divider, handle and time labels are excluded. The filename uses the current frame's time. **Ctrl+S** always saves the full current frame.

## Interface language {#language}

Press **F5** and open **语言 / Language**. The page name appears in both languages so you can always find it. **System default** chooses the first supported language in your system preferences and falls back to English. Select **English** or **简体中文** for a fixed language.

Click **Apply** or **OK** to save. Your current playback continues and the language changes when you next start zopana. **Cancel** discards unapplied edits. Resetting this page or all settings restores **System default** when saved. Audio and subtitle track preferences are independent.

## Set seek steps, track language preferences, and shortcuts {#seek-and-shortcuts}

Press **F5** or choose **Settings…** from the main menu. The first visit opens **Playback → Seek Steps**. Later visits reopen the last page you viewed.

On **Seek Steps**, set the small, medium, and large steps. Each accepts a whole number of seconds from 1 to 3600. The defaults are 5, 30, and 60 seconds. Click **Apply** or **OK** to use the values immediately and save them for the next launch. **Playback → Seek**, bottom bar tooltips, the progress bar, and **F1** shortcut help show the current values. [Playback and seeking](./playback.md#seek-controls)

On **Audio and Subtitles**, enter preferred languages as comma-separated codes such as `jpn,eng,zho`. The player checks them in order when opening the next file. Leave a field empty to use the file's default track. **Preferred Language Settings…** in either the Audio or Subtitle menu opens this page directly.

On the **Shortcuts** page, filter by category, command, or key. Select an action, record up to two key combinations, and click **Set Binding**. Resolve conflicts by confirming a replacement. **Clear This Binding** clears the action's shortcuts. **Restore Default** restores its default binding. **F11**, **Enter** over the video, **Esc**, **Tab**, and system-reserved keys are protected. When the playlist has focus, **Enter** plays the selected item by default.

## Apply or reset settings

**Apply** saves the changes and keeps the dialog open. **OK** saves and closes it. **Cancel** discards unapplied edits. If a write fails, the player shows a notice and keeps the active settings.

| Button | Result |
| --- | --- |
| **Reset This Page** | Restore the defaults for the page shown on the right and keep them in the draft. |
| **Reset All Settings** | After confirmation, reset playback preferences, framing, window layout, and shortcuts. Playback history, media files, and screenshots are kept. |

Click **Apply** or **OK** to apply a reset.

## Picture and window {#video-and-window}

Under **Picture and Window → Window Size**, the default is **Keep window size**. The next video fits the existing window. You can also choose **Size to video scale** and set a scale, or choose **Fit to Work Area**. During playback, **1–5** resize the current window once.

Under **F5 → Picture and Window → Rotation and Framing**, set extra rotation, choose whether to rotate landscape videos 90° clockwise automatically, and choose whether opening a new file restores Fit. By default, the extra angle is 0°, automatic rotation is off and later files inherit the current view during a session. **Apply** or **OK** updates the current video’s orientation immediately. **Cancel** discards unapplied edits. **Reset This Page** followed by **Apply** turns automatic rotation off.

Extra rotation is restored after a restart. Before you open media, the player uses the last regular window geometry. It applies the saved scale or fit policy when it learns the new video's effective size. [Rotation and framing](./zoom-and-pan.md#video-rotation) · [Window size and scale](./playback.md#window-and-fullscreen)

### Always on Top {#always-on-top}

Click the pin to the right of the opacity slider in the top bar to cycle through the modes below. The icon shows the selected mode. The button background is highlighted while the main window is on top.

| Mode | Icon | Behavior |
| --- | --- | --- |
| Off | Tilted outline pin | The window follows the normal stacking order by default. |
| Always | Upright outline pin | The main window stays on top. |
| While playing | Pin and play triangle | The window stays on top during playback. Pausing, stopping, or reaching the end releases it. |
| In full screen | Pin inside four corners | The window stays on top in immersive **F11** fullscreen. Exiting fullscreen or switching to the maximized view with controls releases it. |

The player remembers the selected mode. Press **T** or choose **Window → Always on Top** to switch from Off to Always, or from any enabled mode to Off.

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

Opacity persists across files, fullscreen changes, and restarts. Applying **Reset All Settings** restores 100% opacity and the initial toggle value of 70%.

## Recent files and resume playback {#resume-playback}

Playback history starts off. Enable **Remember recent files and playback positions** in **Settings → Playback → History and Resume** to save up to 50 entries. **File → Recent Files** shows the latest 10. Missing files are grayed out. A file with a changed size or modification time starts from the beginning.

A resume position qualifies when it is more than 30 seconds from both the start and the end. By default, the player pauses on the first frame and asks what to do. **Continue** returns to the saved position. **Start Over**, pressing Play, or waiting 8 seconds uses the configured intro position, or 0 seconds if intro skipping is off. Seeking uses the specified position. You can also choose to always resume or always start from the beginning. Stopping preserves a saved position, and pressing Play again in the same session uses the intro setting. Finishing normally or automatically skipping the outro clears that item's resume position. [Skip intros and outros](./playback.md#skip-playback)

The player batches progress saves every five seconds and saves on pause, file change, and exit. Turning off recording keeps entries already saved. In Settings, click **Clear Recent Files and Positions Now** to erase the history immediately. Opening a file again can record a new entry.

## Preferences the player remembers {#remembered-preferences}

Before opening a file, you can use the Playback, Audio, and Subtitles menus to set speed, pitch correction, audio delay, subtitle visibility, subtitle scale, and subtitle delay. These settings apply across file changes and restarts. The player also saves volume, mute state, and mouse mode. [Audio tracks, subtitles, and speed](./media.md)

The player restores repeat mode and shuffle on launch. Shuffle playback history belongs to the current session. The player saves the last playlist sort field and direction and starts with an empty queue. [Repeat and shuffle](./playlist.md#playback-order) · [Playlist sorting](./playlist.md#sort-playlist)

The player also remembers the main skip switch, the intro and outro switches, and both durations. Turn off the main switch to suspend skipping while keeping the configured durations. [Skip intros and outros](./playback.md#skip-playback)

The player saves the main window's position, size, maximized state, and Always on Top preference. For the playlist it saves docked or separate state, visibility, dock width, and the separate window's position and size. Launch restores a regular or maximized window. Queue contents belong to the current session.

The player stores these preferences and applied settings separately from playback history. The portable build uses the current Windows user's configuration directory as well. [Settings and history files](../development/reference.md#settings-files)
