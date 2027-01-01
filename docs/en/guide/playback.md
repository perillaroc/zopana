# Playback and windows

Click **Open File** in the center or drop a video into the player. Playback starts automatically and the top bar shows the filename. The first row of the bottom bar has the progress slider on the left and volume on the right. The second row shows elapsed time and duration next to the playback and open-file buttons, with speed, the control window, and the playlist on the right. As the window narrows, the volume slider shrinks and some controls are hidden.

If a file takes a few seconds to open, the upper-left corner shows the filename and elapsed time. If another message appears, such as a notice about related videos, the opening status returns once that message clears. Click **Stop** on the bottom bar to cancel opening the file.

When you pause, adjust speed, switch tracks, or change subtitle settings using a menu, button, or shortcut, the result appears briefly in the upper-left corner of the main playback area. Each new action replaces the previous message, which clears automatically.

## Playback and seeking {#seek-controls}

| Action | How to use it |
| --- | --- |
| Pause or resume | Click **Pause** or **Play**, or press **Space** over the video. |
| Stop or restart | Click **Stop** or press **S** over the video. To restart the loaded file, press **Space**. Playback starts at the configured intro position. |
| Drag the progress slider | Drag to preview the target time as `HH:MM:SS` and release to seek. You can preview the target frame while paused. |
| Seek by a small, medium, or large step | Use **←/→** for 5 seconds by default, **Shift+←/→** for 30 seconds, or **Ctrl+←/→** for 60 seconds. These keys work over the video or when the progress slider has focus. |
| Jump to the beginning, end, or a specific time | Press **Home** for the beginning or **End** for the last seekable position. Press **Ctrl+G** to open the time dialog. |
| **PageUp / PageDown** | With the progress slider focused, seek 10 seconds forward or backward, respectively. Over the video, go to the previous or next playlist item. |
| Back and forward buttons | Left-click to seek by a small step. Right-click to play an adjacent item when available. |
| Volume and mute | Drag the volume slider or press **↑/↓** over the video area to adjust volume from 0% to 100%, even before opening a file. Press **M** or click the speaker to mute or unmute. Changing volume unmutes playback. Volume controls are disabled for files without an audio track. |
| Open the next file or retry | Press **Ctrl+O** to choose another file during playback or after it finishes. If a file is damaged, read the error and choose another file in the same window. |

Hold a seek key to repeat the action within the seekable range. Seeking while paused leaves the player paused. The progress slider and seek commands become available when the file has loaded and a seekable range is available.

Press **F5** to change the step sizes in Settings and **F1** to see the current steps and shortcuts. Use **Tab** and **Shift+Tab** to move focus between controls. With the volume slider focused, the arrow keys adjust volume. With a button focused, **Space** activates it. [Seek and shortcut settings](./settings.md#seek-and-shortcuts)

## Chapters and undo seek {#chapters-and-undo}

For files with chapters, open **Playback → Chapters** to see the chapter names and start times. The current chapter is checked. Select a chapter from the menu or click its triangle below the progress slider. Hover over the marker to see the precise time and name. Previous Chapter and Next Chapter are available when the corresponding chapter exists.

Choose **Playback → Seek → Undo Last Seek** to return to the position before the last successful manual seek in the current file. This works during playback and while paused. Dragging the slider once or holding a seek key records a single starting position. Cancelled seeks, failed seeks, and seeks that end at the starting position leave the saved position available. Undoing the seek, opening another item, or stopping clears it.

The **Chapters and Undo** menu on the control window's Playback tab offers the same commands. You can jump to a chapter there and undo the seek in the main window. Manually seeking outside an A–B loop clears it. Seeking into the outro lets you continue watching that part.

## Control window {#control-window}

Click **Control Window** next to the playlist button in the bottom bar or open **Window → Control Window**. The default shortcut is **F7** and can be changed in Settings. You can move the window separately and open it in full screen. It hides when you minimize the main window and reappears when you restore it. Close it to return to the main window.

Use the control window's **Playback** tab to seek, step through frames, and set loops in either mouse mode. Hover over an icon to see its full action name.

1. Use the play or pause icon at the bottom of the control window to pause. The four buttons in the Seek row show how many seconds they skip backward or forward. The drop-down arrows on the two inner buttons offer medium steps. Step sizes follow your settings.
2. Use **−** or **+** to change speed in 0.25× steps from 0.25× to 3×. Click the current speed between those buttons to return to 1×. The bottom bar and the Playback menu show the same speed.
3. After seeking, click **A**. Seek forward at least 0.5 seconds, wait for the frame to settle, and click **B**. Each button shows its timestamp to the millisecond. Click Play to start the loop and **×** to clear it. Setting A again clears B. If you click B before setting A, the player sets A and prompts you to continue.

Seekable audio-only files support play, seek, speed and A–B controls. For video, choose **Picture** to [move the viewing area](./zoom-and-pan.md#map), [switch between saved views](./zoom-and-pan.md#saved-views), [preview the full frame](./zoom-and-pan.md#hold-full-view) or [pin and compare frames](./zoom-and-pan.md#reference-frame).

## Skip intros and outros {#skip-playback}

Open **Playback → Skip Intro and Outro**, turn on the main toggle, and select **Skip Intro** or **Skip Outro**. The submenu shows each configured duration. Over the video, **Shift+'** toggles the feature and **'** opens its settings. These controls also work with audio-only files. The progress bar displays the full duration.

When skipping is active for the current file, the progress bar shows played content in **purple**, remaining content in **medium gray**, and the intro or outro set to skip in **dark gray**. Hover over a dark gray section to see **Skip Intro** or **Skip Outro** beside the time. You can still click or drag into either section to watch it.

Set each skip to a whole number of seconds from 0 to 86400. Use 0 to play that segment. A newly opened or restarted file begins at the configured intro position. When playback reaches the outro boundary, the next item follows the repeat and shuffle settings. Sequential order applies when shuffle is off. The player plays very short files in full and shows a notice once. If duration becomes available late, the player can use it with the current playback position to detect the outro. Changes to the durations and individual switches apply the next time you open or restart a file. Turning off the main switch takes effect immediately. [Repeat and shuffle](./playlist.md#playback-order)

Select **Continue** to start from a valid saved position. If it falls in the outro, you can watch the rest of that segment. Press **Home** to revisit the intro, or seek into the outro to watch it. Seek back into the main content to re-enable automatic outro skipping. The player suspends outro detection during pause, frame stepping, progress slider preview, and active A–B loops. Clearing an A–B loop in the outro lets the current item continue. [Resume settings](./settings.md#resume-playback) · [A–B looping](./media.md)

## Move the window and switch full screen {#window-and-fullscreen}

Choose 50%, 100%, 150%, 200%, or **Fit to Work Area** under **Window → Window Size**. During playback, press **1–5** or use the number pad with Num Lock on. Choose **100%** or press **2** to center the full frame at 1× zoom and display it at the video's effective pixel dimensions. Window sizing accounts for controls, borders, a docked playlist, the work area, and the minimum window size. If the work area is too small, the player scales the full picture down proportionally. The player shows the actual percentage when sizing is limited.

Selecting a scale in full screen or while maximized returns to a regular window and applies that scale. These commands resize the current window. The next video uses **Settings → Picture and Window → Window Size**, which defaults to **Keep window size**. Dragging a window edge also selects **Keep window size**. The 50%, 150%, 200%, and Fit to Work Area commands size the window for the full video and use the current framing. The scale commands are available for video files. [Window size preferences](./settings.md#video-and-window)

The left side of the top bar opens the main menu. Full screen, minimize, maximize or restore, and close are on the right. Drag an empty part of the top bar to move the window or double-click that area to maximize or restore it. In Normal Playback mode, you can also drag the video area to move the window. Drag an edge or corner to resize it.

Click **Full Screen**, press **F11**, or press **Enter** over the video to toggle full screen. The number pad Enter key also works. The bars start hidden. Move the pointer to the top or bottom of the screen to reveal the corresponding bar. It hides as soon as the pointer leaves, or when you release the mouse button if you are dragging the seek slider. The keyboard can also reveal both bars, which hide after 2.5 seconds of inactivity.

Click **Maximize** to fill the screen and cover the taskbar with both bars always visible. Click **Restore Window** to return to a regular window. If you enter full screen from the maximized view, exiting full screen returns you to that view. Double-click the picture to pause or resume playback.

**Esc** first cancels a drag or closes an open menu or playlist overlay. In immersive full screen, it returns to the previous window state. In windowed or maximized playback, it pauses playback and minimizes the window to the taskbar.
