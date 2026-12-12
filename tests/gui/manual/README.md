# Windows 人工发布验收

在干净的 Windows 11 x64 系统或虚拟机中保留系统原生 PATH。复制便携 ZIP、随包 SHA-256 文件和基础素材中的 `motion-1080.mp4`。复制下列两个脚本，并保留相对目录结构。

- `tests/gui/packaging/check-windows.ps1`
- `tests/headless/packaging/archive.ps1`

核对 SHA-256 与交付记录一致，从包含 ZIP 的目录运行。

```powershell
$expected = ((Get-Content .\zopana-windows-x64.zip.sha256 -Raw).Trim() -split '\s+')[0]
& .\tests\gui\packaging\check-windows.ps1 -Archive .\zopana-windows-x64.zip -ExpectedSha256 $expected -Fixture .\motion-1080.mp4
```

按提示确认播放、窗口、输入、截图和设置。验收结果在脚本输出的目录中，`result.json` 保存逐项判定，`modules.csv` 保存 DLL 加载路径，`metadata-worker.jsonl` 保存同一 EXE 读取测试片的结果。完整确认后记录为 `INDEPENDENT_PASS`。自动化的 `gui.packaging.startup` 记录为 `HOST_STARTUP_ONLY`。

如环境具备第二块物理屏幕和中文输入法，再补做以下检查并记录屏幕分辨率、各自的 Windows 缩放和设备类型。

- 用真实鼠标在两种模式下分别单击和双击视频区。核对单击保持播放状态，双击暂停或继续播放且保持全屏状态。确认拖动后失焦不会触发播放或定位。
- 在缩放拖动模式下，从 1× 向下滚到 0.1×，从画面或黑边开始拖动，核对横向和纵向均可平移。按 R 确认回到 1× 居中。切到常规播放，用 Ctrl+滚轮缩放、Ctrl+左键平移，拖动中先松开 Ctrl 应继续平移。单独按住左键应仍能拖动窗口。
- 在打开文件和设置文本框中完成中文预编辑、候选选择和上屏。核对视频区快捷键未触发。关闭输入框后，用数字小键盘 +、−、Enter 验证缩放及全屏。
- 把独立列表和主窗口分别移到两块不同 DPI 的屏幕。切换全屏、停靠/独立，关闭并重启，然后断开列表所在屏幕。核对选中项和可见窗口位置，确认始终只有一个播放器。
- 在听得到音调的音量下播放合成素材，持续至少 10 秒做指针缩放和拖动。确认听感连续，记录所用输出设备。
