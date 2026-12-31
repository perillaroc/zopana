# 播放性能对照

## 换片与解码的独立测量

沿用下方的 Release 配置、Qt 和 libmpv。先将基线提交 `d84d077` 归档，构建全部常规目标及原有三个取景探针，最后记录注册表和程序哈希。新增的 `zopana_playback_trace` 不由 CTest 自动启动。原版 32 轮仍用 `gui.playback.integration`，96 轮沿用[长测入口](#换片与取景长测)。对照两份产品核心时，两侧使用相同探针源码，每份构建另记产品核心与探针哈希。

在已配置的构建目录下编译，准备新的输出目录。Python 需要 pywin32，FFmpeg 需要 libx264 和可编码 Main 10 的 libx265。只做换片时可给素材命令加 `--clips switch-a switch-b`。生成素材、编译和窗口测量分时执行，同一显卡上的试验串行。

```powershell
cmake --build $build --target zopana_playback_trace
ctest --test-dir $build -R '^headless\.reports\.playback$' --no-tests=error --output-on-failure
$rev = git rev-parse HEAD
python tests/fixtures/decoding.py "$root/clips"
python tests/gui/benchmarks/trace_runner.py $build "$root/clips" "$root/identity" --revision $rev --qt $qt
```

每秒 25 帧的 A、B 片长 12 秒。两段 4K60 素材为 40 秒的同源运动画面，H.264 8 位及 HEVC Main 10，目标视频码率各 80 Mbit/s，关键帧间隔 120 帧。生成时核对全部帧号、PTS、实际码率和流属性。横条从左到右共 20 格，前 5 位为同步字 `10101`，中间 3 位标识素材，末 12 位为从 0 开始的帧号。逐格亮度不高于 63 算 0，不低于 192 算 1，其他值拒收。窗口核验在首开 A、重开 A、立即以 B 覆盖 A 时分别读取第 0 帧和第 100 帧。

程序通过独立 Windows 桌面运行。`--native-dpr` 默认为 2，按当前屏幕实际缩放填写，目标为有效 DPR 1。每轮保存计划、命令、退出状态、环境与输入哈希、进程日志和逐条刷新的 `events.jsonl`。打开耗时从队列操作到相同媒体代次、引擎条目和画面变换的首次交换通知。文件就绪、渲染返回和窗口交换分开记时，交换通知不能证明显示器已出图。错片、过期结果、计数重置、缺行和无完成标记的报告均不可计为有效配对。读图验证单列，避免影响计时。

## 换片内存分层与回收

使用上节的构建。先在[集成测试](../playback/run-integration.ps1)生成的报告中找到包含 `长片 A.mp4` 和 `长片 B.mp4` 的同一 `media` 目录。每次指定全新的输出目录。以下命令在独立桌面创建窗口，不需要前台输入。

```powershell
$media = "$root/integration/media"
$tool = 'tests/gui/benchmarks/switch_memory.py'
$opts = @('--revision',$rev,'--qt',$qt)
python $tool $build $media "$root/requests" @opts --modes idle seek reload single burst
python $tool $build $media "$root/layers" @opts --layers null offscreen widget blank
python $tool $build $media "$root/automatic" @opts --modes single --automatic
python $tool $build $media "$root/intro" @opts --modes single --intro auto
python $tool $build $media "$root/read" @opts --modes single --readback
python $tool $build $media "$root/paused" @opts --modes single --intro none --dwell-ms 850
python $tool $build $media "$root/active" @opts --modes single --intro none --dwell-ms 850 --play-ms 500
python $tool $build $media "$root/extended" @opts --modes idle reload single --intro none --rounds 256
python $tool $build $media "$root/hold" @opts --modes single --intro none --release hold
python $tool $build $media "$root/release" @opts --modes single --intro none --release release
python $tool $build . "$root/windows" @opts --windows raster gl-idle gl --workers 10 --dwell-ms 100
```

- 默认 96 轮，每轮至少 350 ms。首开 A 单列，首轮仍回 A。静置与同片定位不重开，定位从 4 秒到 5 秒再回到 4 秒。重开只用 A。单请求和双请求的最终目标均为 A、B 交替，双请求先向另一条目发一次请求。默认手动定位到 4 秒，`--intro auto` 走片头逻辑，短暂播放后暂停，`--intro none` 保持起始位置。可用 `--play-ms` 比较同样停留时间内实际播放和暂停两种状态，逐轮核对播放时间和画面修订号。只改变一个因素时保留相同的其他选项。
- `null` 只有空输出，`offscreen` 用固定 960 × 540 纹理，`widget` 使用真实视频控件，`blank` 用空输出和单独重绘的空白 OpenGL 控件。各层完成条件不同，不能直接比较打开延迟。完整窗口核对实际条目、帧缓冲、导航缓存和请求。另用 `--windows` 跳过媒体和播放器，只改变普通窗口、静置 OpenGL、主动重绘 OpenGL，核对线程创建与回收总数和实际交换次数。可用 `--workers 0` 做不新建线程的对照。
- 起点及每 4 轮采样一次。每个区间按实际确认数、轮数和分钟报告私有字节变化。进程私有提交、工作集、可测堆和地址空间分类彼此重叠，分别分析。保留第 64→96 轮及延长组 96→160、160→256、256→384、384→512 的原值。未完成的区间不能外推。看趋势时正反序各一次，验证修改时再运行下文的配对和反向复查。
- 默认只多观察 3 秒。`hold` 全程暂停，`release` 依次暂停、停止、销毁主窗和渲染上下文、释放播放器。每步保留动作前与 3、30、120 秒值，宿主进程存活。回收量为动作前减动作后，余量为动作后减该进程第 12 轮。销毁主窗同时释放多类资源。原 32 轮集成测试和 96 轮混合操作仍需独立执行。

### 按进程记录显存

完整窗口的独立诊断轮可加 `--gpu-memory`。例如 `python $tool $build $media "$root/graphics" @opts --modes idle single --intro none --rounds 96 --gpu-memory`。每个检查点和释放步骤用 [DXGI](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/nf-dxgi1_4-idxgiadapter3-queryvideomemoryinfo) 查询当前进程在各硬件适配器节点 0 的本地与非本地段用量和预算，保留进程号、适配器标识和字节数。仅比较相同配置的独立诊断轮。无法取得适配器、查询失败、设备变化或缺少采样时保留错误，不补零。

窗口、驱动、视频渲染和解码的资源可能共用同一段。这些读数不能区分每个对象的归属，也不要与私有内存和工作集相加。显存查询会增加工作，默认关闭。

### 不加载 Qt 和 libmpv 的窗口对照

`wglmemory.cpp` 使用 Win32 创建普通窗口或双缓冲 OpenGL 窗口。只需 Windows SDK 和 C++20，文件开头也提供独立编译命令。项目构建单独指定这个目标。后台脚本每组开新桌面和进程，保留各次退出码、使用的程序哈希、渲染器与计数表。失败时检查单次 CSV 中最后写出的完整行。

```powershell
cmake --build $build --target zopana_wgl_memory
python tests/gui/benchmarks/wgl_memory.py $build "$root/wgl" --rounds 96 --workers 10
python tests/gui/benchmarks/wgl_memory.py $build "$root/wgl-reverse" --rounds 96 --workers 10 --reverse
```

`plain` 不建 OpenGL 上下文。其他三组先清屏并交换一次。`idle` 随后不再绘制，`draw` 每轮清屏并提交绘制，`present` 还会调用 `SwapBuffers`。每组都做不创建线程的对照。工作线程只等待 2 ms，主线程等它们全部结束才绘制。每轮至少 50 ms，初始和每四轮记录进程私有字节、工作集、私有提交区、最大连续私有提交区和资源计数。末轮后保持 3 秒记为 −1，销毁窗口及上下文再等 3 秒记为 −2。私有字节与区域读数不可相加。成功调用交换只说明 API 返回成功，不能证明已经上屏。这组不测媒体播放耗时。

要检查单次交换对之后新建线程的影响，用同一窗口和绘制负载分别改变预热和中点的交换。默认命令仍只跑上面的四组。

```powershell
python tests/gui/benchmarks/wgl_memory.py $build "$root/single" --rounds 256 --workers 10 --modes never draw twice halfway
python tests/gui/benchmarks/wgl_memory.py $build "$root/single-reverse" --rounds 256 --workers 10 --modes never draw twice halfway --reverse
```

四组都在最初静置 3.3 秒前和每轮工作线程全部退出后清屏并刷新绘制命令。`never` 全程不交换，`draw` 仅在最初静置前交换，`halfway` 仅在前半段最后一组线程退出后交换，`twice` 在这两个时点都交换。中点计数已包含该次交换。汇总中的 `firstHalf` 和 `secondHalf` 分别从第 0 轮和中点量至该段结束。判断拐点时再查看逐四轮的 CSV，避免将一次交换后的短期变化外推到整个播放期。

### 区分列表首遍与重播

用同一份 256 项列表，对照只循环前两项与依次播放整份列表。原素材来自集成测试，保持字节内容相同。只在新的诊断目录创建副本，约占用 360 MiB。每项使用独立文件名，首遍和第二遍在同一进程中进行。按以下顺序分别启动不同进程。

```powershell
$copies = New-Item -ItemType Directory -Path "$root/playlist-copies" -ErrorAction Stop
foreach ($i in 0..255) {
    $source = Join-Path $media ("长片 {0}.mp4" -f 'AB'[$i % 2])
    Copy-Item -LiteralPath $source -Destination (Join-Path $copies ('{0:D3}.mp4' -f $i))
}
python $tool $build $copies "$root/two" @opts --modes idle single --cycle 2 --rounds 512 --intro none
python $tool $build $copies "$root/list" @opts --modes single --cycle 256 --rounds 512 --intro none
python $tool $build $copies "$root/list-auto" @opts --modes single --cycle 256 --rounds 512 --intro none --automatic
python $tool $build $copies "$root/two-auto" @opts --modes single --cycle 2 --rounds 512 --intro none --automatic
```

`--cycle N` 只用于 `idle` 或 `single`。目录内全部 MP4 按文件名排序，验证 A/B 交替的 SHA-256 和不同路径。将全部路径一次加入队列，先打开第 1 项，换片第 1 轮仍重开第 1 项，第 2 轮打开第 2 项，随后在前 N 项中循环。N 为偶数且整除总轮数。按每次实际加载核对队列条目与输出身份。判断线程设置时把首开、首遍中的重播与第二遍拆开。该试验控制内容和队列规模，只测路径与首次打开的差异。

### 换片超过一秒时的分段复查

```powershell
python tests/gui/benchmarks/switch_memory.py $build $media "$root/load-events" --revision $rev --modes single --timing events
python tests/gui/benchmarks/switch_memory.py $build $media "$root/load-details" --revision $rev --modes reload --intro none --timing verbose
```

`--timing` 只用于诊断单次换片和同片重开。三种模式都在首开前等 2.2 秒，利用末尾 3 秒暂停保留最后一次操作的后续记录。`control` 只加同样的等待，核对记录开销时作为对照。`events` 与 `verbose` 都要求首开前和末次匹配交换后至少 2 秒的时间线。在同一个播放器上创建第二个事件客户端，独立线程记录引擎事件和 50 ms 空轮询，界面线程记录 4 ms 心跳。每四轮把新记录写入 `events.jsonl`。逐项核对引擎条目、应用代次、上一片结束、新片开始、文件就绪与匹配交换。`summary.json` 中 `timings.samples` 保留每个步骤和操作区间内最长的心跳间隔，单位均为微秒。间隔数组依次是长度、开始、结束。第一片无上一条目，缺值留空。

事件线程在开始、就绪、结束和约 50 ms 的事件间隔采集进程累计 CPU 时间与 I/O 计数。每个操作的 `activity` 只对请求和交换之间的样本做差，另列覆盖的起止时刻。没有至少两个完整样本时留空。CPU 时间包含多个线程，I/O 包含进程内其他读取和写入，不能据此认定某个线程、文件或物理磁盘造成等待。

`readyToGuiUs` 是应用报告就绪的时间减去另一线程观察到引擎就绪的时间。两个线程的调度次序会使该差为负数。仅 `verbose` 额外请求 libmpv 日志，可能包含本地文件路径。详细日志用于定位候选环节。不要把额外线程和日志的开销并入内存或普通换片性能数据。

## 软件与硬解回传对照

计时用同一单调时钟。预热、采样间隔和每次长测换片都在定时唤醒后核对截止时刻。换片组每四轮静置至少 150 ms 采样，最后再静置至少 3 秒，复查解码路径、播放代次、暂停位置、待处理请求和图形缓冲。

`zopana_playback_trace`、`zopana_playback_frames` 使用和产品相同的播放器以及真实窗口。下列程序只在明确指定试验参数时请求 `d3d11va-copy`。默认启动、原渲染测量及原逐帧对照仍要求软件解码。解码探针创建同一个 mpv 实例的独立事件客户端，不消费播放器事件队列。每轮检查选项读回、有效视频期间的 `hwdec-current`、首个匹配交换和后续样本。请求硬解但全程软件时，报告中的 `fallback` 记为 `software-only`。硬件与软件并存时记为 `mixed`。两种情况都保留原始事件和警告，排除整对。

从请求到本次画面首次交换，计时截至 `swapUs`。此后单列取证读回、交换时读取实际解码路径、事件循环返回、查询文件名与再次查询路径所用的时间。核对每个时刻的顺序。同步查询很慢时可能拖延后续操作，见 `lookupUs` 分段。只在检查画面时读回像素。

报告分别记录轨道编码和档次、输入像素格式、解码后及滤镜后的像素格式、矩阵、范围、原色及传递函数。视频轨道未提供 `format-name` 时保留空值，按输入文件哈希核对 FFprobe 记录。实际解码路径与解码后的格式仍需从播放器取到。按已核对素材和实际像素格式确认每分量位数，不能用平均每像素位数代替。参考 [mpv 的轨道字段](https://github.com/mpv-player/mpv/blob/v0.42.0/DOCS/man/input.rst#L3337-L3340)和[输出参数](https://github.com/mpv-player/mpv/blob/v0.42.0/DOCS/man/input.rst#L2749-L2758)。保留两条路径各自的输出格式。连播组要求首开、重播和各自结束时的音轨、字幕及格式一致。

使用上节准备好的 4K60 和编号片目录 `$clips` 以及常规测试片目录 `$fixtures`。各次执行使用不同的输出目录。首次非方形像素试验会在 `$clips` 下无损重封装标记片。

```powershell
cmake --build $build --target zopana zopana_playback_trace zopana_playback_frames
$dir = 'tests/gui/benchmarks'
$opts = @('--revision',$rev,'--qt',$qt,'--clips',$clips)
python "$dir/decoders.py" $build $fixtures "$root/check" @opts --mode stream --sample 1080 --request no
python "$dir/decoder_campaign.py" $build $fixtures "$root/stream-avc" @opts --mode stream --sample avc
python "$dir/decoder_review.py" "$root/stream-avc"
python "$dir/decoder_campaign.py" $build $fixtures "$root/seek-hevc" @opts --mode seek --sample hevc
python "$dir/decoder_campaign.py" $build $fixtures "$root/mixed" @opts --mode switch --sample mixed --original "$root/integration/media/长片 A.mp4"
foreach ($sample in 'mixed','small') {
    python "$dir/decoder_campaign.py" $build $fixtures "$root/stress-$sample" @opts --mode stress --sample $sample
}
python "$dir/decoder_campaign.py" $build $fixtures "$root/steps" @opts --mode steps --sample 4k
python "$dir/decoder_steps.py" $build $fixtures "$root/cadence" --request d3d11va-copy --qt $qt --revision $rev
```

需要查看进程显存和引擎时，在独立的 `decoders.py --mode stream` 中加 `--gpu`，使用新的输出目录。[DXGI 用量](#按进程记录显存)逐点采集。每次打开后的首次采样只初始化 [PDH 计数](https://learn.microsoft.com/en-us/windows/win32/api/pdh/nf-pdh-pdhcollectquerydata)，后续间隔逐引擎记录当前进程的 `GPU Engine` 使用率，按 PID、适配器 LUID 和节点核对。有多个复制引擎时分开统计。保留查询耗时，缺少或改变计数器时拒收。该组不能并入性能配对。是否启用硬解仍由 `hwdec-current` 的实际值判断。

| 入口 | 测量内容 |
| --- | --- |
| `stream` | `1080` 和 `4k` 预热 1 秒后采 24 次。`avc` 和 `hevc` 预热 2 秒后采 120 次。间隔至少 250 ms。每进程首开、同片重播分别记录首帧、CPU、私有字节、工作集、交换间隔、丢帧和心跳 |
| `seek` | `4k` 的六个固定点，或 `avc`、`hevc` 的三个关键帧及随后一帧。分暂停和播放，逐点定位及十次往返。以最后请求的匹配画面为准。逐次记录实际受理、引擎命令的目标与输入序号，核对最后命令的完成、后续时间推进与迟到回调。用同片同解码路径的独立定位样本对照 7 行像素，每通道误差上限 1。比对逐次交换版本与通道差、应用时间信号和独立客户端的恢复事件。缺少终点时不拿下一帧时间补齐，像素读取失败则拒收 |
| `switch`、`stress` | `mixed` 组合。前者覆盖 4K60 与小片互换、重开、未完成定位、停止恢复和帧号核验。中断定位时，核对被替代的请求编号、旧回复失效、下一次加载提交的顺序。加 `--original` 时再与原集成测试的 960 × 540 片来回切换。原片没有编号，按路径、条目、零时间、纹理尺寸和三次打开的 7 行显示像素核对。后者用两段 4K60（`mixed`）或两段 540p 标记片（`small`）分组测试 96 次交替加载和静置余量 |
| `steps` | `4k`、`avc`、`hevc` 各 6 个固定点与 24 次扩展逐帧。在 `--gops` 指定的目录内还能选择 `gop-30`、`gop-90` 和 `gop-250`。仅验证固定与可变帧率相邻帧时，单独运行不加 `--media` 的 `decoder_steps.py` |

连播时检查实际分配的纹理和物理视口尺寸，逐次核对每个新版本的窗口交换。若采样正好落在帧通知与绘制之间，仍须存在正确尺寸的帧缓冲，记录 `pending`，并要求之后第一次有效交换的版本前进。最后一次采样也必须满足，必要时在计时结束后单独观察这一帧。原始等待时间为采样到下一次匹配交换的间隔，不能代替解码耗时。

`decoder_campaign.py` 每个场景先做软件自比三对和硬解自比三对，再各做三对交替及相反起序复查。程序会在失败、回退或身份缺失处停止。按相同参数加 `--resume` 可在新目录补整对，已失败的尝试仍留在 `campaign.json`。硬减软，逐指标以两种自比绝对差的最大值为界。每批至少两对同方向越界且两批方向一致才记为可重复。CPU 按整机逻辑处理器折算，以百分点计。实用收益还要求两批配对差的中位降幅均至少 1 个百分点并达到软件基线的 10%。原始点、缺测和两种自比分列。连续播放收益不能替代精确定位、逐帧、内存及画面检查。

### 旋转和缩放前的像素

用 FFmpeg 单独检查视频首轨，限定流号为 0 的恒定帧率、偶数宽高、8 位或 10 位 4∶2∶0 样片。该检查不打开 Qt 窗口，不需要播放器程序。需要 FFmpeg 的 D3D11VA、`hwdownload` 和 SHA-256 `framehash` 支持。

```powershell
$check = 'tests/gui/benchmarks/decoded_planes.py'
python -B $check "$root/planes-avc" --clip "$root/clips/avc-60.mp4"
if ($LASTEXITCODE) { throw 'AVC comparison failed' }
python -B $check "$root/planes-hevc" --clip "$root/clips/hevc-60.mp4" --reverse
if ($LASTEXITCODE) { throw 'HEVC comparison failed' }
python -B $check "$root/planes-avc" --review
```

软件组显式关闭硬解，硬件组要求滤镜输入为 D3D11 表面，经 [hwdownload](https://ffmpeg.org/ffmpeg-filters.html#hwdownload) 回传。禁用自动旋转，统一为 NV12 或 P010LE，不缩放、不转 RGB。逐帧核对时间基、从零开始的连续 DTS/PTS、帧长、字节数和 SHA-256，并核对解码总帧数和试验顺序。缺帧、重帧、缺少实际解码路径、工具异常和像素差异均不通过。换新目录重跑，`--reverse` 先测硬件。

目录内保存输入和工具哈希、命令、日志、逐帧表及摘要。离线 `--review` 只读该目录，检查记录、日志和摘要是否一致。只支持能确认滤镜输入、原始输出格式和解码错误数的详细日志。结果限于这套独立 FFmpeg，不代表项目 libmpv 的缩放、字幕、截图或画面一致性。

### 解码画面和回退

换片的首次匹配交换单独取证。用 `decoders.py` 的 `--mode switch --switch-frames` 请求核对首次交换中的片号与帧号，指定 `--original` 时把无编号原片的首次交换与同条目暂停后的两组 7 行像素分别比较。该选项不用于正式计时和长期换片。

```powershell
foreach ($mode in 'no','d3d11va-copy') {
    python "$dir/decoders.py" $build $fixtures "$root/first-$mode" @opts --mode switch --switch-frames --request $mode
    python "$dir/decoders.py" $build $fixtures "$root/images-$mode" @opts --mode images --sample small --request $mode
}
python "$dir/decoder_images.py" "$root/images-no" "$root/images-d3d11va-copy" "$root/diff" --revision $rev
foreach ($fault in 'reject','unsupported','change') {
    python "$dir/decoders.py" $build $fixtures "$root/$fault" @opts --mode $fault --request d3d11va-copy
}
```

画面组选 `1080`、`4k`、`small`、`sar`、`avc`、`hevc`。在画面试验的首次匹配交换回调内，从现有帧缓冲读图，避免触发重绘。标记片读一行并核对 20 格片号及零帧。原始 30 fps 对照片没有标记，保留 7 行像素，分别与另行定位到第 0 和第 1 帧的相同行比较。到零帧的最大通道差须不超过 1，到相邻帧则须超过 1。此读回不进入连播和定位计时。同路径逐像素核对完整源帧、两帧左右独立拼接和取景 PNG。后台只验复制输入，真实系统剪贴板另测。跨路径的 RGB 对照脚本需要 Pillow，保留最大通道差、任意差异比例、通道差大于 1 的像素数及非空差异图。画面试验和故障试验都让视频控件两次跨顶层窗口重建实际 OpenGL 上下文。核对播放代次不变、引擎条目和渲染代次递增、时间和轨道恢复、旧参考图失效，以及回到原窗口时的暂停画面逐像素一致。三个故障试验分别模拟请求被拒、格式筛选后落到软件、已有硬解画面时显式切回软件。核对音轨、字幕、时间、下一片、逐帧、截图、全屏和上下文重建。这些结果只验证受控条件下的恢复行为。

## 交互卡顿与换片后导航

换片或等时等待前后的资源检查点均标记所在轮次，静置后的采样用 −1。开启详细记录时，`preload.resourceQueries` 分开报告同步查询丢帧、句柄、GDI、USER、进程内存和写入检查点的时间，单位为微秒。用相邻标记查验心跳空档是否与测量本身重合。区间中也可能有线程调度等待。旧报告没有这些标记时不估算。

详细轨迹在轮廓框、导航区、参考图和分界手柄的绘制事件返回时分别写入 `outlineDone`、`padDone`、`referenceDone` 与 `dividerDone`。记录 `column` 时参考图的目标列已绘出，手柄可能仍未绘制。按顺序检查这些记录与 `compose`、`swap` 之间的空档。计时终点仍按目标列绘出计算。四个返回事件的值记录本次绘制派发期间界面线程的内核及用户 CPU 时间增量，单位为微秒。读不到时记为 −1。系统更新该数值的粒度较粗，零不能解释为没有执行指令。

对启用 `--phases` 且已完成的独立参考帧对照，另可运行 `python -B tests/gui/benchmarks/comparison_events.py <单次记录目录>`。复核器读取计划、退出码、原始事件、外部进度、窗口尺寸和各次访问的结果。它不启动播放器。它将显示整张参考图、打开对照与四次边界操作分别跟踪到同一输入的首次窗口提交，单列原目标耗时 `responseUs`、该目标之后的等待 `afterTargetUs`、总耗时 `totalUs` 和绘制分段。目标列正确时，分界手柄仍可能尚未绘制。返回时记录的 GUI 线程时间为粗粒度计数，不能单凭它判断具体阻塞原因。缺少交换、错列、事件次序不符或跨输入的操作均拒收。既有 80 步拖动指标和异常计数保持原样。

用 `python -B tests/gui/benchmarks/comparison_events.py --drag <单次记录目录>` 从独立对照的基本时间线复核拖动，不要求启用 `--record` 或 `--phases`。单步从事件派发跟到目标列、合成和交换。相邻交换间隔 `swapGapUs` 等于相邻派发间隔 `dispatchGapUs` 加上本步响应时间减上一步响应时间。`excessUs` 分别列出相对计划 16 ms 多等或少等的时间，以及三个响应阶段相对上一步的有符号变化。四项之和加 16,000 μs 等于本次交换间隔。没有完整且唯一的匹配时列出 `incomplete`，两侧不跨过该步计算间隔。这里测量 Qt 交换信号，无法据此确定显示器的实际刷新时间。

首次和重复保存的摘要另列 `saveSchedule`，单位 μs。以异步提交前的 `saveSubmit` 为公共时点。`guiUs` 从拼接完成到命令返回，分为提交前准备、调用 `QtConcurrent::run` 并设置观察器、剩余返回。`workerUs` 从公共时点到编码开始，分为等待任务开始、创建目录与打开临时文件、编码前准备。两条时间线可能重叠，不能直接相加。`workerFromReturnUs` 等于工作线程首次标记减命令返回时间，负数表示任务已经开始。没有保存的访问和不含新标记的旧记录不生成该项。

使用与取景对照相同的窗口和实际手势。只在设置计划的试验进程中开启事件记录。准备好原测试片目录 `$fixtures`，待构建结束后逐项执行。这里按 Windows 原生缩放 200% 运行，探针要求有效 DPR 2。

```powershell
cmake --build $build --target zopana zopana_framing_trace zopana_navigation_trace zopana_inspection_trace
$trace = 'tests/gui/benchmarks/stalls.py'
$review = 'tests/gui/benchmarks/stall_review.py'
$opts = @('--revision',$rev,'--qt',$qt)
python $trace $build $fixtures "$root/map" @opts --case map
foreach ($site in 'dispatch','handler','wait','copy','compose') {
    python $trace $build $fixtures "$root/test-$site" @opts --case map --inject $site
}
python $review "$root/paired" @opts --case map --build $build --fixtures $fixtures
$source = "$root/integration/media/长片 A.mp4"
python $review "$root/after96" @opts --case map --build $build --fixtures $fixtures --source $source --rounds 96 --no-extra
python $review "$root/after96" --revision $rev --no-extra
# 导出一次注入试验首次访问中的第一个异常及其前后事件
python tests/gui/benchmarks/stall_events.py "$root/test-handler" first 1 "$root/episode.json"
```

| 入口 | 固定动作 |
| --- | --- |
| `wheel`、`panel`、`pan` | 4K 播放时收起或展开 F7，另有暂停网格。测首次缩放、8×、平移、全图和恢复 |
| `selection`、`select-playing` | 暂停网格或 4K 播放中框选、松手和撤销 |
| `map`、`geometry`、`map-4k`、`map-playing` | 暂停网格有底图或纯位置框，4K 暂停或播放。测首次导航、80 步移动、12 次调用取景和全图 |
| `compare`、`compare-4k` | 首次、重复与不导出三轮。终点为对应列绘制完成，未因该操作交换主视频时不假定发生交换 |

`stalls.py` 运行一个新进程，`--no-record` 保留原计时并关掉详细记录。前五项延迟注入在第 12 次移动附近单独暂停 85 ms，分别验证派发、处理、等待绘制、拷贝和合成交换。注入组不进入耗时比较。`stall_review.py` 从原始事件复算。带 `--build` 时先做三对关与关自比、三对关与开交替和三对相反起序复查，另加四个独立记录进程以补足十次。用 `--source` 和 `--rounds 0|12|96|256` 时，两边都开记录，比较等时等待与每轮重开同一片。先打开一次源文件，最后再开一次暂停网格。用 `--no-extra` 只保留配对。单次失败保留原目录。确认原因并核对构建身份后可用相同命令加 `--resume` 重新测该对，报告单列未采用的目录。

每进程保留 `plan.json`、`status.json`、`environment.json`、`trial/results.json` 和日志。记录开启时，`trial/progress.bin` 保存最多 196,608 条带单调时钟的事件，覆盖动作前后至少各 2 秒。外部进程约每 200 ms 将进展追加至 `progress.jsonl`。完成标记、动作、时间或条件缺失以及缓冲区溢出均拒收。暂停连续移动按相邻派发或目标画面间隔至少 25 ms 留样。响应或心跳达到 50 ms 时另记。相交区间合并为一次，保留每项观察及原始编号。导出的 `longestGap` 给出该事件内相邻记录之间的最长空档、两端的回调和进程外采到相同位置的时刻。分界列绘出后，到窗口合成前仍可能有较长间隔。空档只作定位依据，不能由回调名称推断是哪一层阻塞。准备阶段的首开、中途每次重开和最后切到网格时，都按媒体条目、代次和目标变换匹配首帧，核对提交、就绪、渲染、交换和同区间内心跳。合成和交换通知不等于实际屏幕出图。只在两批各有至少两对向同一方向超过三对自比的最大绝对差时，才把该项差异标为可重复。

同时记录缩放信号、提示和选框的显示、隐藏及绘制。每次操作组用开始和结束事件限定，组间恢复和首尾留样不计入心跳、连播与手势频率。播放场景检查 4K30、1×、刷新率和播放时间推进。窗口交换时记录视频缓冲版本。舍弃进入观察区间时已有的第一版，同一版本重复交换单列。只对后续版本发生变化的交换计算相邻间隔，达到两个片源周期时保留现场。跨过的版本数与播放器整段丢帧增量分列。缓冲变化不能证明每次都显示了不同的源 PTS。

### 导航和分界列的分段时间

关闭详细记录后仍核对导航是否在原来的 350 ms 窗口内完成绘制。失败日志另写入请求时刻、检查时刻、位置框和底图绘制时刻、活动与可见状态、读回计数和心跳，缺失值保持 −1。没有记录或探针退出时不能把缺失的时刻补成零。

`--phases` 用同一条时间线细分原操作。适用于启用记录的导航、纯位置框和滑动对比。在 4K 暂停、播放和分界列场景都可用同一段预热素材比较换片和等时静置。源片与最终测量片须不同，下面的命令都在隔离后台桌面运行。

```powershell
python $trace $build $fixtures "$root/verify-readback" @opts --case map --inject readback
if ($LASTEXITCODE) { throw 'Readback timing check failed' }
foreach ($case in 'map-4k','map-playing','compare-4k') {
    python $trace $build $fixtures "$root/$case-reload" @opts --case $case --phases --source $source --rounds 96 --reload
    if ($LASTEXITCODE) { throw 'Reload check failed' }
    python $trace $build $fixtures "$root/$case-idle" @opts --case $case --phases --source $source --rounds 96
    if ($LASTEXITCODE) { throw 'Idle check failed' }
}
```

- `summary.json` 的 `visits` 按首次、重复以及对照的不导出访问分别给出结果。导航的 `navigation` 保留位置框和底图的首次绘制进入及返回时间。底图阶段按同一次请求串联定时等待、就绪检查、上下文切换、缩小纹理分配、拷贝、读回、收尾、排队、发布和绘制。位置框可能与等待重叠。阶段和等于打开至底图绘制返回的时长，原响应阈值仍以绘制开始为终点。读回包含 GPU 同步和 CPU 取图，不能仅凭时长分离两者。
- 纯位置框和播放中都不能出现底图请求或读回。注入 `readback` 在首次暂停读回处额外等待 85 ms，只验证事件定位。分界列的 `divider` 单独保留输入、目标列、分界线、合成和交换的时间。只关联同一个输入序号及正确列。缺少交换时保留缺失环节，不借用下一次操作的交换。

对照组的每个完整移动另记 `responseUs`（派发至交换），连续两个完整移动还记 `swapGapUs` 和 `afterSwapUs`（上次交换至本次派发）。派发至交换达到 50 ms 或相邻交换间隔达到 25 ms 时，另存为 `windowStalls`。用 `stall_events.py 目录 访问 序号 输出 --window` 提取前后事件。原 `stalls` 仍按目标列、输入等原有终点计数。两表可能指向同一次慢操作，不可相加。

## 实际像素与参考帧的基线

以 `22921ab` 为基准。在 VS 2022 x64 Developer PowerShell 7 里设置绝对路径 `$qt`、`$mpv`、`$fixtures`（基础素材目录）和新的报告目录 `$root`。使用与候选相同的依赖、解码设置和显示器。保留源码归档、构建目录、日志和每轮环境文件。此版本已含取景和导航探针，无需应用早期补丁。

```powershell
$oldCommit = git rev-parse 22921ab
$before = "$root/release"
New-Item -Type Directory "$root/source" -ErrorAction Stop | Out-Null
git archive -o "$root/source.tar" $oldCommit
tar -xf "$root/source.tar" -C "$root/source"
cmake -S "$root/source" -B $before -G Ninja -DCMAKE_CXX_COMPILER=cl -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_PREFIX_PATH=$qt" "-DMPV_ROOT:PATH=$mpv" "-DZOPANA_TEST_MEDIA:PATH=$fixtures" -DBUILD_TESTING=ON
cmake --build $before --target zopana_framing_trace zopana_navigation_trace zopana_rendering zopana_playback_release zopana_playback_frames
$pair = @('-BaselineBuild',$before,'-BaselineRevision',$oldCommit,'-CandidateBuild',$before,
    '-CandidateRevision',$oldCommit,'-FixtureDir',$fixtures,'-QtRoot',$qt,'-SelfCompare')
python tests/gui/run-background.py compare -- @pair -ReportDir "$root/self"
python tests/gui/run-background.py compare -- @pair -Selection -ReportDir "$root/selection"
git worktree add --detach "$root/runner" $oldCommit
python "$root/runner/tests/gui/run-background.py" ctest $before -R '^gui\.playback\.(integration|frame_step|reference_images)$' --log "$root/baseline.log"
python tests/fixtures/inspection.py "$root/inspection"
```

批次工具从自身路径读取 Git 提交号，所以在独立工作树中启动 CTest。各命令成功后再执行下一条。计时期间暂停编译、生成素材和其它窗口测试。每批自比包含三对独立进程，使用下文的配对与复查规则。比较两版前核对 `framing.cpp`、`framingmetrics.h` 及依赖的 `stalltrace.h` 文件哈希。复跑 22921ab 与 d84d077 的原始对照时，使用这两个版本各自归档的相同取景探针。它们都未使用 `stalltrace.h`。

最后一条命令生成两段无损 RGB 视频和 `inspection.json`。4K 原图的五个十字以记录的中心为原点，右下方从 (+8, +8) 起是交替单像素列，左下方从 (−72, +8) 起是交替单像素行。相邻帧片在 1.000 秒为绿色 A，1.040 秒为蓝色 B。生成器逐字节复核解码结果，并测试按列比较工具能否检出错列、错帧、反向和多余竖线。实窗比较应从同一进程单独取得 A、B，再按分界列检查 PNG 和剪贴板。

### 两版对照与新增动作

`$build` 为候选 Release 目录，`$before`、`$oldCommit` 使用上节的原版。先单独构建并完成三对原版自比，再交替运行两版。下列导航比较两边都启用底图，逐帧使用同一份原始 4K 片段。原有取景和框选的交替测量见下节。

```powershell
$rev = git rev-parse HEAD
cmake --build $build --target zopana_framing_trace zopana_navigation_trace zopana_inspection_trace zopana_playback_frames zopana_playback_release
$nav = @('--qt',$qt,'--baseline-build',$before,'--baseline-revision',$oldCommit)
python tests/gui/benchmarks/compare-navigation.py $before $fixtures "$root/navigation-self" @nav --revision $oldCommit --self-compare
python tests/gui/benchmarks/compare-steps.py $before $fixtures "$root/steps-self" --qt $qt --baseline-build $before
python tests/gui/benchmarks/compare-navigation.py $build $fixtures "$root/navigation" @nav --revision $rev
python tests/gui/benchmarks/review-framing.py "$root/navigation-self" "$root/navigation"
python tests/gui/benchmarks/compare-steps.py $build $fixtures "$root/steps" --qt $qt --baseline-build $before --reference "$root/steps-self"
python tests/gui/run-background.py inspection -- -BuildDir $build -FixtureDir $fixtures -QtRoot $qt -Revision $rev -ReportDir "$root/inspection-trace"
```

**小图布局不同的两版**　默认要求两版小图同尺寸。仅在比较导航布局改动时，给上方 `--revision $rev` 的导航命令加 `--compare-layouts`，旧版自比仍用原命令。`comparison.json` 的 `environment` 记录旧版小图尺寸，`candidateMap` 记录新版尺寸。两版仍须满足相同的宽高比、视频区物理尺寸、归一化目标和输入节奏。每版小图尺寸在各场景、各轮次都必须一致。旧版从平移切到导航，新版从播放切到画面，首次绘制计入各自的入口开销。

导航和逐帧可加 `--summarize-only` 复核已有数据。逐帧每次进程验证 30 个位置和指令，`summary.json` 的 `pairs` 按六个固定起点比较按键至目标画面交换的耗时（ms），`265` 对应 8.833333 → 8.800000 秒。两对以上超过各自同版最大绝对差时，再用新目录运行三对。关键帧间隔的独立控制试验见[4K 逐帧定位](#4k-逐帧定位)。

`inspection` 使用原生 DPR，暂停网格和暂停 4K 各启动三个独立进程。先固定 1 秒的 A 帧并前进一步到 B。每进程分别记录首次、重复和不导出三条轨迹，均含适窗、偏心和强制半尺寸纹理下的实际像素、重复调用及恢复。居中静置一秒，再以 16 ms 为目标间隔从 50% 移至 90% 并返回，共 80 步。两端往返另计。用 `python tests/gui/benchmarks/review-inspection.py "$root/inspection-trace"` 复核原始时间线和计数。

- `results.json` 的事件时间是同一单调时钟上的微秒值。实际像素计至目标取景交换，目标未变时耗时留空。分界响应计至对应列的参考层绘制结束，另列窗口合成、交换、最大心跳间隔及最慢绘制附近事件。Qt 的图像准备计时覆盖创建和设置 QPixmap，不能据此推断驱动上传完成时间或物理屏幕呈现。
- `readBegin` 只统计主动取景读回，`joinBegin` 是导出拼图，`copyBegin` 是主视频纹理向视频区的 GL 复制。分隔线移动不允许新增整图读回、导出拼图、参考图准备、导航取图、定位或逐帧。单列保存时的读回、拼图、PNG 编码、文件刷新、回调与发布。后台仅准备并核验复制图像，系统剪贴板由前台 `gui.playback.reference_frame` 检查，日志中 `COPY` 记录实际复制动作返回耗时。

## 画面取景

使用[测试环境](../../README.md)中的 Release 构建和基础素材库，在已解锁的桌面串行运行。单独构建测量程序，每次使用新目录。`Revision` 填写构建这份程序时的提交，切换源码后比较旧程序时也沿用原值。

```powershell
cmake --build $build --target zopana_framing_trace
& ./tests/gui/benchmarks/run-framing.ps1 -BuildDir $build -FixtureDir $fixtures -QtRoot $qt -Revision (git rev-parse HEAD) -ReportDir "$build/reports/framing-1"
```

每次启动使用独立配置和静音的正式主窗，初始大小为 960 × 640 逻辑像素。分别暂停网格片、播放 4K 样片，并各测 F7 收起和显示「画面」页。保留 `environment.json` 中的构建标识、文件哈希与驱动信息，以及四个目录下的 `results.json`。比较前核对 Qt、libmpv、实际解码器、渲染器、刷新率、窗口 DPI、有效 DPR 和视频区物理尺寸。

每份报告包含以下输入和交换记录，时间以微秒为单位。

- 在中心输入 8 次滚轮事件，每次两格，事件之间让窗口处理 25 ms 消息，等待缩放达到 8×。`firstZoomUs` 从第一次输入计到取景首次变化，`settledZoomUs` 从最后一次输入计到达到 8×。
- 将取景移至距边界 39% 视频区宽度处，按住左键每步移动宽度的 1%，40 步后反向，事件之间处理 16 ms 消息。松手后短暂查看全图，200 ms 后恢复。实际输入间隔以 `trace.inputs` 为准，各项分别是时间、动作、逻辑坐标 x 和 y。
- `trace.changes` 只列出交换时取景有变化的画面，各项是时间、倍率以及画面矩形的 x、y、宽、高（物理像素）。`dragIntervalsUs` 为连续拖动的有效交换间隔。交换时间不代表显示器实际显示时间。
- `before` 和 `after` 在整段动作前后采样。分别相减得到呈现与解码丢帧增量，缺失或回退的计数不可作零处理。私有内存会受播放缓冲影响，重复运行后比较趋势。

定位长停顿时查看 `trace.stagesUs` 的 `first`、`preview` 和 `restore`。每组以对应输入为零点，记录处理函数返回（`returned`）、目标取景收到绘制事件（`paint`）、窗口即将合成（`compose`）和完成交换（`swap`）的时间。未观察到合成信号时省略 `compose`。绘制可能在输入处理返回前就开始，各字段不能相加。对照时使用同一版测量程序。

### 4K 首次停顿

给 `run-framing.ps1` 增加 `-Diagnostics`，仅测 4K 播放、F7 收起。一个进程先跑原轨迹，恢复适窗，等 350 ms，再跑一次。`trace` 和 `repeat` 各以本轮的单调时钟为零。`diagnostics.schedule` 以每组第一条输入为基准，滚轮和拖动分别按 25、16 ms 累加目标时刻。全图等待从确认适窗交换后算 200 ms。每条输入取实际派发前的两种丢帧计数。计数读回和 4 ms 事件循环心跳会干扰计时，不能与常规配对混合。

`diagnostics.events` 记录输入返回、视频绘制、渲染或缓冲复用、拷贝、合成和交换的时刻。渲染和拷贝测 CPU 侧调用耗时。`heartbeatUs` 相邻值之差包含定时器间隔与调度等待。汇总保留每轮最长间隔前后的输入、计数和事件，缺失阶段不补零。查看 `firstUs` 时以第一次输入为零，勿将不同零点的时间直接相减。

使用同一版探针构建两个版本。针对前台症状，用下列命令交替跑三对，若没有秒级停顿，再开十个候选进程。独立后台验证可先跑 `python tests/gui/run-background.py framing -- -Diagnostics` 加单版参数。

```powershell
& ./tests/gui/benchmarks/trace-stalls.ps1 -BaselineBuild $before -BaselineRevision $oldCommit `
    -CandidateBuild $after -CandidateRevision $newCommit -FixtureDir $fixtures -QtRoot $qt `
    -ReportDir "$build/reports/stalls"
python tests/gui/benchmarks/framing-diagnostics.py "$build/reports/stalls/candidate-1"
```

### 全图轮廓开销

为 `run-framing.ps1` 指定 `-PreviewMode outline`、`skip` 或 `hidden`。各自测试暂停网格、F7 收起和打开。每个进程从同一处 8× 取景开始，首次按住 200 ms，松开 100 ms，再重复十次。每轮校验交换时的取景，结束后逐像素对照初始与最终 PNG。三种模式依次为正常绘制、保留控件显隐但跳过轮廓的绘制事件、仅在测量程序内断开轮廓更新。按三种起始顺序轮换，输出到各自的新目录。

`python tests/gui/benchmarks/framing-diagnostics.py --previews <目录1> <目录2> ...` 分开汇总首次和随后十次的中位数。`outlineUs` 和 `videoUs` 是派发绘制事件的 CPU 耗时，`paintToComposeUs` 从主视频收到绘制到合成通知，`composeToSwapUs` 是合成通知到交换。区间可能重叠。跳过绘制不会跳过控件显隐和窗口合成准备。

### 修改前后对照

保留两份使用同一版 `framing.cpp` 测量代码构建的目录，分别包含 `zopana_framing_trace.exe` 和 `libmpv-2.dll`。记录每份程序对应的播放器提交和测量代码提交。关闭录屏，保持窗口所在显示器不变。将以下变量换成这两份目录和对应的播放器提交。

```powershell
& ./tests/gui/benchmarks/compare-framing.ps1 -BaselineBuild $before -BaselineRevision $oldCommit `
    -CandidateBuild $after -CandidateRevision $newCommit -FixtureDir $fixtures -QtRoot $qt `
    -ReportDir "$build/reports/framing-pairs"
```

在独立的 [Windows 后台桌面](../../README.md#windows-后台桌面)上运行时，将首行的 `& ./tests/gui/benchmarks/compare-framing.ps1` 换成 `python tests/gui/run-background.py compare --`。两版本的所有运行会在同一个测试桌面内串行完成。单次 `run-framing.ps1` 同理换成 `python tests/gui/run-background.py framing --`。后台入口会把独立桌面名写入 `environment.json` 的 `testDesktop` 字段。汇总会拒绝混有后台标记和未标记的报告。旧报告需要手工核对实际使用的桌面。

测量同一版本的自然波动时，使用同一构建目录和提交并指定 `-SelfCompare`。保存该目录的 Release 二进制和源码，单独记录播放器与探针的版本。`environment.json` 还记录处理器、桌面模式、播放器及 Qt 库的 SHA-256。不同组的驱动、库、素材和输入轨迹必须一致。`medianDifferenceUs` 和 `maxAbsoluteDifferenceUs` 分别给出同轮差的中位数和最大绝对值。若候选的同一指标在至少两轮变慢且各自超出同版最大绝对差，另开一批复查。该规则不替代测试断言。

脚本按旧新、新旧、旧新的顺序串行测三轮，共 24 份记录。也可用 `python ./tests/gui/benchmarks/framing-evidence.py "$build/reports/framing-pairs"` 重新汇总。程序核对运行顺序、构建与素材哈希、屏幕与渲染环境、输入轨迹、有效交换时间和恢复的取景。若有差异，先检查原始报告。

`comparison.json` 按样片和 F7 状态分组，`runs` 保留逐轮数据，`candidateMinusBaselineUs` 给出同轮差值。首次变化、缩放结束、全图和恢复响应各取三轮中位数。拖动合并三轮的有效交换间隔，P95 取从小到大第 ⌈0.95 × 样本数⌉ 项。两类丢帧分别求和，私有字节变化取中位数，任一轮计数缺失或重置时对应结果为 `null`。

如果交换耗时突然增加，请同时检查每轮的 `wheelIntervalsUs` 和 `inputIntervalsUs`，分别对应相邻滚轮、相邻拖动消息之间的实际时间。程序在两次输入之间运行 Qt 事件循环，绘制或调度受阻会同时推迟下一次输入。保留异常样本和复测结果，避免单凭一次最大值推断原因。

修改汇总脚本后，可运行 `ctest --test-dir $build -R '^headless\.playback\.framing_evidence$' --output-on-failure`。该用例用固定的模拟记录核对统计方法、缺失计数、交换顺序、取景恢复和可比性校验，无需窗口或媒体文件。

### 复查关闭导航时的原有操作

在新的目录导出旧源码，保留不带探针的原版。`721c64b-timing.patch` 只给旧版补上与当前版相同的可选计时回调，普通配对时不启用。两边复制同版计时源码后再各自构建 Release，目标为 `zopana_framing_trace`。以下命令在仓库根目录运行，`$oldSource` 指向独立的旧版源码副本。

```powershell
$benchmarks = Resolve-Path tests/gui/benchmarks
git -C $oldSource apply --check "$benchmarks/721c64b-timing.patch"
git -C $oldSource apply "$benchmarks/721c64b-timing.patch"
Copy-Item "$benchmarks/framing.cpp","$benchmarks/framingmetrics.h","$benchmarks/stalltrace.h" "$oldSource/tests/gui/benchmarks"
```

执行上面的三对自比和三对旧新对照。再为两批都加上 `-Selection`，使用另外两个新目录做框选配对。候选进程结束前检查播放实例数为 1，收起 F7 或播放时导航请求、读回、缓存和待办均为 0。新版报告用 `picturePage` 标记画面页，暂停打开时共用一次请求和一次读回，保留一张缩略图，待办为 0。旧版不含该标记，默认平移页的计数仍按全零核对。`comparison.json` 保存配对后的原值与同轮差。用下方命令检查是否需要复查，单独测量框选的 `--selection` 用法仍保留。

```powershell
python tests/gui/benchmarks/framing-evidence.py $pairedSelection --paired-selection
python tests/gui/benchmarks/review-framing.py $sameBuild $paired
python tests/gui/benchmarks/review-framing.py $sameBuildSelection $pairedSelection
```

`review.json` 把每个指标的三次配对差和同版自比最大绝对差放在一起，以微秒为单位。超过范围且变慢的轮次至少有两次时，`recheck` 为真。换一个目录复测三对，回看异常轮次的原始时间线、实际输入间隔与丢帧，保留初次记录。

复查拖动抖动时，单独为原版与候选各运行 `run-framing.ps1 -Diagnostics -IncludePausedGrid`，再用 `python tests/gui/benchmarks/framing-diagnostics.py --include-paused-grid $beforeReport $afterReport`。它对 F7 收起的网格和 4K 各测两遍。`drag.handlerUs` 是 80 次移动消息自派发到返回的耗时，`dispatchIntervalsUs` 是实际派发间隔，`swapIntervalsUs` 是取景有变化的交换间隔。`longest` 给出最长间隔内的输入和绘制事件。改测 F7 打开时，为两条命令分别添加 `-DiagnosticPanel open` 和 `--panel open`。诊断时启用了心跳和逐次采样，另列结果。

### F7 位置框和按需底图

同一 Release 构建先跑三对纯位置框，再对比位置框和按需底图。测试进程在首次显示导航前断开底图更新信号来取得纯位置框，保留相同的窗口、控件、焦点移动和绘制路径。此开关只用于测量。各批使用新目录，运行时不要并行编译或运行其他窗口测试。

```powershell
cmake --build $build --target zopana_navigation_trace
$rev = git rev-parse HEAD
$tool = 'tests/gui/benchmarks/compare-navigation.py'
$base = "$build/reports/map-self-1"
$pair = "$build/reports/map-pair-1"
python $tool $build $fixtures $base --qt $qt --revision $rev --self-compare
python $tool $build $fixtures $pair --qt $qt --revision $rev
python tests/gui/benchmarks/review-framing.py $base $pair
python $tool $build $fixtures "$build/reports/map-stress-1" --qt $qt --revision $rev --stress
```

- 暂停网格与 4K 都定位在 1 秒，另测正常播放的 4K。以 8× 存入横向焦点 0.35 和 0.65，纵向均为 0.5。打开导航，等待首次绘制，再静置一秒。实际派发 80 次鼠标移动，焦点从 0.5 到 0.7 再返回，目标间隔 16 ms。交替调用两处取景共 12 次。每次恢复都需恰好一次有效交换，播放时间和状态单独核对。
- `results.json` 中 `openUs`、`mapPaintUs`、`imagePaintUs`、`inputs`、`swaps` 采用同一单调时钟。`comparison.json` 中的绘制响应已减去打开时刻。保存耗时计到共享动作返回，调用位置通过卡片按钮。拖动与调用取景计到目标画面首次交换，不计重复交换。4 ms 心跳记录事件循环最长间隔，含检查点采样。交换和绘制时刻均不能代表实际屏幕呈现。
- `NavigationPreview` 安排一次定时器计为请求，未到期撤回计取消，已完成的无效回复计过期。命中是刷新时沿用当前底图的次数。`VideoWidget` 在小图缓冲执行 `toImage()` 前计实际读回。`Player` 统计成功初始化的播放实例。打开前、静止前后、拖动后、调用后与切回播放页均保存计数和进程资源。脚本拒绝同帧重复取图、播放取图或关闭后仍持有图像。迟到回包与上下文重建另见 `gui.playback.reference_images` 的 `navigation-races.json`。
- `--stress` 在固定窗口和同一暂停长片上分别运行两组 96 轮。每轮存入或覆盖两个位置、切到画面页、往返拖动、调用两处、回到播放页并适窗。每 4 轮采样，末轮后静置 3 秒，检查私有字节、句柄、USER、GDI、Qt 视频区帧缓冲和释放计数。长测结果写入 `stress.json`。可为原命令追加 `--summarize-only`，用已有原始数据重新核对与汇总。

### 单独测量框选

```powershell
foreach ($n in 1..3) {
    & ./tests/gui/benchmarks/run-framing.ps1 -BuildDir $build -FixtureDir $fixtures -QtRoot $qt `
        -Revision (git rev-parse HEAD) -ReportDir "$build/reports/selection-$n" -Selection
}
python ./tests/gui/benchmarks/framing-evidence.py --selection "$build/reports"
```

从适窗开始，拖动 36 步，事件之间处理 16 ms 消息。每次移动只更新辅助框。检查拖动期间取景通知为零，松开只提交一次。按住看全图、释放、撤销后，核对四次取景交换依次为新取景、全图、新取景和初始取景。分别记录首次移动到轮廓收到绘制事件的 `firstOutlinePaintUs`、松开和撤销到取景交换的 `releaseToSwapUs` 与 `undoToSwapUs`。绘制事件只能说明开始绘制。`selection-summary.json` 保留每轮结果以及三轮中位数（ms）和累计丢帧数。

需要看回放时，另选新目录，在单次命令后加 `-Record`，可与 `-Selection` 合用。需要 Qt JPEG 插件与支持 `libx264` 的 FFmpeg。测量程序每隔约 25 ms 用 `QWidget::grab()` 读取自己的主窗口，将实际采样时间存入 `windowFrameTimesMs`。操作结束后按采样间隔编码 `window.mp4`，自动清理临时图像。全程不采集桌面、其他窗口或声音。

回放用于检查画面回跳、残影和辅助框消失的时机。录制增加了图像读取和写盘开销，框选录制还延长了各状态的停留时间。它只反映 Qt 合成画面的先后顺序，不能据此判断显示器卡顿或输入延迟。常规计时不启用录制，汇总程序会拒绝录制数据。

### 2026-12-26 取景样本

播放器代码从 `4e540b2` 到 `716ef20`，常规对照两边均用 `8413ddf` 的 `framing.cpp`。Windows 11 x64、i7-12700KF、RTX 4070 Ti SUPER、Qt 6.11.3、libmpv 0.42.0 软件解码，59.997 Hz、DPR 2，视频区 1920 × 1060 物理像素。下表为前台首组三轮中位数（ms）。框选和撤销用新增的测量程序另跑三轮。

| 场景 | 连续拖动间隔，旧 → 新 | 按住看全图，旧 → 新 | 框选松开至交换 | 撤销至交换 |
| --- | ---: | ---: | ---: | ---: |
| 网格暂停，F7 收起 | 16.66 → 16.66 | 17.47 → 22.63 | 5.51 | 4.93 |
| 网格暂停，F7 打开 | 16.67 → 16.67 | 16.09 → 21.16 | 6.20 | 5.83 |
| 4K 播放，F7 收起 | 33.35 → 33.39 | 42.16 → 44.03 | 34.38 | 31.57 |
| 4K 播放，F7 打开 | 33.37 → 33.38 | 34.42 → 50.16 | 43.94 | 37.22 |

这组数字仅用于复查同机现象。新旧版前台都有长停顿。新版第三轮 4K 收起 F7 时首次取景交换一度用时 9.138 秒，整段新增 271 帧呈现丢失、0 帧解码丢失。复测三轮该场景共新增 1 帧呈现丢失。两组独立后台桌面对照均无新增丢帧，但网格片的全图预览耗时仍增加。试过把辅助框控件缩到描边范围，三轮复查未能稳定降低耗时，保留原有绘制范围。

## 换片与取景长测

在两份独立 Release 源码中用同一版 `tests/gui/playback/integration.cpp` 和 `Player` 的 `DecoderThreadProbe` 测试友元构建 `zopana_playback_release`。准备基础素材及同级的 `zopana-ui-m2-v1/long-grid.mp4`。在仓库根目录执行，`$baseline` 和 `$build` 为两个构建目录，示例屏幕原生缩放为 200%。

```powershell
python tests/gui/benchmarks/compare-stress.py $baseline $build $fixtures "$build/reports/stress-1" --qt $qt --native-dpr 2
```

每组单独创建后台桌面和进程，保持有效 DPR 1。`framing` 只在一段暂停视频中重复取景和参考帧操作，`switch` 在固定窗口中快速换片，`mixed` 另加窗口、停靠、全屏、旋转和取景。各组先跑自动线程的基线、候选，再按相反顺序跑原有策略。`vd-lavc-threads` 读回 0 代表自动，不能用来推断解码器实际启动的线程数。超过 8 个逻辑处理器时，已知不超过 720p 的片子重播才设为 8。

每 4 轮在暂停状态采样，`summary.json` 保留环境、输入校验值、第 12、32、64、96 轮、采样峰值和最后等待 3 秒的资源值，`12-32` 等字段表示后者减前者。`--groups switch mixed` 可在新目录复查指定组，`--summarize-only` 可重新核对已有数据。另跑 `gui.playback.integration`，按原 32 轮的第 12 至 32 轮判定私有内存、句柄、GDI 和 USER 增量。长测不替代它。

### 固定参考与滑动对比的资源复查

使用包含原始 `switch` 组的基线和含新增组的候选。出现持续增长时，在新的目录按反序复测。两次命令的实际顺序均写入对应的 `summary.json`。

```powershell
python tests/gui/benchmarks/compare-stress.py $before $build $fixtures "$root/inspection-stress" --inspection --qt $qt --native-dpr 2
python tests/gui/benchmarks/compare-stress.py $before $build $fixtures "$root/inspection-reverse" --inspection --reverse --qt $qt --native-dpr 2
```

先比较两版原有换片轨迹。再用候选跑只换片的 `idle-switch`、同片固定与滑动的 `pin-fixed` / `compare-fixed`、固定或滑动后直接换片的 `pin-switch` / `compare-switch`。每组独立进程，新增组每轮停留至少 350 ms，`roundTimes` 分列实际动作与停留时间。每四轮及最后静置三秒后检查参考图、对照层、鼠标捕获、请求、播放器数量、纹理及有效帧缓冲。对照 12→32、32→64 和 64→96 轮的增长，单列原有集成检查的结果。

## 4K 逐帧定位

单独运行逐帧扩展测量，在新输出目录保留原六个采样点及两个关键帧附近的对照。默认的 `gui.playback.frame_step` 仍只测六点。

```powershell
cmake --build $build --target zopana_playback_frames
& ./tests/gui/playback/run-frame-step.ps1 -Study -BuildDir $build -FixtureDir $fixtures -QtRoot $qt -ReportDir "$build/reports/steps-1"
```

未指定 `-StudyMedia` 时使用原片 `motion-4k.mp4`。从 FFprobe 的 `key_frame` 标记选出前后各有两帧的关键帧，取合格列表约三分之一和三分之二处。分别定位取得前后五帧的图像样本。从四个起点独立定位后退一步（`after-seek`），再连续后退四步（`backward`）、连续前进四步（`forward`）。每次都等上一操作完成，核对暂停状态、命令数量、时间戳、向前补读次数和已交换图像的七行像素。

```powershell
python tests/gui/benchmarks/compare-steps.py $build $fixtures "$build/reports/gop-1" --qt $qt
```

脚本将同一段原始 4K 30 fps 图像分成三路编码为 H.264。三路仅改变关键帧间隔（30、90、250），编码命令见 `encode.json`。连同原片共四段，在独立后台桌面按正序、逆序、正序各跑一轮。`4k-timings.json` 记录起点和目标距最近一个不晚于它的关键帧的帧数，以及按键到播放恢复事件、目标帧交换、应用时间更新的间隔。没有恢复事件时省略对应时间。

`summary.json` 的 `byFrame` 按六个固定起始帧统计，`byKeyDistance` 按动作和目标帧距前一关键帧的距离统计。只在整组都有观测值时报告该项中位数，缺失次数按动作单列。可用 `--summarize-only` 复查完整目录。交换信号不能证明屏幕已显示该帧。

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
