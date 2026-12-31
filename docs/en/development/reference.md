# Source and configuration reference

## Settings and history files {#settings-files}

The application and organization identifiers are both `zopana`. Qt selects the locations for the current Windows user. The portable build uses the same locations.

| File | Location |
| --- | --- |
| Settings | `QStandardPaths::AppConfigLocation/settings.ini` |
| Playback history | `QStandardPaths::AppLocalDataLocation/history.json` |

`settings.ini` uses schema version 2. When loading earlier versions, the player uses valid existing values and falls back to defaults for missing or invalid fields. The first successful save of an older configuration writes `schemaVersion=2`. A higher existing version number and unknown fields are preserved. Valid custom bindings take priority over conflicting regular defaults. Explicitly cleared bindings are preserved.

Applying settings merges edited fields with current runtime preferences and atomically replaces the INI file. Runtime preference changes are batched and saved after about 700 ms, with a final save at normal shutdown. Zoom and pan apply to the current session. Saving the configuration removes the framing fields from older versions. The two saved views hold only zoom and position for the current video. Opening another file or stopping clears them. Views and map images stay out of settings and playback history. A separate worker writes the history JSON. If saving fails, the player shows a notice and playback can continue. [Settings and history controls](../guide/settings.md)

The field names use the QSettings `group/key` format.

| Preference | Fields | Defaults |
| --- | --- | --- |
| Seek steps | `playback/seekSmallSeconds`, `playback/seekMediumSeconds`, `playback/seekLargeSeconds` | 5, 30, and 60. Each accepts whole seconds from 1 to 3600. |
| Skip switches | `skip/enabled`, `skip/introEnabled`, `skip/outroEnabled` | All `false`. |
| Skip durations | `skip/introSeconds`, `skip/outroSeconds` | Both `0`. Each accepts whole seconds from 0 to 86400. |
| Speed and pitch correction | `playback/speed`, `playback/pitchCorrection` | `1`, `true`. |
| Volume and mute | `audio/volume`, `audio/muted` | `100` (0–100 percent), `false`. |
| Repeat and shuffle | `playback/repeatMode`, `playback/shuffleEnabled` | `none`, `false`. Repeat accepts `none`, `one`, or `all`. |
| Last playlist sort | `playlist/sortField`, `playlist/sortDirection` | `fileName`, `ascending`. The sort criteria are saved. Queue paths, row order, and metadata are in memory. |
| Subtitle visibility and audio and subtitle delays | `tracks/subtitleVisible`, `tracks/audioDelay`, `tracks/subtitleDelay` | `true`, `0`, `0`. Delays are in seconds. |
| Interface language | `ui/language` | `system` follows system preferences, `en` selects English, `zh-CN` selects Simplified Chinese. The selection takes effect at startup. |
| Subtitle scale and track languages | `tracks/subtitleScale`, `tracks/audioLanguages`, `tracks/subtitleLanguages` | `1` (0.5–2) and two empty strings. Languages use comma-separated codes. |
| Regular window geometry and maximized state | `window/normalGeometry`, `window/maximized` | Empty rectangle (positioned by the app), `false`. |
| Main window Always on Top mode | `window/topmostMode` | Defaults to `off`. Other values are `always`, `playing`, and `fullscreen`. A missing or invalid mode falls back to the legacy `window/alwaysOnTop` flag. Only `always` writes `true` to that flag. |
| Playlist layout and geometry | `playlist/detached`, `playlist/visible`, `playlist/dockWidth`, `playlist/normalGeometry` | `false`, `false`, 320 logical pixels, empty rectangle. |
| Rotation and fit-on-open | `video/userRotationDeg`, `video/autoRotateLandscape`, `video/resetViewOnOpen` | `0`, `false`, `false`. The extra angle accepts 0, 90, 180, or 270. |
| Window size based on video scale | `window/sizePolicy`, `window/lastVideoScale` | `lastGeometry`, `1`. Other policies are `videoScale` and `fitWorkArea`. Scale accepts 0.5, 1, 1.5, or 2. |
| Mouse mode | `input/standardMode` | `false` (Zoom and Pan). |
| Shortcuts | `shortcuts/<action ID>` | Use the action's default when no override exists. |
| Capture directory | `capture/directory` | The `zopana` subfolder under Windows Pictures. |
| Playback history and resume policy | `history/enabled`, `history/resumePolicy` | `false`, `0` (ask). `1` always resumes and `2` starts from the beginning. |

## Decoder threads on playlist replay {#replay-threads}

Zopana uses software decoding. On first open, libmpv chooses the decoder thread count. Each playlist entry keeps its last confirmed picture dimensions in memory. When the longer side is at most 1280 pixels, the shorter side at most 720, and Qt reports more than eight available logical processors, replaying the entry passes `vd-lavc-threads=8` to that file's `loadfile` command. This limits memory growth during repeated switches. In all other cases libmpv chooses the count. A detected change to the file version clears the dimensions. Settings and history files omit them.

## Playback diagnostics {#playback-diagnostics}

Use `PlayerActions::bindButton` to assign a default action to a tool button. Setting its popup mode first prevents Qt 6.11.3 from adding connections to `QAction::changed` as the action state changes. Buttons with menus keep their own popup modes. The main window regression test updates actions repeatedly and checks that the number of signal receivers stays constant.

Process private bytes can still grow during repeated file switches. Compare holding, reopening and switching files with `tests/gui/benchmarks/switch_memory.py`. Use `wgl_memory.py` to isolate the effects of drawing and thread creation. For a single-swap control, record whether `SwapBuffers` ran during warmup and at the midpoint. One swap can affect several later batches of threads. In the player, report growth per confirmed load and the memory left after pausing and teardown. Measured heap allocations, working set and private bytes overlap, so keep them separate.

A paused file can miss its first frame if libmpv times out before the window handles an update. Once the new output and view are valid, a missing frame prompts `Player` to check `frame-drop-count` asynchronously. The widget requests a redraw only for a confirmed presentation drop with the same playback identity and transform. See the `stalledOpen` case in `gui.playback.rotation`. Its `dropEvents` list records missing frames, property requests, replies and transform versions. Only requests still awaiting a reply count as outstanding.

At the start of a wheel animation, compute the first zoom step for the next paint. Keep the same anchor and target scale. If the zoom notice expires during a pan, hide it with the next view update. A 32 ms timer handles a stationary pointer. A new message cancels the pending dismissal. For selections and full-frame previews, draw the translucent dark stroke in short bands to reduce the cost of starting Qt raster workers for thin lines. Draw the white stroke in one pass to keep the dash pattern continuous.

The standalone presentation study uses software decoding on both sides. It compares the default QOpenGLWidget with a QRhiWidget using offscreen OpenGL and D3D11. Only the separate test build enables this path. It requires matching Qt private headers. In short runs, verify the clip, frame number and full RGB image. Then disable readback and use the same clock for idle, reopen and alternating loads. Report startup memory, late growth, GPU memory, CPU time and submission latency separately. Exclude fallback runs. Qt submission signals cannot establish physical display time. For slow loads, run a separate pass with `-TraceLoads` to track command submission, file readiness, window submission and the main event loop heartbeat. Use `-EventLoop` to measure without Qt Test polling before submission or `-TraceEngine` to match events from an independent client by playlist entry. See `tests/gui/presentation/README.md` in the source tree for commands and fault injection.

`tests/gui/benchmarks/stalls.py` traces input, painting and buffer swaps for each action. With `--phases`, the F7 navigator records the outline, settling time, scaling and readback, queue delay and painting separately. Divider timing still ends at the requested column. Follow that same input through composition and swap to inspect later delays. Incidents at the two endpoints may overlap. Separate paused and playing visits and keep the source and cadence identical for reopen and idle controls.

When comparison starts, the handle can paint after the target column. Run `tests/gui/benchmarks/comparison_events.py` on a completed inspection trace with paint phases to time reference display, comparison activation and four boundary actions through window submission. Add `--drag` to compare adjacent drag submissions using the basic inspection events. It separates the change in input cadence from changes in painting and composition. This mode works without `--phases`. When exporting a comparison, the diagnostic summary records GUI task submission and worker file preparation in `saveSchedule`. These intervals can overlap.

Use `tests/gui/benchmarks/decoded_planes.py` to compare FFmpeg software decoding with D3D11 download on the same constant-rate fixture. Both paths use NV12 or P010 before hashing each frame. This check does not cover player output, subtitles or framing.

`decoder_campaign.py` compares software decoding with D3D11 copy-back in dedicated test executables. The player keeps its software default. Verify `hwdec-current` and report fallbacks and unknown paths separately. Use the same clip for software pairs, hardware pairs and mixed pairs. Keep failed attempts. When the tests can run again, repeat both sides of a pair. See `tests/gui/benchmarks/README.md` in the source tree for commands.

## Updating translations {#translations}

Write interface strings in English. Use `tr()` in a QObject with `Q_OBJECT`, `QCoreApplication::translate()` with a stable context in free functions, and `QT_TRANSLATE_NOOP` for static tables. Keep identifiers and shortcut scopes independent of translated text. Use `%n` for item counts.

Run `cmake --build $build --target update_translations` and edit the catalogs in Qt Linguist. `translations/zopana_zh_CN.ts` contains Simplified Chinese translations. `translations/zopana_en.ts` contains English plural forms only. Commit both catalogs with the changes. Build the player and run the `i18n` tests. CI checks that extraction leaves the catalogs unchanged.

To add a language, register its preference key, matching rules, original name and resource in `UiTranslations`, `SettingsStore`, the settings dialog and CMake. Add the application catalog, check the Qt standard widget catalog and test both startup and switching.

## Source layout

The root `CMakeLists.txt` configures the executable, Qt, libmpv and optional tests. The application and C++ tests link the same `zopana_core` static library. Register new sources in the corresponding group in `src/CMakeLists.txt`. Use a bare header name within a directory and a path relative to `src/` for cross-directory includes, such as `#include "playback/player.h"`.

| Path | Responsibility |
| --- | --- |
| `src/main.cpp` | Start the player and session or enter the internal playlist metadata worker mode. |
| `src/buildinfo.h` | Version information generated by CMake and shared by the About dialog and release tests. |
| `src/app/` | `SessionController` manages preferences and window restoration. `PlaybackSession` coordinates progress, resume, intro/outro skipping and playlist advancement on completion. |
| `src/playback/` | The libmpv lifecycle, async commands, per-file events and track state. |
| `src/video/` | Video input, OpenGL rendering, fit-to-window calculations, cursor anchoring and panning bounds. |
| `src/playlist/` | Queue model, playback order, media file recognition, playlist I/O, folder scans, sorting and metadata probes. |
| `src/capture/` | Full-frame and current-view screenshots, background encoding and capture version checks. |
| `src/settings/` | Preference defaults, merging edited fields, INI settings and JSON history storage. |
| `src/ui/` | Main window assembly, native Windows messages and theme support. |
| `src/ui/actions/` | Shared actions, key bindings, menu construction and painting. |
| `src/ui/controls/` | Playback bar, control window, track, subtitle and capture actions. |
| `src/ui/dialogs/` | Settings, About, Media Information, Go to Time and keyboard shortcut dialogs. |
| `src/ui/playlist/` | Panel, row presentation, docked and floating windows, action bindings and drag-and-drop imports. |
| `src/ui/window/` | Video overlays, resume prompt, fullscreen interaction, monitor placement and video-based sizing. |
| `tests/headless/` | Unattended storage, playback rules, playlist, asset and package checks. |
| `tests/gui/` | Desktop playback, input, rendering and packaged startup checks. `manual/` holds the operator checklist. |
| `tests/fixtures/` | Generators for the media used by the desktop tests. |
| `packaging/` | Windows portable packaging scripts, package instructions, and third-party sources. |

`MainWindow` assembles the UI. `buildPlayerMenus` returns references to dynamic submenus and `sessionUi()` supplies the components used by the session. Pass new dependencies explicitly. Tests can locate widgets by `objectName`. Keep queue rules in `PlaylistController` and view actions and synchronization in `PlaylistControls`.

See [Running the tests](./build.md#tests) for setup and CTest commands.

When sorting by file attributes or container metadata, `MetadataProbe` uses `QProcess` to launch the current executable and exchange JSON lines over two pipes. A sort reads one item at a time and reuses one worker process. Each container gets its own libmpv context, with audio and video output disabled, to read data during demuxing. Cancelling, a timeout, or exit terminates the worker. The next sort checks the canonical path, file size, and modification time before reusing an in-memory result.
