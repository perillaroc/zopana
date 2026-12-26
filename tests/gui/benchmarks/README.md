# 播放性能对照

## 画面取景

使用[测试环境](../../README.md)中的 Release 构建和基础素材库，在已解锁的桌面串行运行。单独构建测量程序，每次使用新目录。`Revision` 填写构建这份程序时的提交，切换源码后比较旧程序时也沿用原值。

```powershell
cmake --build $build --target zopana_framing_trace
& ./tests/gui/benchmarks/run-framing.ps1 -BuildDir $build -FixtureDir $fixtures -QtRoot $qt -Revision (git rev-parse HEAD) -ReportDir "$build/reports/framing-1"
```

每次启动使用独立配置和静音的正式主窗，初始大小为 960 × 640 逻辑像素。分别暂停网格片、播放 4K 样片，并各测 F7 收起和显示「缩放与平移」页。保留 `environment.json` 中的构建标识、文件哈希与驱动信息，以及四个目录下的 `results.json`。比较前核对 Qt、libmpv、实际解码器、渲染器、刷新率、窗口 DPI、有效 DPR 和视频区物理尺寸。

每份报告包含以下输入和交换记录，时间以微秒为单位。

- 在中心输入 8 次滚轮事件，每次两格，事件之间让窗口处理 25 ms 消息，等待缩放达到 8×。`firstZoomUs` 从第一次输入计到取景首次变化，`settledZoomUs` 从最后一次输入计到达到 8×。
- 将取景移至距边界 39% 视频区宽度处，按住左键每步移动宽度的 1%，40 步后反向，事件之间处理 16 ms 消息。松手后短暂查看全图，200 ms 后恢复。实际输入间隔以 `trace.inputs` 为准，各项分别是时间、动作、逻辑坐标 x 和 y。
- `trace.changes` 只列出交换时取景有变化的画面，各项是时间、倍率以及画面矩形的 x、y、宽、高（物理像素）。`dragIntervalsUs` 为连续拖动的有效交换间隔。交换时间不代表显示器实际显示时间。
- `before` 和 `after` 在整段动作前后采样。分别相减得到呈现与解码丢帧增量，缺失或回退的计数不可作零处理。私有内存会受播放缓冲影响，重复运行后比较趋势。

## 4K 逐帧定位

单独运行逐帧扩展测量，在新输出目录保留原六个采样点及两个关键帧附近的对照。默认的 `gui.playback.frame_step` 仍只测六点。

```powershell
cmake --build $build --target zopana_playback_frames
& ./tests/gui/playback/run-frame-step.ps1 -Study -BuildDir $build -FixtureDir $fixtures -QtRoot $qt -ReportDir "$build/reports/steps-1"
```

使用原版 `motion-4k.mp4`。8.333333 秒和 16.666667 秒是该片开头之后的两个关键帧。每处用 FFprobe 时间戳选取前后各两帧，单独定位取得五帧的图像样本。分别从四个起点独立定位后退一步（`after-seek`），连续按四次后退键（`backward`），再按四次前进键（`forward`）。每次都等到上一操作结束。核对暂停、命令数量、时间戳和已交换图像的七行像素。

`4k-timings.json` 逐点记录按键到播放恢复事件、目标帧交换的时间差。向前逐帧可能不发生重新定位，没有对应恢复事件时省略这两项恢复时间。比较相同起点、相同方向的耗时，避免将交换通知当作桌面实际显示时间。

## 主窗口拖边缩放

在[测试环境](../../README.md)中单独构建 `zopana_resize_trace`。它复用播放器的主窗口和会话，使用新的配置和历史目录，静音启动。这个工具需要交互操作，默认构建和 CTest 不运行。以下示例在仓库根目录执行，沿用构建时的 `$build`、`$qt` 和 `$fixtures`。

```powershell
cmake --build $build --target zopana_resize_trace
$env:PATH = "$qt\bin;$env:PATH"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$qt\plugins\platforms"
$probe = "$build/zopana_resize_trace.exe"
& $probe "$build/reports/idle"
& $probe "$build/reports/grid" "$fixtures/grid.mp4" --paused
& $probe "$build/reports/playing" "$fixtures/motion-1080.mp4"
```

每次启动用一个不存在的输出目录。拖动左上角，约两秒内将 1120 × 720 DIP 缩至 840 × 520 DIP，再用两秒拉回。松手一秒后关闭窗口。换右下角重复。用相同的鼠标路径和录制参数交替比较基线与候选版，分别记录 Debug、Release 和显卡、刷新率、缩放。用未启用诊断的播放器复核结果。

关闭窗口后检查 `resize.csv`。时间为单调时钟的微秒值。`sizing` 是 Windows 提议的矩形，`position` 是生效后的矩形，单位为屏幕物理像素。Qt 控件使用相对父级的 DIP。`fboBegin` 至 `fboEnd` 是 Qt 视频控件重建缓冲所用的时间，`compose` 至 `swap` 是窗口合成和交换的时间。交换完成不能保证桌面已显示该帧。

对照原生窗口策略时，在 `enter` 和 `exit` 之间检查每次 `sizing` 后面的 `calculate` 和 `position`。单独移动窗口也会触发 `enter` 和 `exit`。`calculate` 记录 `WM_NCCALCSIZE` 返回后的新客户区矩形，`result` 列记录实际返回值，例如 0、768（`WVR_REDRAW`）或 1024（`WVR_VALIDRECTS`）。正常窗口和最大化窗口分开统计，避免把工作区裁剪误判为尺寸漂移。

播放器可提供计数时，`frame-drop-count` 和 `decoder-frame-drop-count` 的 `result` 分别记录每次操作起止时的呈现与解码丢帧累计值。用下面的脚本逐次相减。缺值和计数回退留空，同一次拖动中不要换片。相同测试片、时长与拖动轨迹各测三轮。

```powershell
python tests/gui/benchmarks/resize-timing.py "$build/reports/playing/resize.csv"
```

`changes` 统计实际尺寸变化，`pairedSwaps` 统计能配对的首次交换次数。一次交换前有多次变化时，只与最后一次配对。`firstSwapP95Ms` 是从矩形生效到探针收到首次交换通知的耗时 P95，包含同步执行的预览更新。`maxChangeIntervalMs` 是连续两次尺寸变化间的最大间隔，主动停顿会影响它。单独移动窗口的操作不计入结果。

用原分辨率、固定帧率录制桌面，窗口四周留浅色背景，首帧静止，收起播放列表。仅分析保持宽布局的区间。可选的离线脚本使用 Python、NumPy 和 OpenCV。下面分析 200% 缩放下的左上角拖动，起止秒数按实际录像调整。

```powershell
python tests/gui/benchmarks/resize-evidence.py desktop.mp4 offsets.csv --scale 2 --edge tl --start 1 --end 5
```

输出包含每帧的可见边界、四个图标相对各自边角的偏移和匹配分数。`--edge` 指定拖动方向，额外计算固定边和对应图标相对首帧的位移。不同方向分开统计。单帧误差取各轴绝对偏移的最大值。检查超过 2 像素的帧、峰值、最长连续异常时间和所有匹配失败的帧。用原始录屏核对闪烁、裁切、停顿和回跳，尤其留意跟随边界一起移动的旧内容。

只选择指针持续拖动的时段。这里的 `changes` 和 `longestHold` 分别表示桌面上可见尺寸的变化次数与最长连续不变时间，包含该时段内的重复帧。零变化时不能据此判定缩放稳定。宽布局的核心路径按左上角和右下角各三轮检查，每轮 P95 不超过 2 个物理像素，逐帧复核 `over4`，不能出现超过 4 像素的旧图回跳。

## 播放器渲染

在同一台 Windows 桌面上使用相同素材、编译器、Qt、libmpv 和显示缩放。准备按原方案留存的基线可执行文件和新构建的 `zopana_rendering`、`zopana_interface_release`。基线程序需要支持 `baseline-perf FIXTURES OUTPUT`。以有效 DPR 1 运行，`$scale` 为原生 DPR 的倒数。

```powershell
& ./tests/gui/benchmarks/compare-rendering.ps1 -BuildDir $build -FixtureDir $fixtures -BaselineExe $baseline -ReportDir $reports -ScaleFactor $scale -QtRoot $qt
python ./tests/gui/benchmarks/rendering-evidence.py $reports
```

程序轮换两版本三次，记录首帧、CPU、工作集、专用内存及丢帧。如需比较两个版本的产品渲染器，将同一份取样程序分别与两份产品源码构建，传入旧版程序并加上 `-BaselineMode production-perf`。早期播放控制性能对照使用提交 `aaf036aebabb5ef04efa74ca8790267c53ae3432`。千项队列的吞吐记录随 `gui.playlist.sort` 生成。

已有旧版三档 DPI 报告可使用 `tests/headless/reports/media-evidence.py` 或 `session-evidence.py` 重新汇总。它们读取原报告目录内的二进制与素材清单，保留历史文件名。
