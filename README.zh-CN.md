<img align="right" src="resources/brand/zopana.svg" alt="zopana 图标" width="80" height="80">

# zopana

简体中文 · [English](README.md)

[![GitHub 最新版本](https://img.shields.io/github/v/release/perillaroc/zopana)](https://github.com/perillaroc/zopana/releases/latest)
![Windows 11 x64](https://img.shields.io/badge/Windows-11%20x64-0078D4)
[![Windows CI 状态](https://github.com/perillaroc/zopana/actions/workflows/ci.yml/badge.svg?branch=main&event=push)](https://github.com/perillaroc/zopana/actions/workflows/ci.yml)
[![Netlify 部署状态](https://api.netlify.com/api/v1/badges/7c9edead-41ad-4d7f-a56a-5513faa03346/deploy-status)](https://app.netlify.com/sites/zopana/deploys)
[![Apache 2.0 许可证](https://img.shields.io/github/license/perillaroc/zopana)](LICENSE)

zopana 是一款 Windows 本地视频播放器，可以放大鼠标指向的区域，拖动画面查看细节。

项目文档：<https://zopana.netlify.app/>

## 功能简介

- **画面取景与对照** 支持 0.1×–8× 缩放，任意倍率下都可拖动画面。还可旋转、临时查看全图，或固定参考帧与当前画面对照。
- **播放控制** 支持三档步长定位、前后逐帧、倍速、A–B 循环和按设定秒数跳过片头片尾。
- **截图与复制** 可保存完整视频画面或带可见字幕的当前取景，也可将取景复制到剪贴板。
- **本地播放列表** 支持批量添加文件和文件夹、搜索与排序、循环与随机播放，以及导入导出本地 `.m3u8` 片单。
- **音轨与字幕** 可切换音轨和字幕，加载或自动匹配外挂字幕，并调整字幕大小及音频、字幕延迟。
- **播放历史** 可在设置中开启播放历史，记住最近文件并从保存的断点继续播放。

## 安装

从 GitHub [下载最新版](https://github.com/perillaroc/zopana/releases/latest)，在 **Assets** 中选择安装版或便携版。两者均适用于 **Windows 11 x64**，运行库随包提供。

- **安装版**。运行 `zopana-windows-x64-setup-<版本>.exe`，从开始菜单打开 zopana。安装到当前用户，无需管理员权限。
- **便携版**。完整解压 `zopana-windows-x64.zip`，再双击 `zopana-windows-x64\zopana.exe`。移动播放器时请保留整个解压目录。

界面默认跟随系统语言，未匹配时显示英文。按 **F5**，在 **语言 / Language** 中选择简体中文或 English，保存后重启 zopana 即可切换。

可以下载对应的 `.sha256` 文件核对完整性。

## 开发

zopana 使用 C++20、Qt Widgets 和 libmpv，在 Windows x64 上用 Visual Studio 2022、CMake 和 Ninja 构建。无窗口回归在 CI 中运行，窗口回归使用已解锁的 Windows 桌面。[构建说明](docs/development/build.md) · [运行测试](tests/README.md)

## 协议

zopana 自有源码采用 Apache License 2.0（`Apache-2.0`）。第三方组件适用各自的许可。[许可证全文](LICENSE) · [第三方许可与来源](packaging/notices/SOURCES.txt)
