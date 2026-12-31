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

To inspect fine detail, choose **Picture → Actual Pixels** or press **F7** and click **1:1** on the **Picture** tab. The window and point of interest stay in place. After accounting for rotation and pixel aspect ratio, each display pixel maps to one physical screen pixel. For a 3840 × 2160 picture in a 1440 × 810 physical video area, the zoom reads 2.67×.

Run the command again after resizing, docking the playlist or switching full screen. **Window Size → 100%** resizes the window. **R** fits and centers the picture. If the texture was reduced or the zoom reaches its 0.1×–8× limits, a message shows the resulting percentage. Actual Pixels is unavailable in fit-only mode. Assign an optional key under **Settings → Shortcuts**.

Even when the whole picture fits, you can start a drag anywhere in the video area, including the black bars. A small part of the picture always stays visible. Release the button or change focus to end the drag. Click **Fit to Window** in the top bar or press **R** to recenter the picture at 1×.

Switching modes ends the current gesture. Your framing, volume, and playback state carry over. Resizing the window or toggling full screen keeps the zoom and framing center while ensuring part of the picture stays visible. During a session, later files inherit the current framing by default. Enable **Fit the picture to the window when opening a new file** under Picture and Window to start each file with a fitted view. The player starts at 1× and centered after a restart. [Picture and window settings](./settings.md#video-and-window)

## Frame the picture with the control window {#control-window-framing}

Press **F7** to open the [control window](./playback.md#control-window) and choose **Picture**. The map shows the whole picture. The white box marks the part visible in the main window. The map works in both mouse modes.

- **Zoom** by scrolling over the map or using the slider and its two buttons. The range is 0.1×–8×, centered on the main video area. The buttons change zoom by about 15% per step.
- **Center** moves the picture back to the middle at the current zoom.
- **Fit** centers the picture at 1× and keeps the rotation. Pressing **R** in the video area also fits the picture.
- **1:1** shows actual pixels without resizing the window. The zoom reading depends on the video and window dimensions.

### Move the viewing area on the map {#map}

Pause on a frame, click **Zoom to area** and draw a box around a detail in the main video. Then use the map to move around.

- Click outside the white box on the picture to center that point at the same zoom. Clicks in the margins have no effect. When the whole picture fits, you can still click to center a detail even though the box is hidden.
- Drag the white box right to see more of the right side. Drag the video itself right and the picture follows your hand while the white box moves left. In Normal Playback mode, hold **Ctrl** to drag the video.
- With the map focused, use the arrow keys to fine-tune the view. Hold a key to keep moving. You can reverse immediately at an edge. Releasing the button, pressing **Esc**, changing tabs, losing focus or hiding F7 ends a drag.
- A thumbnail appears once a paused frame settles. During playback, seeks and frame updates, while viewing the reference alone, or when a thumbnail is unavailable, use the position guide. During a comparison, the map keeps an existing thumbnail only if it matches the current frame.

### Switch between two details {#saved-views}

**Saved views** remember zoom and position only. For example, you can follow a lighthouse and a sailboat on the same frame.

1. Zoom to the lighthouse and click **+ Save current view**. The card shows a box, a location and a zoom level.
2. Find the sailboat on the map and click the remaining **+ Save current view** button. The card that matches the current view has a highlighted border.
3. Click **Next**, then alternate between the two cards. Both details now show the new frame. You can also switch views while playback continues.
4. To update a card, frame the new detail and choose **••• → Replace with current view** beside the card. To free a slot, choose **Remove view**.

The **Picture** menu offers **Save to View 1**, **Go to View 1** and the corresponding commands for View 2. Removing View 1 leaves the shortcut for View 2 intact. All four commands are unassigned by default. Search for “Saved views” in **F5 → Shortcuts** to assign keys.

After rotation or resizing, the player restores the saved point within the current picture bounds. Saving and recalling are disabled during drags, selections, zoom animations and full-frame previews. **R** keeps both views. Changing files, stopping or exiting clears them. Saving and recalling preserve the A–B loop and both undo histories. If the framing changes, pin a new reference.

### Zoom to a selection and undo it {#zoom-to-selection}

Choose **F7 → Picture → Zoom to area** or **Picture → Zoom to Selection**. When the crosshair appears, drag from one corner to the opposite corner in the video. The dashed outline excludes black bars. Release to center and enlarge the selection while keeping its proportions. Even at 8× you can select another detail to recenter it.

- Each command handles one selection, then the previous mouse mode resumes. Press **Esc** to cancel. Changing focus or resizing the video area also cancels.
- After a valid selection, click **Undo zoom** or choose **Picture → Undo Selection Zoom** to restore the previous view. Only the last effective selection can be undone. A click, a selection on a black bar or an unchanged view preserves that history. Changing files, stopping or restarting clears it.
- **Undo Last Seek** changes playback time independently. The two selection commands start without shortcuts. Canceling a selection keeps a pinned reference. Undoing a zoom leaves an invalidated reference cleared.

### Preview the full frame {#hold-full-view}

Click **Preview full frame** to see the whole picture at its current rotation. A white outline shows the previously visible area. Click **Return to view** or press **Esc** to restore your zoom and position. For a quick look, hold the button and release it to return. With the button focused, you can also hold Space.

The outline is hidden if the whole picture was already visible. Switching tabs, losing focus or hiding F7 ends the preview. A zoom or pan during preview starts from the original view. Playback and pause state stay unchanged.

Search for “Preview full frame” under **F5 → Shortcuts** to assign a key to **Hold for Full Frame**. Hold it in the video area and release it to return. The command is unassigned by default.

### Pin a reference frame {#reference-frame}

1. Pause at the start of a movement and frame the detail. Choose **F7 → Picture → Frame comparison → Pin current frame**. A thumbnail and timestamp identify the pinned frame.
2. Click **Next** or **Previous**, then switch between **Reference** and **Current**. Clicking the selected display again keeps it selected. The **Picture → Reference Frame** menu also offers reference commands.
3. **Replace** uses the player's current frame. **Clear** returns to the current frame and collapses the choices.

Stepping, seeking and previewing the full frame switch to the current picture. You can select the reference again if the framing is unchanged. If zooming, panning, rotating or resizing changes the view, follow the prompt to pin a new reference. Changing files, stopping or exiting clears the reference.

### Slide to Compare {#slide-to-compare}

Pin a frame, step forward and wait for the paused picture to settle. Click **Slide to compare**. The reference appears on the left and the current frame on the right, with their timestamps above. Drag the divider right to reveal more of the reference. After clicking the handle, press **Left** or **Right** to move it by one physical pixel.

Choose **Current** or **Reference** to leave the comparison. While dragging, press **Esc** to stop at the current position and press it again to return to the current frame. The menu command and a custom shortcut also toggle comparison off. Resuming playback exits comparison and keeps the reference if the framing stays the same.

[Save or copy the current view](./settings.md#copy-viewport) to join the frames at the divider, without timestamps, handles or outlines. **Ctrl+S** always saves the player's complete current frame.

### When zoom and pan are unavailable

If the graphics device cannot allocate a video texture, Zopana tries a lower resolution so you can keep zooming and panning. If every size fails, the player shows the full picture centered at 1× and disables framing controls. Screenshots still work. Zopana retries when you reopen the file, the video dimensions change, or the renderer recovers. You can select a new detail after recovery.

## Rotate the picture {#video-rotation}

In **F5 → Picture and Window → Rotation and Framing**, select **Automatically rotate landscape videos 90° clockwise** and click **Apply** or **OK**. The player uses the file’s orientation to identify landscape videos, then adds your manual angle. Portrait and square videos skip the automatic rotation.

Open **Picture → Extra Rotation** or the video context menu to rotate clockwise, rotate counterclockwise, or reset the angle. Over the video, press **Alt+K** to rotate 90° clockwise, **Alt+Shift+K** for 90° counterclockwise, or **Alt+Ctrl+K** to reset extra rotation to 0°. The extra angle is relative to the file's own orientation. The menu and on-screen display show that angle.

Rotation keeps the zoom and point of interest, adjusting the position if needed to keep part of the picture visible. **R** resets framing to a centered 1× view. The rotation reset sets the extra angle to 0°. Subtitles scale with the picture and may be cropped when you zoom in. The angle persists across files and restarts and can be set before playback. [Picture and window settings](./settings.md#video-and-window)
