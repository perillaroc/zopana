# Zopana 测试

`headless/` 中的用例可以在没有桌面的 Windows x64 上无人值守运行。Qt 模型和设置检查使用隔离的临时目录及 offscreen 平台。`gui/` 使用真实 Qt 窗口、libmpv 和 OpenGL，按播放、播放列表、设置、界面和打包组织。`gui/manual/` 保存需要操作人确认的项目。

## 播放诊断

`gui.interface.main_window` 从空窗口打开第一条视频，检查正常起播没有额外的零秒定位。`gui.playlist.queue` 用 libmpv 的 `on_load` 钩子暂缓文件加载，检查同目录剧集入队后仍有计时和停止提示，取消后迟到的事件不会恢复播放。截图保存在 `reports/playlist.queue-*/dpi-*/slow-open.png`。

文件打开到载入、报错或停止用时至少一秒时，标准错误流输出 \`slow open\`。\`before-submit\` 包含同名字幕查找、渲染器准备和前序命令等待，\`after-submit\` 从提交 \`loadfile\` 计到播放器切换状态。两者均以毫秒计。载入完成后到首帧显示、片头跳过或恢复进度的时间另计。

[换片、卡顿和解码对照](gui/benchmarks/README.md)单独运行。先用 `headless.reports.playback` 检查记录和判定逻辑，再在独立桌面运行相应测量。保留普通软件解码回归及原有资源上限。单独运行的探针和注入复测不额外计入 CTest 通过数。

[主窗口呈现对照](gui/presentation/README.md)另用独立目录比较 WGL 和 D3D11。两个构建均用软件解码，不改正常播放器的呈现方式。

## 多语言回归

`headless.i18n.language` 和 `headless.i18n.catalogs` 检查偏好、回退、嵌入资源、单复数和空译文。`gui.i18n.language` 在 100%、125%、150%、200% 下分别执行英文 → 简中 → 英文，逐次启动新进程，在 `reports/i18n.language-*/` 保存窗口截图。既有中文文案断言使用显式简中译表。`gui.packaging.languages` 用独立配置验证便携 ZIP 中实际播放器的两种界面语言。

## 构建和运行

在 VS 2022 x64 Developer PowerShell 7 中从源码仓库根目录运行。设置 [Qt 和 libmpv 路径](../docs/development/build.md)。准备 Python 3、FFmpeg，运行窗口测试还需要 FFprobe、Pillow、NumPy 和已解锁的 Windows 桌面。

```powershell
$build = 'build/test'
$fixtures = [IO.Path]::GetFullPath((Join-Path $PWD '../../test-media/zopana-ui-v1'))
cmake -S . -B $build -G Ninja -DCMAKE_CXX_COMPILER=cl -DCMAKE_BUILD_TYPE:STRING=Release `
    "-DCMAKE_PREFIX_PATH=$qt" "-DMPV_ROOT:PATH=$mpv" -DBUILD_TESTING=ON "-DZOPANA_TEST_MEDIA:PATH=$fixtures"
cmake --build $build
& ./packaging/package-windows.ps1 -BuildDir $build -QtRoot $qt -MpvRoot $mpv -OutputDir "$build/dist"
ctest --test-dir $build -L headless --output-on-failure
ctest --test-dir $build -L gui -j 1 --output-on-failure
```

仅跑无窗口功能测试时，构建 `tests_headless` 目标，使用 `-L headless -LE packaging`。CI 使用全部 headless 用例。打包脚本要求新的输出目录。要验证其他输出目录，配置 `-DZOPANA_TEST_ARCHIVE:FILEPATH=<完整 ZIP 路径>`，同目录需要配套的 SHA-256 和 staging 文件夹。

用 `ctest --test-dir $build -N` 列出用例。用 `-R 'headless\.settings'` 或 `-R '^gui\.playback\.seek$'` 复跑单组。窗口测试串行占用桌面，按需自动校准原生 DPR，保留 100%、150%、200% 的原有覆盖。窗口验证期间让测试进程获得焦点，剪贴板用例会写入系统剪贴板。CTest 的日志在构建目录 `Testing/Temporary/`，窗口用例将日志、截图和独立配置保存在构建目录的 `reports/<用例名>-<运行编号>/` 下。

## Windows 后台桌面

日常回归可将窗口放到当前登录会话的独立 Win32 桌面。需要 Python 的可选 `pywin32` 包。Qt 继续使用 `windows` 平台和真实 OpenGL 驱动，测试结束后关闭桌面句柄。创建失败时会直接报告错误，不会改用当前桌面。可先查看已标记的用例，再按需运行。

```powershell
ctest --test-dir $build -N -L '^background$'
python tests/gui/run-background.py ctest $build -R 'control_window|renderer_recovery|reference_images'
python tests/gui/run-background.py ctest $build --log "$build/background.log" --junit "$build/background.xml"
```

每批从 CTest 注册表读取名称，每项单独运行并保留日志和 JUnit。默认批次目录为 `$build/reports/background-<编号>`，也可指定新的 `--batch`。`state.json` 按名称保留历次结果，未返回完整 JUnit 的用例按中断处理。`--resume` 只运行中断和未开始的项目，`--retry-failed` 只复测当前失败项目。两者都沿用原筛选。提交、注册命令、程序、脚本或输入变更时另开新批，避免合并不同构建。显式指定的日志和 JUnit 文件须为新路径。状态文件被短暂占用时，会在约 0.62 秒内重试替换，避免覆盖前一份有效清单。持续占用时停止并保留错误，不自动重跑用例。

可加 `--stop-on-failure` 让后台批次在首个失败的用例后停止。先保存该用例的日志、状态和汇总 JUnit，未启动的项目保留原状态。该选项可在新建、续跑或失败复测时启用，后续同批运行沿用。默认逐项跑完所选用例。多个用例共用程序、需要先排查失败原因时，建议启用此选项。

如果某个后台用例在当前构建中不能运行，在创建批次时加 `--leave-pending 完整用例名`。可重复指定多个不同名称，至少保留一项可运行的用例。与 `-R` 筛选不同，这些名称仍在批次登记表内，尝试记录为空，整轮核验会将其列为未测。续跑和失败复测沿用本批设置。即使其他项目都通过，该批仍返回非零退出码。恢复条件后另开新批。

```powershell
$batch = "$build/reports/background-01"
python tests/gui/run-background.py ctest $build --batch $batch
python tests/gui/run-background.py ctest $build --resume $batch
python tests/gui/run-background.py ctest $build --retry-failed $batch
```

后台桌面不会切换当前输入桌面。音频设备、GPU 和同一窗口站的剪贴板仍共享。需要真实鼠标位置、系统按键或剪贴板的用例留在前台。便携包语言检查通过 Windows UI Automation 读取另一个进程的控件名称，启动检查通过外部进程请求关闭主窗。在非输入桌面遇到过控件读取失败和退出超时，因此这两项也留在前台。用 `ctest --test-dir $build -L '^gui$' -LE '^background$' -j 1 --output-on-failure` 单独运行这些用例，完整桌面回归仍用上面的 `-L gui` 命令。新增用例须确认不占用用户输入或剪贴板，并在独立桌面验证后再在 [CMake 注册表](CMakeLists.txt)中标记 `background`。

[画面取景基准](gui/benchmarks/README.md)也支持这个入口。同一组数据使用同一种桌面环境，后台的缓冲交换耗时不能代表显示器呈现时间。

## 分组核对整轮回归

完整构建并打包后，使用同一个构建目录和新的报告目录。先保存注册表。以下示例在后台失败时停止。可先运行下方的 `verify-ctest.py` 查看未完成项，续跑后用新的输出路径再次核对。最后一组需要解锁的输入桌面，会实际使用鼠标、键盘和系统剪贴板。

```powershell
$run = Join-Path $build ('reports/check-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $run -ErrorAction Stop | Out-Null
ctest --test-dir $build --show-only=json-v1 | Set-Content "$run/registered.json" -Encoding utf8
ctest --test-dir $build -L '^headless$' --output-on-failure --output-junit "$run/headless.xml"
python tests/gui/run-background.py ctest $build --batch "$run/background" --log "$run/background.log" --junit "$run/background.xml" --stop-on-failure
if ($LASTEXITCODE -ne 0) { throw '请先核对后台记录，输入桌面组尚未启动。' }
ctest --test-dir $build -L '^gui$' -LE '^background$' -j 1 --output-on-failure --output-junit "$run/foreground.xml"
python tests/verify-ctest.py $run --build $build
```

`verify-ctest.py` 按注册名称和标签划分三组，核对每份 JUnit 与后台的逐项尝试记录。它会拒绝重复名称、错组、无效标签、零检查的通过报告、后台命令变化或汇总与单项结果不符。`--build` 还会在结束时复核后台批次中的程序与 libmpv 哈希。若程序有增加、缺失或变化，本批不能算完整通过，须分开保留原批和新构建结果。离线查看存档时可省略 `--build`，此时 `programChanges` 为 `null`。每次核对只写新文件，默认输出 `coverage.json`。缺项、跳过、失败或中断尚未解决时退出码非零。首轮记录保留未开始项。续跑包括被中断的用例和中断后首次执行的用例。

后台续跑与失败复测分别用上面的 `--resume "$run/background"` 和 `--retry-failed "$run/background"`，不要复用首次输出路径。前台和无窗口失败时，按名称单独复测并保留新的 JUnit。再次核对时用 `--retry-foreground` 或 `--retry-headless` 按顺序逐份追加，并为 `--output` 指定新路径。例如，仅前台的 `gui.interface.opacity` 首轮失败时可用以下命令。

```powershell
ctest --test-dir $build -R '^gui\.interface\.opacity$' --output-on-failure --output-junit "$run/opacity-retry.xml"
python tests/verify-ctest.py $run --build $build --retry-foreground "$run/opacity-retry.xml" --output "$run/coverage-retry.json"
```

## 覆盖范围

| 功能 | 无窗口用例 | 窗口用例 |
| --- | --- | --- |
| 播放 | 时间输入、片头片尾边界、画面缩放与平移几何 | 全屏与输入、逐帧及参考画面、跳转与章节、旋转、重复播放、音轨字幕、截图、渲染器恢复 |
| 取景 | 物理像素倍率与裁切、奇偶宽分界、ARGB 列拼接及无效输入 | 实际像素、降采样、四向旋转、跨缩放截图、暂停滑动对比、失效与迟到回调、双语与按键焦点 |
| 播放列表 | 模型与稳定 ID、当前项标识、11 个排序字段、随机队列、关联文件名、M3U8、元数据工作进程 | 筛选与列表行、片单导入导出、千项排序、取消与超时、独立列表与进程退出 |
| 设置 | 旧配置迁移、偏好合并与重置、未知字段、原子保存、目录写保护、历史与断点 | 设置对话框、快捷键、偏好重启、跨 DPI 和强制退出后的恢复 |
| 界面 | 图标来源与许可证 | 主窗口和主题对比度、拖边缩放、顶栏不透明度、控制小窗、剪贴板、关于对话框、渲染像素及压力检查 |
| 发布 | ZIP、SHA-256、逐文件清单、与 staging 及链接产物比对 | 便携程序启动、实际 DLL 加载、部署环境播放和退出 |

`gui.interface.resize` 在 100%、125%、150%、200% 有效缩放下，向真实窗口发送原生消息，检查四边四角命中、拖动期间预览与窗口的矩形、播放时序、列表布局与设置保存。取消路径按 Windows 先释放捕获、再恢复矩形的顺序检查，另测隐藏窗口、缺少结束消息和停止出帧时能否恢复。用[桌面录屏](gui/benchmarks/README.md#主窗口拖边缩放)和[人工步骤](gui/manual/README.md#拖边缩放)检查回跳、冻结和闪烁。

`gui.interface.opacity` 在 100%、125%、150% 缩放下检查顶栏布局、窗口命中区域、滑块操作、悬停提示、拖动时的画面提示、全屏拖动和截图像素。运行 `gui.settings.restart`、`gui.settings.preferences` 和 `gui.settings.dialog` 检查不透明度的重启恢复与重置。`gui.interface.clipboard_fit` 和 `gui.interface.clipboard_crop` 对比 100% 与 60% 下的复制结果。

`gui.interface.topmost` 在 100%、125%、150% 缩放下检查顶栏四种置顶图标、播放与暂停、窗口焦点、最大化与沉浸式全屏切换、Windows 实际置顶状态和模式保存。`gui.settings.restart` 和 `gui.settings.fullscreen_restart` 检查关闭窗口后重启能否恢复全屏置顶模式。

复查取景功能时，先运行无窗口的几何和拼图检查，再在后台运行同一构建的窗口专项。

```powershell
ctest --test-dir $build -R '^headless\.playback\.(view_geometry|frame_comparison)$' --no-tests=error --output-on-failure
python tests/gui/run-background.py ctest $build -R '^gui\.(playback\.(rotation|reference_images)|interface\.control_window|i18n\.language)$'
```

`tests/fixtures/inspection.py` 生成无损像素刻度及带帧号的相邻画面。`gui.playback.rotation` 在四档缩放、四个方向逐一核对中心和四角的单像素刻度。旋转后先等暂停画面的缓冲版本连续稳定 200 ms，最长等 3 秒。每次暂存与调回都要求版本、视图和像素完全相同。报告的 `pixelSources` 与 `pixelRulers` 分别记录等待期间与操作前后的版本。`gui.playback.reference_images` 另在四档缩放下对比 0、1、四分之一、中点、四分之三、倒数第一列和最右边界。每档的 `comparison-*/pixel-differences.json` 单列 PNG、复制输入、屏幕可见区域及前台实际剪贴板（如有）的结果。对照时还检查键盘微调、失焦与中断、窗口切换、渲染恢复及导航晚到结果。计时与 96 轮诊断见[两版对照与新增动作](gui/benchmarks/README.md#两版对照与新增动作)和[资源复查](gui/benchmarks/README.md#固定参考与滑动对比的资源复查)。

逐帧、超时恢复、慢写设置与重启、参考帧和滑动对比使用同一套[执行脚本](gui/playback/run-frame-step.ps1)。每个进程都必须正常退出、至少完成一次断言，并在日志里留下相应的完成标记。遇到空日志或中途退出时，先检查本次的 `probe.log`、`restart.log` 或 `comparison-*.log`。4K 计时模式另核对 30 个样本和最后的正向补读断言。

`gui.interface.control_window` 覆盖导航图焦点与拖动、两处位置的调用和移除、短按预览与长按恢复，以及暂停帧重绘期间的缩略图复用。`gui.i18n.language` 检查四档缩放下的中英文布局、显示方式与快捷键搜索。

`gui.playback.reference_images` 在同一段标记视频中核对固定参考帧、取消框选、提交、撤销和临时全图预览。它比较完整画面 PNG、当前取景 PNG 和传给复制动作的像素，不访问系统剪贴板。`gui.playback.reference_frame` 还会把图像写入系统剪贴板并读回。桌面拒绝访问时，单独记录该项和两个 `gui.interface.clipboard_*` 用例，在具备剪贴板权限的会话中复测。

`gui.playback.rotation` 使用相同四档缩放。每档在横片、竖片、非方形像素、旋转元数据、正方形和三种外挂字幕下分别验证四个角度的框选、全图轮廓、释放和撤销。`results.json` 的 `selections` 记录逻辑选区投影误差换算成的物理像素数。`gui.interface.control_window` 在测试进程内模拟纹理缩小和全部分配失败，检查适窗降级与同尺寸恢复。`gui.playback.integration` 的 32 轮混合操作包含替换参考帧、框选、预览与撤销，保留每四轮的资源检查点。

`gui.playback.rotation` 的 `stalledOpen` 用例从暂停的纯音频切到有旋转元数据的视频。在提交打开命令后暂缓 GUI 事件，用第二个 libmpv 客户端确认新条目已经开始并产生呈现丢帧。放行后从首次匹配交换直接读取四角像素，检查条目、旋转、暂停位置及命令数，不能靠重新打开或额外定位恢复。随后再发起一次检查，在回复前切到网格片，确认旧回复成功但已过期，不能触发旧画面重绘。测试程序的 `--stalled-open` 模式只运行这一项。报告中 `heldMs` 是故意阻塞的时长，`firstUs` 从放行算起，`dropChecks` 是应用异步查询丢帧数的次数。

`gui.playback.integration` 还会读回每个文件的 `vd-lavc-threads`，分别检查首次打开、小视频重播、渲染恢复、换到 4K 和重播 4K。比较第 12 轮与第 32 轮暂停后的资源采样，进程私有内存增量上限为 32 MiB。若超限，保留 `stress.json` 的八组数据，并分别复测连续换片和单片取景。[重播解码规则](../docs/development/reference.md#replay-threads)

合成素材共用工作区 `test-media/`。新工作区可在空目录依次生成下列四个素材库，已有库可直接复用。

```powershell
$media = '../../test-media'
python tests/fixtures/base.py "$media/zopana-ui-v1"
python tests/fixtures/seek.py "$media/zopana-ui-m2-v1" --base "$media/zopana-ui-v1"
python tests/fixtures/playlist.py "$media/zopana-ui-m3-v1" --base "$media/zopana-ui-v1"
python tests/fixtures/tracks.py "$media/zopana-ui-m4-v1" --base "$media/zopana-ui-v1"
```

[独立 Windows、物理输入和双屏人工验收](gui/manual/README.md) · [指定历史基线的性能对照](gui/benchmarks/README.md)
