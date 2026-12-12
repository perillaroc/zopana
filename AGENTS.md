# Repository Guidelines

## Project Structure & Module Organization

Zopana is a Windows x64 video player built with C++20, Qt Widgets, and libmpv. The Git checkout is `repo/zopana/` in the development workspace. Run commands from the checkout root unless stated otherwise.

- `src/main.cpp` starts the app. `src/app/` coordinates the session. Keep playback, video rendering, queue rules, settings storage and capture in their respective modules. `src/ui/` groups actions, controls, dialogs, playlist views and window behavior. See [source layout](docs/development/reference.md).
- Register app sources in `src/CMakeLists.txt`. Use `src/`-relative includes across directories and bare header names within one directory. Pass UI dependencies explicitly. Keep widget `objectName` values stable for GUI tests.
- `resources/player.qrc` registers Lucide icons. `docs/` contains the VitePress site; `packaging/` contains the Windows packager and license notices.
- `tests/headless/` covers unattended checks. `tests/gui/` covers checks that need a Windows desktop, with physical acceptance in `tests/gui/manual/`. Fixture generators live in `tests/fixtures/` and media in the workspace’s `test-media/`.

## Build, Test, and Development Commands

Use VS 2022 x64 Developer PowerShell with CMake and Ninja. Set `$qt` and `$mpv` to the Qt 6.11.3 MSVC x64 kit and libmpv 0.42.0 SDK using the [build guide](docs/development/build.md).

```powershell
$build = 'build/dev'
cmake -S . -B $build -G Ninja -DCMAKE_CXX_COMPILER=cl -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qt" "-DMPV_ROOT:PATH=$mpv"
cmake --build $build --target zopana
```

- Run `& "$build/zopana.exe"` after setting the Qt runtime paths from the build guide.
- From the workspace root, `./build-portable.ps1` builds a portable ZIP and SHA-256 checksum under `build/portable-dist/`.
- In `docs/` with Node.js 22, run `npm.cmd ci`, then `npm.cmd run docs:dev` to preview or `npm.cmd run docs:build` to build the site.

## Coding Style & Naming Conventions

Use four spaces, UTF-8, and LF line endings (CRLF for `.cmd` and `.bat`). Use PascalCase types (`PlaylistModel`), camelCase methods (`openFile`), trailing underscores for class data members (`path_`), and lowercase `.cpp`/`.h` pairs (`playlistmodel.cpp`). Match adjacent code; no formatter or linter is configured.

## Testing Guidelines

Add regression cases by feature under `tests/headless/` or `tests/gui/` and register their CTest entry in `tests/CMakeLists.txt`. Configure with `-DBUILD_TESTING=ON`. CI builds `tests_headless`, packages the application, then runs `ctest --test-dir $build -L headless --output-on-failure`. Run the GUI label on an unlocked desktop with the media fixtures. See the [test guide](tests/README.md) and [packaging guide](docs/development/packaging.md).

## Commit & Pull Request Guidelines

Use Gitmoji shortcodes and imperative subjects, such as `:bug: Fix window size restoration` or `:memo: Update the build guide`. In PRs, describe the behavior change, report validation results, link relevant issues, and include screenshots for visible UI changes. Keep generated builds, SDKs, and local settings out of commits.
