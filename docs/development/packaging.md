# Windows 打包与发布验收

## 制作 Windows x64 便携包

在 VS x64 开发终端完成 [Release 构建](./build.md#build-player)后，使用相同的 Qt kit 和 libmpv SDK 运行打包脚本。下面的命令沿用构建时设置的 `$build`、`$qt` 和 `$mpv`，每次使用新的输出目录。

```powershell
$dist = Join-Path $PWD ('build\package-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
& .\packaging\package-windows.ps1 -BuildDir $build -QtRoot $qt -MpvRoot $mpv -OutputDir $dist
```

播放器译表和 Qt Base 简中译表已嵌入可执行文件。部署 Qt 时保留 `--no-translations`。随包提供双语 `README.txt`、Qt Translations 许可和 SPDX 清单。`gui.packaging.languages` 仅保留系统 PATH，分别使用英文、简中隔离配置启动解压后的播放器并检查控件。

脚本用 `windeployqt` 部署 Qt 和平台插件，从指定 SDK 复制 libmpv，并从 VS 的 x64 可再发行目录复制 VC++ 运行库。输出 `zopana-windows-x64.zip` 和 `zopana-windows-x64.zip.sha256`。随包的 `README.txt` 提供启动和控制说明，`LICENSE` 收录 zopana 自有源码的 Apache 2.0 许可证。`notices/manifest.json` 记录除清单自身外每份文件的字节数与 SHA-256。校验、解压和启动步骤见[快速开始](../quick-start.md)。

## 制作离线安装包

配置 Release 构建时传入 `-DZOPANA_VERSION:STRING=0.1.0`，再按上节生成便携包。用 Inno Setup 7 的命令行编译器打包同一个 `zopana-windows-x64` 目录：

```powershell
& .\packaging\package-installer.ps1 -PackageDir (Join-Path $dist 'zopana-windows-x64') `
    -InnoSetupCompiler 'C:\Program Files\Inno Setup 7\ISCC.exe'
```

安装器从 `zopana.exe` 读取版本，并在同一输出目录生成 `zopana-windows-x64-setup-0.1.0.exe` 及其 `.sha256` 文件。安装包包含全部应用文件和依赖，安装时无需联网。

## 通过 GitHub 发布

分支推送和 Pull Request 会触发 CI。工作流在 Windows Server 2022 上构建并预检便携包，再编译安装包。ZIP、安装 EXE 和各自的 SHA-256 可从 Actions 页面的 `zopana-windows-x64` 产物下载。

推送 `vX.Y.Z` 格式的标签会触发 Release。它使用标签中的版本号构建程序和安装器，并用仓库提供的 `GITHUB_TOKEN` 发布两个包和校验文件。提交并推送工作流后，在要发布的提交上创建并推送标签。

```powershell
git tag -a v0.1.0 -m "v0.1.0"
git push origin v0.1.0
```

## 在独立 Windows 上验收

在干净的 Windows 11 x64 安装或虚拟机中保留系统原生 PATH。准备 ZIP、校验文件和 `tests/gui/manual/README.md` 所列的验收工具。脚本会核对 ZIP 和包内清单，将包解压到含中文和空格的目录，检查 Qt 和 libmpv 的实际加载路径，再以同一 EXE 的独立工作入口读取测试片的时长和分辨率。图形界面使用单独的验收配置目录，并由操作人验证播放、输入、独立列表、截图和设置。

在普通 64 位 PowerShell 中运行下面的命令，逐项操作播放器并在终端确认。`result.json` 记录系统、文件哈希和结果，`modules.csv` 记录加载的 DLL，`metadata-worker.jsonl` 保留探测回执。开发机上的 `-StartupOnly -Fixture <有声视频>` 可以复核这些自动项目，结果会标明仅在宿主机启动。

```powershell
$expected = ((Get-Content .\zopana-windows-x64.zip.sha256 -Raw).Trim() -split '\s+')[0]
& .\tests\gui\packaging\check-windows.ps1 -Archive .\zopana-windows-x64.zip -ExpectedSha256 $expected -Fixture .\motion-1080.mp4
```

验收安装版时，在干净的 Windows 11 x64 上用普通账户安装旧版，通过开始菜单启动并播放测试片。保存一项偏好并开启播放历史，再用新版覆盖安装。确认安装路径未变，程序和「已安装的应用」里的版本已更新，偏好和历史仍可读。最后卸载，确认程序文件、开始菜单快捷方式和卸载项已清除，设置和播放历史仍可由便携版读取。

## 第三方依赖与许可

功能图标来自 Lucide。完整的 ISC 与 Feather MIT 许可可在应用内通过「帮助 → 关于 zopana → 第三方许可」查看，随包副本位于 `notices/lucide-LICENSE.txt`。

包内 `notices/SOURCES.txt` 列出依赖版本、源码和构建来源，同目录收录 libmpv SDK 的许可、Qt 的 LGPLv3/GPLv3 文本和两份 Qt 组件 SPDX 清单。对外发布前需核对第三方组件的分发材料。
