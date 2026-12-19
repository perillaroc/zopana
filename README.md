<img align="right" src="resources/brand/zopana.svg" alt="zopana logo" width="80" height="80">

# zopana

English · [简体中文](README.zh-CN.md)

[![Latest GitHub release](https://img.shields.io/github/v/release/perillaroc/zopana)](https://github.com/perillaroc/zopana/releases/latest)
![Windows 11 x64](https://img.shields.io/badge/Windows-11%20x64-0078D4)
[![Windows CI status](https://github.com/perillaroc/zopana/actions/workflows/ci.yml/badge.svg?branch=main&event=push)](https://github.com/perillaroc/zopana/actions/workflows/ci.yml)
[![Netlify deploy status](https://api.netlify.com/api/v1/badges/7c9edead-41ad-4d7f-a56a-5513faa03346/deploy-status)](https://app.netlify.com/sites/zopana/deploys)
[![Apache 2.0 license](https://img.shields.io/github/license/perillaroc/zopana)](LICENSE)

zopana is a local video player for Windows. Zoom in on the area under your pointer and drag the picture to see details.

Project documentation: <https://zopana.netlify.app/en/>

## Features

- **Framing and comparison.** Zoom from 0.1× to 8× and pan at any zoom level. Rotate the picture, briefly view the full frame, or pin a reference frame to compare it with the current picture.
- **Playback controls.** Seek in three step sizes, step forward or backward one frame at a time, adjust playback speed, loop an A–B segment, and set intro and outro skip durations.
- **Screenshots and clipboard.** Save the full video frame, save the current view with visible subtitles, or copy the current view to the clipboard.
- **Local playlists.** Add files in batches or import a folder, search and sort the queue, and use repeat or shuffle. Import and export local `.m3u8` playlists.
- **Audio and subtitles.** Switch tracks, load external subtitles or automatically match subtitle files, and adjust subtitle size and audio or subtitle delay.
- **Playback history.** Enable playback history in settings to remember recent files and resume from saved positions.

## Installation

[Download the latest release](https://github.com/perillaroc/zopana/releases/latest) from GitHub and choose the installer or portable ZIP under **Assets**. Both packages run on **Windows 11 x64** and include the required runtime libraries.

- **Installer.** Run `zopana-windows-x64-setup-<version>.exe` and open zopana from the Start menu. Setup installs for the current user without administrator rights.
- **Portable ZIP.** Extract all of `zopana-windows-x64.zip` and double-click `zopana-windows-x64\zopana.exe`. Keep the extracted folder together when moving the player.

The interface follows your system language preferences and defaults to English if there is no match. To switch between English and 简体中文, press **F5**, choose **语言 / Language**, save your choice and restart zopana.

Download the matching `.sha256` file to verify the package.

## Development

zopana uses C++20, Qt Widgets, and libmpv. Build it on Windows x64 with Visual Studio 2022, CMake, and Ninja. CI runs the headless regressions. The GUI suite runs on an unlocked Windows desktop. [Build instructions](docs/en/development/build.md) · [Running the tests](tests/README.md)

## License

zopana's own source code is licensed under the Apache License 2.0 (`Apache-2.0`). Third-party components are distributed under their respective licenses. [License](LICENSE) · [Third-party licenses and sources](packaging/notices/SOURCES.txt)
