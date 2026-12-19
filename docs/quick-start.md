# 快速开始

zopana 提供适用于 Windows 11 x64 的离线安装包和便携 ZIP，可以一并下载对应的 `.sha256` 文件。有项目源码时，也可以[构建播放器](./development/build.md)或[制作发布包](./development/packaging.md)。

## 使用安装包

双击 `zopana-windows-x64-setup-<版本>.exe`，按向导提示安装，再从开始菜单打开 zopana。安装只对当前用户生效，默认目录为 `%LOCALAPPDATA%\Programs\zopana`。校验安装包时，用下方的 `Get-FileHash` 命令计算 EXE 的 SHA-256，并与对应的 `.exe.sha256` 核对。

运行较新的安装包即可覆盖升级。在 Windows 的「设置 → 应用 → 已安装的应用」中可以卸载 zopana。安装版和便携版共用当前 Windows 用户的偏好和播放历史，卸载会保留这些数据。

## 校验并解压

在两个文件所在的目录打开 PowerShell，运行下面的命令。核对 `Hash` 一列与 `.sha256` 文件中的校验值。

```powershell
Get-FileHash -Algorithm SHA256 .\zopana-windows-x64.zip
```

完整解压 ZIP，双击 `zopana-windows-x64\zopana.exe`。Qt 插件、libmpv 和 VC++ x64 运行库随包提供，移动播放器时请保留整个解压目录。

## 选择界面语言 {#language}

播放器按系统语言偏好顺序选择支持的语言，未匹配时显示英文。按 **F5** 打开 **语言 / Language**，选择 **跟随系统**、**English** 或 **简体中文**。点击 **确定** 后重启 zopana。[界面语言和轨道偏好](./guide/settings.md#language)

## 播放第一段视频

1. 点击 **打开文件** 或按 **Ctrl+O**，选择一个本地视频。文件打开后会自动播放。
2. 点击 **暂停**，确认顶栏显示 **缩放拖动**。在视频区向上滚动放大，向下滚动缩小。任意倍率下都可以按住左键拖动画面。
3. 点击 **恢复适窗** 或在视频区按 **R**，回到完整画面。切换到 **常规播放** 后，视频区滚轮用于调节音量。

按 **F1** 可以查看当前快捷键，按 **F5** 打开设置。播放历史默认关闭，可在「播放 → 历史与续播」开启。[播放历史](./guide/settings.md#resume-playback) · [两种鼠标模式](./guide/zoom-and-pan.md) · [播放与全屏](./guide/playback.md)
