# Repository Guidelines

## Project Structure

Zopana is a Windows x64 video player built with C++20, Qt Widgets, and libmpv.

- `src/main.cpp` starts the player. `src/app/` coordinates playback sessions and window restoration.
- Keep libmpv calls in `src/playback/`, rendering in `src/video/`, queue logic in `src/playlist/`, and widget behavior in `src/ui/`. See the [module guide](docs/en/development/reference.md).
- Register sources in `src/CMakeLists.txt`. The player and C++ tests share `zopana_core`. Register icons in `resources/player.qrc`.
- `packaging/` contains Windows release scripts and license notices. Keep Chinese pages in `docs/` synchronized with their English counterparts in `docs/en/`.

## Build and Run

Use VS 2022 x64 Developer PowerShell 7 with CMake, Ninja, Qt Test, and Python 3. Set `$qt` and `$mpv` to the [Qt 6.11.3 MSVC x64 and libmpv 0.42.0 SDK paths](docs/en/development/build.md).

From the repository root, enable tests, build the Release player, and launch it.

```powershell
$build = 'build/dev'
$env:PATH = "$qt\bin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$qt\plugins\platforms"
cmake -S . -B $build -G Ninja -DCMAKE_CXX_COMPILER=cl -DCMAKE_BUILD_TYPE:STRING=Release `
    "-DCMAKE_PREFIX_PATH=$qt" "-DMPV_ROOT:PATH=$mpv" -DBUILD_TESTING=ON
cmake --build $build --target zopana
& "$build/zopana.exe"
```

## C++ Style and Naming

Use four spaces, UTF-8, and LF. No formatter or linter is configured. Use PascalCase types (`PlaylistModel`), camelCase methods (`setCurrent`), trailing underscores for private fields (`items_`), and lowercase file pairs (`playlistmodel.h`, `playlistmodel.cpp`).

Include local headers by filename and other modules relative to `src/`, such as `#include "playback/player.h"`. Keep widget `objectName` values stable for GUI tests.

## Testing

Add regression cases under `tests/headless/` for unattended checks or `tests/gui/` for real windows, input, and rendering. Register them in `tests/CMakeLists.txt` using names like `headless.playlist.model` or `gui.playback.seek`.

Add FFmpeg to `PATH` for the metadata worker. Run headless checks without packaging.

```powershell
cmake --build $build --target tests_headless
ctest --test-dir $build -L headless -LE packaging --output-on-failure
```

Both full suites require the [portable ZIP](docs/en/development/build.md#tests). After packaging, omit `-LE packaging` to match CI's headless run. For GUI tests, build all targets with `cmake --build $build`, [prepare media fixtures](tests/README.md), and run `ctest --test-dir $build -L gui -j 1 --output-on-failure` on an unlocked desktop.

## Commits and Pull Requests

Start with a Gitmoji shortcode and an imperative English subject, such as `:bug: Fix playback gestures and folder drop feedback`. Use optional bullets for details.

Describe the behavior change, link relevant issues, report tests run and any gaps, and include screenshots for visible UI changes.
