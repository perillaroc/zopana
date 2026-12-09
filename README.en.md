<img align="right" src="resources/brand/zopana.svg" alt="zopana logo" width="80" height="80">

# zopana

English · [简体中文](README.md)

[![Latest GitHub release](https://img.shields.io/github/v/release/perillaroc/zopana)](https://github.com/perillaroc/zopana/releases/latest)
[![Windows 11 x64](https://img.shields.io/badge/Windows-11%20x64-0078D4)](#installation)
[![Windows CI status](https://github.com/perillaroc/zopana/actions/workflows/ci.yml/badge.svg?branch=main&event=push)](https://github.com/perillaroc/zopana/actions/workflows/ci.yml)
[![Netlify deploy status](https://api.netlify.com/api/v1/badges/7c9edead-41ad-4d7f-a56a-5513faa03346/deploy-status)](https://app.netlify.com/sites/zopana/deploys)
[![Apache 2.0 license](https://img.shields.io/github/license/perillaroc/zopana)](LICENSE)

zopana is a local video player for Windows. Zoom in on the area under your pointer and drag the picture to see details.

[Website](https://zopana.netlify.app/en/) · [Releases](https://github.com/perillaroc/zopana/releases) · [Installation](#installation) · [User guide](docs/en/guide/playback.md)

## Features

- **Framing and comparison.** Zoom from 1× to 8×, rotate the picture, briefly view the full frame, or pin a reference frame to compare it with the current picture. [Zoom and pan](docs/en/guide/zoom-and-pan.md)
- **Playback controls.** Seek in three step sizes, step forward or backward one frame at a time, adjust playback speed, loop an A–B segment, and set intro and outro skip durations. [Playback and window controls](docs/en/guide/playback.md) · [Advanced playback](docs/en/guide/media.md)
- **Local playlists.** Add files in batches or import a folder, search and sort the queue, and use repeat or shuffle. Import and export local `.m3u8` playlists. [Files and playlists](docs/en/guide/playlist.md)
- **Audio and subtitles.** Switch tracks, load external subtitles or automatically match subtitle files, and adjust subtitle size and audio or subtitle delay. [Audio and subtitles](docs/en/guide/media.md)
- **Screenshots and clipboard.** Save the full video frame, save the current view with visible subtitles, or copy the current view to the clipboard. [Screenshots and settings](docs/en/guide/settings.md)
- **Playback history.** Enable playback history in settings to remember recent files and resume from saved positions. [Playback history](docs/en/guide/settings.md)

## Installation

Both packages run on **Windows 11 x64** and include the required runtime libraries. Download the package from **Assets** on GitHub Releases.

- **Installer.** Run `zopana-windows-x64-setup-<version>.exe` and open zopana from the Start menu. Setup installs for the current user without administrator rights.
- **Portable ZIP.** Extract all of `zopana-windows-x64.zip` and double-click `zopana-windows-x64\zopana.exe`. Keep the extracted folder together when moving the player.

Download the matching `.sha256` file to verify the package. [Install, verify, and uninstall](docs/en/quick-start.md)

## Usage

Click the folder icon in the playback controls to open a local video, or drag a video into the window.

On first launch, the mouse wheel zooms in or out around the pointer. Hold the left mouse button and drag to move the picture. Use the fit-to-window button to show the whole frame again.

Use the mouse mode button in the top bar to switch to normal playback, where the wheel adjusts volume. In either mode, double-click the video to pause or resume playback. [Mouse modes](docs/en/guide/zoom-and-pan.md)

## Development

zopana uses C++20, Qt Widgets, and libmpv. Build it on Windows x64 with Visual Studio 2022, CMake, and Ninja. [Build and run](docs/en/development/build.md) · [Packaging and release](docs/en/development/packaging.md) · [Playback validation (Chinese)](experiments/playback-controls/stage-6/README.md) · [Documentation development](docs/en/development/docs.md)

## License

zopana's own source code is licensed under the Apache License 2.0 (`Apache-2.0`). Third-party components are distributed under their respective licenses. [License](LICENSE) · [Third-party licenses and sources](packaging/notices/SOURCES.txt)
