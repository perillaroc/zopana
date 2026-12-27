# Zoom, pan, and mouse modes

The player starts in **Zoom and Pan** on first launch. The button in the top bar shows the active mouse mode. Click it or press **V** over the video to switch to **Normal Playback**.

| Action over the video | Zoom and Pan | Normal Playback |
| --- | --- | --- |
| Scroll the mouse wheel | Scroll up or down to zoom around the pointer. Each notch changes the scale by about 15%, from 0.1× to 8×. Pointing at a black bar uses the nearest edge of the picture. | Scroll up or down to adjust volume. Each notch changes it by 5 percentage points, from 0% to 100%. Smaller wheel steps adjust it proportionally. |
| Left-click | Keep the current playback state. | Keep the current playback state. |
| Hold the left button and drag | Pan at any zoom level, including 1× and below. | Move the window once the pointer passes the system drag threshold. The window stays in place in full screen. |
| Ctrl+left drag | Pan the picture. | Pan the picture while staying in Normal Playback mode. |
| Double-click with the left button | Pause or resume playback. | Pause or resume playback. |
| Ctrl+scroll | Zoom around the pointer. | Zoom around the pointer in Normal Playback mode. |

## Zoom and fit to the window

At 1× the whole picture fits the video area. Scroll down to shrink it to as little as 0.1×. Press **+** or **−** over the video to zoom around the center of the video area. The number pad keys work too. If the center falls on a black bar, zooming uses the nearest edge of the picture.

To inspect fine detail, choose **Picture → Actual Pixels** or press **F7** and click **1:1** in the Zoom row. The window and point of interest stay in place. After accounting for rotation and pixel aspect ratio, each display pixel maps to one physical screen pixel. For a 3840 × 2160 picture in a 1440 × 810 physical video area, the zoom reads 2.67×.

Run the command again after resizing, docking the playlist or switching full screen. **Window Size → 100%** resizes the window. **R** fits and centers the picture. If the texture was reduced or the zoom reaches its 0.1×–8× limits, a message shows the resulting percentage. Actual Pixels is unavailable in fit-only mode. Assign an optional key under **Settings → Shortcuts**.

Even when the whole picture fits, you can start a drag anywhere in the video area, including the black bars. A small part of the picture always stays visible. Release the button or change focus to end the drag. Click **Fit to Window** in the top bar or press **R** to recenter the picture at 1×.

Switching modes ends the current gesture. Your framing, volume, and playback state carry over. Resizing the window or toggling full screen keeps the zoom and framing center while ensuring part of the picture stays visible. During a session, later files inherit the current framing by default. Enable **Fit the picture to the window when opening a new file** under Picture and Window to start each file with a fitted view. The player starts at 1× and centered after a restart. [Picture and window settings](./settings.md#video-and-window)

## Frame the picture with the control window {#control-window-framing}

Open the control window with **F7** and select **Zoom and Pan**. The tab works in both mouse modes. [Control window](./playback.md#control-window)

1. Pause on the frame you want to inspect. In the Zoom row, drag the slider to set the zoom between 0.1× and 8×. You can also use the zoom buttons for steps of about 15% or scroll over the drag area. The zoom is centered on the main video area.
2. With **Pan** selected by default, hold the left button and drag to move the picture. Click an arrow for a small move or hold it for continuous movement. The arrows move the picture in screen directions. At a boundary, move in the opposite direction to pan back.
3. Click **Center Picture** between the arrows to center the picture at the current zoom. Click **Fit to Window** to the right of the zoom control to return to a centered 1× view. Both commands retain the current paused frame and rotation.

Zooming, dragging, or resizing in the main window updates the zoom and available directions in the control window. Releasing the button, changing focus, hiding the control window, or opening another file ends an active pan.

### Switch between two details {#saved-views}

To compare two parts of a video frame by frame, press **F7**, choose **Zoom and Pan**, and find the **Views** row.

1. Pause the video, zoom in to 2× on a detail on the left, and click **Save 1**. The **1 empty** button changes to **Go to 1**.
2. Move to a detail on the right, zoom to 8×, and click **Save 2**. To change either view, adjust the framing and click **Replace 1** or **Replace 2**.
3. Step forward one frame in the **Reference Frame** row. Alternate between **Go to 1** and **Go to 2** to inspect both details in the new frame. You can also switch views while the video keeps playing.

Each view stores the zoom and the point of interest. It adapts to the current window and rotation, within the picture boundaries. **R** keeps both views. Finish any selection, drag, zoom animation, or full-frame preview before saving or switching. Opening a file, stopping, or quitting clears both views, even if the next file inherits the current framing.

Saving and switching preserve the A–B loop, Undo Last Seek, and Undo Selection Zoom. Pin a new reference if the framing changes. The **Picture** menu offers **Save to View 1**, **Go to View 1**, and the same commands for View 2. All four start without shortcuts. Search for “View” in **Settings → Shortcuts** to assign them. Use the shortcuts with focus in the video area.

### Move the viewing area on the map {#map}

Select **Map**. While paused, the map shows the full picture in its current orientation. A box marks the part visible in the main window. It disappears when the whole picture is visible. During playback, while viewing a reference, or when a thumbnail is unavailable, you can still navigate using the diagram.

- Click a detail outside the box to center it in the main window. Clicking the black bars leaves the view unchanged.
- Drag the box right to look farther right. The picture in the main window moves left. **Pan** and the arrow buttons move the picture in the direction of the gesture or arrow. Scroll to zoom in either mode.
- Release the button, press **Esc**, switch tabs, change focus, or hide the control window to end a drag at its last position. Screenshots, clipboard images, and pinned references exclude the map and its outline.

### Zoom to a selection and undo it {#zoom-to-selection}

1. Pause on a detail. Choose **Picture → Zoom to Selection** or click the corners with a plus sign in **F7 → Zoom and Pan**.
2. When the crosshair appears in the main video area, drag with the left button from any corner to the opposite corner. The dashed outline excludes black bars. Release to center the selection and enlarge it while keeping its proportions. At the 8× limit, selecting another detail still recenters the picture.
3. Use **Hold for Full Frame** to check the detail's location. Release to return to the detail. Click the curved arrow next to the selection button or choose **Picture → Undo Selection Zoom** to restore the zoom and position from before the last effective selection. If you select twice, you can undo only the second selection.

Each command handles one selection, then the previous mouse mode resumes. Press **Esc** to cancel. Changing focus or resizing the video area also cancels. A click, a selection entirely on a black bar, or an unchanged view preserves your previous undo. Opening another file, stopping, or restarting clears it. **R** fits the picture to the window. You can use **Undo Last Seek** independently to return to a previous playback time.

Both selection commands start without shortcuts. Assign keys under **Settings → Shortcuts**. Drawing or canceling a rectangle preserves a pinned reference. When the framing changes, pin a new reference. Undoing the selection leaves the old reference cleared.

### Hold to see the full frame {#hold-full-view}

On the **Zoom and Pan** tab, press and hold **Hold for Full Frame** below the drag area, or focus the button and hold **Space**. The full frame appears centered at 1× with the current rotation. A solid white outline marks the part of the picture you could see before the preview. It disappears if the whole picture was visible. Screenshots and copied images exclude both the solid and dashed outlines.

Release to return to the previous zoom and position. The video keeps playing if it was already playing. If paused, the preview shows the same frame.

To use the command from the video area, search for **Hold for Full Frame** in **Settings → Shortcuts**. Record a key combination, click **Set Binding**, and apply the changes. The binding starts empty. With focus back in the video area, hold the assigned key to see the full frame and release it to return. Press **R** to fit the picture directly.

To check where a detail lies, pause the video, press **Alt+K** to rotate it 90° clockwise, zoom in to 8×, and pan the detail to one side. Hold the full-frame control to see where it is in the whole picture, then release to continue inspecting it. Changing focus, hiding the control window, or switching to its Playback tab ends the preview. A framing adjustment during the preview first restores the previous framing and then applies the adjustment. When opening another file, the player uses the framing from before the preview or starts at 1× if the fit-on-open setting is enabled.

### Compare a pinned reference frame {#reference-frame}

1. Pause at the start of an action and frame the picture. Open **F7 → Zoom and Pan → Reference Frame** and click the pin icon, **Pin Current Frame**.
2. Use the frame step icons on the left to move forward or backward one frame. Click the eye icon to switch between the reference and the current picture. The display shows the reference frame timestamp. **Picture → Reference Frame** also provides commands to pin, toggle, and clear the reference.
3. Pin again to replace the reference with the current frame. Click the crossed-out pin, **Clear Reference Frame**, to return to the current picture. A reference belongs to the current session.

Switching views works during playback or while paused and preserves undo seek. Frame stepping, seeking, or holding the full-frame control first returns to the current picture. If the original framing is restored after the preview, the reference is available again. Pin a new reference after changing the zoom, position, angle, or video area size.

**Copy Current View** and **Current View Screenshot** capture the picture you are looking at. A screenshot of a reference uses that frame's timestamp in its filename. **Full Frame Screenshot** captures the full current video frame.

### Slide to Compare {#slide-to-compare}

Pin a frame, step forward once and wait for playback to settle on the new frame. Choose **Slide to Compare** under **Picture → Reference Frame** or in the Reference Frame row in F7. The reference appears on the left and the current frame on the right, with both times shown above. Drag the divider right to reveal more of the reference. You can grab it at either edge. The rest of the video area keeps its usual mouse controls.

Click the handle and use **←** or **→** to move one physical pixel at a time. During a drag, **Esc** stops at the current position. Press **Esc** again or choose **Slide to Compare** again to return to the current frame. The command starts unassigned. You can bind it under **Settings → Shortcuts**.

Playing, seeking, stepping or holding for the full frame ends the comparison. You can open it again if the framing stays the same. Pinning again takes the current frame alone. To keep both sides, [save or copy the current view](./settings.md#copy-viewport) first.

### When zoom and pan are unavailable

If the graphics device cannot allocate a video texture, Zopana tries a lower resolution so you can keep zooming and panning. If every size fails, the player shows the full picture centered at 1× and disables framing controls. Screenshots still work. Zopana retries when you reopen the file, the video dimensions change, or the renderer recovers. You can select a new detail after recovery.

## Rotate the picture {#video-rotation}

In the control window, the **Zoom and Pan** tab lets you automatically rotate landscape videos 90° clockwise.

Open **Picture → Extra Rotation** or the video context menu to rotate clockwise, rotate counterclockwise, or reset the angle. Over the video, press **Alt+K** to rotate 90° clockwise, **Alt+Shift+K** for 90° counterclockwise, or **Alt+Ctrl+K** to reset extra rotation to 0°. The extra angle is relative to the file's own orientation. The menu and on-screen display show that angle.

Rotation keeps the zoom and point of interest, adjusting the position if needed to keep part of the picture visible. **R** resets framing to a centered 1× view. The rotation reset sets the extra angle to 0°. Subtitles scale with the picture and may be cropped when you zoom in. The angle persists across files and restarts and can be set before playback. [Picture and window settings](./settings.md#video-and-window)
