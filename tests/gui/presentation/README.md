# 主窗口呈现对照

用同一份 `VideoWidget` 和 `zopana_playback_release` 比较窗口呈现。正常构建始终使用 `QOpenGLWidget`。此目录是独立的 CMake 入口，不会改变正常构建、CTest 注册表和便携包。只在单独的构建目录中运行。与[解码对照](../benchmarks/README.md)分开记录。

- `wgl` 沿用 Qt OpenGL 窗口交换。
- `d3d11` 在离屏 OpenGL 上下文中调用同一份 libmpv 绘制代码。用 [WGL_NV_DX_interop2](https://registry.khronos.org/OpenGL/extensions/NV/WGL_NV_DX_interop2.txt) 注册 D3D11 纹理，按[互操作规范](https://registry.khronos.org/OpenGL/extensions/NV/WGL_NV_DX_interop.txt)加锁、翻转复制、解锁，交给 [QRhiWidget](https://doc.qt.io/qt-6/qrhiwidget.html)。这里依赖 Qt 6.11.3 的 GuiPrivate 头和对应二进制。没有启用硬件解码。提交信号只表示 Qt 窗口提交了帧，后台窗口不测物理显示时间。
- 互操作不可用时用同一离屏输出经 CPU 读回上传。正常 D3D11 试验发现任何回退即判失败。设备不可用、释放异常、读回失败、提交失败也判失败。关闭和跨顶层窗口重建时释放共享资源和 GL 上下文。计数须在对象析构后核对。

## 构建与后台运行

先按[构建说明](../../../docs/development/build.md)准备 VS 2022 x64、Qt 和 libmpv，按[测试说明](../../README.md)安装后台桌面依赖。以下命令从仓库根目录运行，`$qt` 为 Qt kit，`$mpv` 为 SDK。示例中桌面原生 DPR 为 2，按实际值传入 `-NativeDpr`。每份报告都要新建目录。

```powershell
$root = 'build/presentation'
python tests/fixtures/decoding.py "$root/clips" --clips switch-a switch-b
foreach ($arm in 'wgl','d3d11') {
    $build = "$root/$arm"
    cmake -S tests/gui/presentation -B $build -G Ninja -DCMAKE_CXX_COMPILER=cl -DCMAKE_BUILD_TYPE=Release `
        "-DCMAKE_PREFIX_PATH=$qt" "-DMPV_ROOT=$mpv" "-DZOPANA_TEST_D3D11=$($arm -eq 'd3d11')"
    if ($LASTEXITCODE) { throw 'Configure failed' }
    cmake --build $build --target zopana_playback_release
    if ($LASTEXITCODE) { throw 'Build failed' }
    foreach ($scale in 100,125,150,200) {
        python tests/gui/run-background.py presentation -- -BuildDir $build -QtRoot $qt -Presenter $arm `
            -FixtureDir "$root/clips" -ReportDir "$root/reports/$arm-$scale" -Scale $scale -NativeDpr 2
        if ($LASTEXITCODE) { throw 'Picture check failed' }
    }
}
foreach ($fault in 'unavailable','register','transfer') {
    python tests/gui/run-background.py presentation -- -BuildDir "$root/d3d11" -QtRoot $qt -Presenter d3d11 `
        -FixtureDir "$root/clips" -ReportDir "$root/reports/$fault" -Fault $fault -NativeDpr 2
    if ($LASTEXITCODE) { throw 'Fallback check failed' }
}
```

默认检查顺序为 A、B、A，暂停在各自第 0 帧，改变两次窗口大小。在首次匹配的提交信号中读出 OpenGL 帧，再取控件的颜色纹理。核对片号、帧号和完整 RGB 图像。注入分别模拟扩展不可用、注册失败，以及一次成功 GPU 复制后取锁失败。检查报告中的 `interop`，包括 GPU 复制、CPU 上传、锁、注册、上下文、回退原因和错误。强制失败只能验证分支，不能替代真实设备丢失、驱动或跨显卡试验。

另可指定 `-Mode stress`，将 `-FixtureDir` 改为[原集成测试](../playback/run-integration.ps1)生成的 `media` 目录。该模式沿用 32 轮原断言，包括第 12→32 轮私有内存增长上限 32 MiB、旋转、全屏、取景、参考帧、两次窗口重建、4K 重开。后台呈现试验中关闭音量输出。每次以退出码、非空断言、实际路径和报告为准，保留失败目录。这些额外进程不计为注册用例通过。

## 参考帧与换片

沿用上述 `stress` 的样片目录，分别将 `-Mode` 设为 `idle-switch`、`pin-fixed`、`compare-fixed`、`pin-switch` 或 `compare-switch`。每次只运行一个进程，输出到新目录。使用相同的呈现构建、有效缩放和软件解码策略，交换两条呈现路径的先后顺序。

固定片源组每轮定位到 5 秒，固定一帧，向前步进，按模式拖动分隔线，最后清空参考帧。换片组保留参考帧至换片，由换片触发清空。`idle-switch` 只换片。每轮在换片前为参考帧操作预留至少 350 ms，换片本身另计时。核对 96 轮操作、24 次资源采样、停止操作后 3 秒的资源、实际提交和就绪的片号，参见 [96 轮报告校验](../benchmarks/compare-stress.py) 的 `summary`。这些组单独检查步进后时间前移、拖线列和引用释放，不覆盖向后步进或逐像素画质。

## 连续播放

另构建同一目录的 `zopana_rendering` 目标，用 `-Mode production-perf` 和 [GUI 基础素材](../../README.md)目录运行原有的主窗口基准。每个进程播放 1080p30、4K30 各一段。使用和上面一致的 `$build` 和 `$arm`，将 `$media` 指向包含 `网格 multi.mkv` 的目录。

```powershell
cmake --build $build --target zopana_rendering
if ($LASTEXITCODE) { throw 'Build failed' }
python tests/gui/run-background.py presentation -- -BuildDir $build -QtRoot $qt -Presenter $arm `
    -FixtureDir $media -ReportDir "$root/reports/$arm-video" -Mode production-perf
if ($LASTEXITCODE) { throw 'Playback failed' }
```

- 只在这个独立构建下静音，沿用原窗口的 `production-perf` 首帧判据，24 次取样各等待 250 ms。记录 CPU、私有提交、工作集、播放位置、丢帧、视频区域和提交时间。退出后核对实验资源，排除回退。
- 窗口信号中的缓冲版本前进时记入 `submissionsUs`。同一帧可能重绘，不能用提交次数代替解码帧数。首帧用时从打开到首次已加载并能查询播放时间的窗口信号，和固定窗口的暂停首帧分列。
- 本项只比较呈现路径，两侧仍要求软件解码。报告位于每个输出目录的 `results.json`。不改变正常 CTest 的播放方式。

## 固定窗口长测

先在两条路径分别跑 32 和 96 轮逐像素组。为固定窗口选择同片重开 `reopen`、两片交替 `alternate`，并在 `idle` 中只加载首片。后续用同一份程序去掉 `-Readback` 跑 256、512 轮。例子中的 `$build` 和 `$arm` 是上面的同一组构建目录和路径名。

```powershell
python tests/gui/run-background.py presentation -- -BuildDir $build -QtRoot $qt -Presenter $arm `
    -FixtureDir "$root/clips" -ReportDir "$root/reports/$arm-check" -Rounds 96 -Scenario alternate -Readback
if ($LASTEXITCODE) { throw 'Readback check failed' }
python tests/gui/run-background.py presentation -- -BuildDir $build -QtRoot $qt -Presenter $arm `
    -FixtureDir "$root/clips" -ReportDir "$root/reports/$arm-long" -Rounds 512 -Scenario alternate
if ($LASTEXITCODE) { throw 'Measurement failed' }
python tests/gui/presentation/review.py "$root/reports/$arm-long"
```

- 进程先打开 A，等 3.5 秒再取第 0 轮。每轮只提交一个加载请求，静置组在首开后不发命令。按首开后的经过时间每 350 ms 安排下一轮。上一轮超时也不省略任何轮次。给出已知尺寸以固定小片重播线程策略，记录请求和完成、条目、代次、渲染代次、变换、缓冲版本、实际解码、丢帧和线程设置。
- 终点为画面缓冲前进、变换就绪且匹配本轮的窗口提交信号。读回组在信号中取 OpenGL 结果，随后读取控件纹理。启动时可能再绘制一次，静置期间从预热结束后开始核对缓冲版本。时间组不执行这两次读回。信号时间不含信号内的读回耗时，整体操作时间会包含。
- `observations.jsonl` 逐行写入各轮和每四轮的进程样本，计数点为 0、4、8、…、末轮。−1、−2、−3 分别为静置、停止、窗口及播放器对象销毁再各等 3 秒。此时仍是原进程，DXGI 采样对象尚在。线程数为采样时的存活数。显存为 DXGI 按进程统计，和私有提交分开看。
- `review.py` 拒绝提前结束、重复或缺失的记录、错帧、意外加载、切换解码或呈现路径、资源未配对和未完成释放观察。报告中 `peakMiB` 为采样点的最大私有提交，原始记录另含系统给出的进程峰值。
- `firstDrops` 是首开时的 `frame-drop-count`，`drops` 仅汇总后续真正打开文件时读取的值。静置时重复观察相同计数，不重复累加。两者都只观察到对应提交后的采样时刻。CPU 为内核与用户时间之和，可超过墙钟时间。两段长期增速分别用第 256→384 和 384→512 轮净增除以 128，静置组按轮计。比较时用同一套样片和环境，成对随机安排先后，记录种子，保留同版重复组。固定窗口数据不替代混合压力的 32 MiB 门槛。

## 复查 D3D11 提交等待

只在这里的独立 D3D11 测试进程中改变一项请求，保持相同的样片、窗口、操作、先后顺序对照和读回条件。默认两项都不传。不得配合失败注入。比较耗时用 `-TraceLoads -EventLoop` 或下方的 `-TraceDrags`。

- `-MaxFrameLatency` 取 0 至 3，临时指定测试进程的 `QT_D3D_MAX_FRAME_LATENCY`。Qt 6.11.3 的 [D3D11 实现](https://github.com/qt/qtbase/blob/v6.11.3/src/gui/rhi/qrhid3d11.cpp#L5022-L5035)对值 0 不使用交换链等待对象。这个设置不要求关闭垂直同步。是否支持等待对象还取决于平台。
- `-SwapInterval` 取 0 或 1，在创建应用前设置 [QSurfaceFormat](https://doc.qt.io/qt-6.11/qsurfaceformat.html#setSwapInterval)。Qt 的[窗口提交路径](https://github.com/qt/qtbase/blob/v6.11.3/src/gui/painting/qbackingstorerhisupport.cpp#L143-L164)会从顶层窗口的请求格式派生交换链选项。设为 0 可能导致画面撕裂，仅用于定位等待开销。
- 在 `environment.json` 中记录传入的参数，并将 `interop.requestedInterval`、`interop.frameLatencySetting` 中的顶层窗口请求和进程变量与输入核对。请求不代表实际的物理刷新或驱动队列深度。脚本退出时恢复原环境变量。不要将这两项当作播放器配置。

## 定位慢加载

在上面的长测命令中加 `-TraceLoads`，把结果写入独立目录。只在实际打开文件时启动 4 ms 精确定时器，收到匹配的窗口提交信号就停下。每个打开记录中的 `loadPhases` 以本轮发起时刻为起点，单位为微秒。

- `sentUs` 在播放器发出 `loadfile` 时记录，`readyUs` 在同一播放身份变为已加载时记录。`submittedUs` 是原有的窗口提交终点。命令回复 `replyUs` 与媒体就绪可能先后交错，单独记录。
- 默认沿用 Qt Test 的 `qWaitFor`，轮询间会休眠，不能把 4 ms 当作心跳实际周期。另加 `-EventLoop` 时在匹配提交前使用 Qt 事件循环等待，不进行上述轮询。两种等待共用相同的 7 秒超时和终点判据，按独立批次统计。
- `ticksUs` 只记录主事件循环能处理定时器的时刻。最大空档包含开头和结尾。心跳间隔能区分主线程长时间未响应和后台加载未完成，不能单凭它断定驱动、解码或 I/O 的责任。
- `review.py` 分开报告首开、后续最慢提交、最大心跳间隔和达到 250 ms 的后续加载。定时器会影响调度，单列复查结果，不与未启用记录的原批次合并。

在 `-TraceLoads` 的基础上可另加 `-TraceEngine`。使用同一播放器的第二个 libmpv 事件客户端和独立监听线程，采集加载事件与详细日志。用播放条目号跨批次核对旧片结束、新片开始和文件已加载。最后一次在停止前收集余下事件。监听线程与主线程的到达时差可能为负，事件时间不能代替文件读写或解码耗时。日志包括样片本地路径，此组只用测试片，单列诊断开销。

## 复查拖动时的提交代价

给 `compare-fixed` 或 `compare-switch` 增加 `-TraceDrags`。不用额外计时器，不改变原有的每步 8 ms 等待。每轮 8 步，按真实目标列、参考图绘制通知、分界线绘制入口和其后的第一次窗口提交信号关联。下一次移动或松键就关闭本步。未收到的信号以 −1 表示，不借用后续输入的结果。D3D11 另记每步内发生的纹理复制数。调试时可运行 `python tests/gui/presentation/review.py 报告目录 compare-switch`。

`dividerMoves` 的时刻以同一进程的微秒时钟记录。派发至提交与提交至下次派发分别统计。后者包含测试本身的计划等待，前者包含分界线绘制、合成等环节，不能将整段直接归因于显示驱动。每轮的活跃时间另包含准备、定位与步进。
