# Quick start

zopana offers an offline installer and a portable ZIP for Windows 11 x64. Download the matching `.sha256` file to verify either package. [Build from source](./development/build.md) · [Create release packages](./development/packaging.md)

## Use the installer

Run `zopana-windows-x64-setup-<version>.exe`, follow the setup wizard, and open zopana from the Start menu. Setup installs for the current user under `%LOCALAPPDATA%\Programs\zopana` by default. To verify the installer, use `Get-FileHash` as shown below with the EXE and compare the result to its `.exe.sha256` file.

To upgrade, run the newer installer. To uninstall, find zopana under **Settings → Apps → Installed apps**. The installer and portable editions share settings and playback history for the current Windows user. Uninstalling keeps that data.

## Verify and extract the ZIP

Open PowerShell in the folder containing both files. Compare the value in the `Hash` column with the checksum in the `.sha256` file.

```powershell
Get-FileHash -Algorithm SHA256 .\zopana-windows-x64.zip
```

Extract the entire ZIP and double-click `zopana-windows-x64\zopana.exe`. The package includes Qt plugins, libmpv, and the VC++ x64 runtime. Keep the extracted folder together when moving the player.

## Play your first video

1. Click **Open File** (打开文件) or press **Ctrl+O** and choose a local video. Playback starts automatically.
2. Click **Pause** (暂停) and check that the top bar shows **Zoom and Pan** (缩放拖动). Scroll up over the video to zoom in or down to zoom out. Hold the left mouse button to drag the picture at any zoom level.
3. Click **Fit to Window** (恢复适窗) or press **R** over the video to see the full picture. Switch to **Normal Playback** (常规播放) to use the mouse wheel for volume.

Press **F1** for current shortcuts and **F5** for Settings (设置). Playback history starts off. Open **Playback → History and Resume** (播放 → 历史与续播) in Settings to remember recent files and resume positions. [Playback history](./guide/settings.md#resume-playback) · [Mouse modes](./guide/zoom-and-pan.md) · [Playback and full screen](./guide/playback.md)
