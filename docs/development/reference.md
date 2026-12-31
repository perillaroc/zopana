# 源码与配置

## 配置与历史文件 {#settings-files}

应用和组织标识固定为 `zopana`。文件位于 Qt 为当前 Windows 用户选择的目录中，便携版也使用这些目录。

| 文件 | 位置 |
| --- | --- |
| 设置 | `QStandardPaths::AppConfigLocation/settings.ini` |
| 播放历史 | `QStandardPaths::AppLocalDataLocation/history.json` |

`settings.ini` 的当前 schema 为 2。旧配置读取时使用已有合法值，缺失或无效字段取默认值。首次成功保存旧配置时写入 `schemaVersion=2`，更高的已有版本号和未知字段均保留。有效自定义键优先于与其冲突的普通默认键，显式清空的绑定也会保留。

设置对话框应用时将已编辑字段与当前运行时偏好合并，再原子替换 INI。运行时偏好变更在约 700 ms 后合并保存，正常关闭时补存。画面缩放与拖动仅在本次运行中生效，旧版本的取景字段会在保存配置时移除。两处暂存取景只在当前视频中保留倍率和内容中心。换片和停止时清空，两处取景和导航图都不会写入配置或历史。历史 JSON 由工作线程单独写入。保存失败时播放器会提示，当前播放仍可继续。[应用设置和历史操作](../guide/settings.md)

表中字段名使用 QSettings 的 `组/键` 写法。

| 偏好 | 字段 | 默认值 |
| --- | --- | --- |
| 定位步长 | `playback/seekSmallSeconds`、`playback/seekMediumSeconds`、`playback/seekLargeSeconds` | 5、30、60，分别接受 1–3600 的整数秒 |
| 跳略开关 | `skip/enabled`、`skip/introEnabled`、`skip/outroEnabled` | 均为 `false` |
| 跳略秒数 | `skip/introSeconds`、`skip/outroSeconds` | 均为 `0`，接受 0–86400 的整数秒 |
| 倍速与保持音调 | `playback/speed`、`playback/pitchCorrection` | `1`、`true` |
| 音量与静音 | `audio/volume`、`audio/muted` | `100`（百分比 0–100）、`false` |
| 循环和随机播放 | `playback/repeatMode`、`playback/shuffleEnabled` | `none`、`false`，循环枚举为 `none`、`one`、`all` |
| 上次列表排序 | `playlist/sortField`、`playlist/sortDirection` | `fileName`、`ascending`；只保存条件，队列路径、行序和元数据均在内存中 |
| 字幕显隐、音频和字幕延迟 | `tracks/subtitleVisible`、`tracks/audioDelay`、`tracks/subtitleDelay` | `true`、`0`、`0`，延迟单位为秒 |
| 界面语言 | `ui/language` | `system` 跟随系统，`en` 为英文，`zh-CN` 为简体中文。下次启动时生效 |
| 字幕字体和轨道语言 | `tracks/subtitleScale`、`tracks/audioLanguages`、`tracks/subtitleLanguages` | `1`（范围 0.5–2）、两个空字符串；语言为逗号分隔的代码 |
| 普通窗口几何和最大化 | `window/normalGeometry`、`window/maximized` | 空矩形（由应用放置）、`false` |
| 主窗口置顶模式 | `window/topmostMode` | 默认 `off`，另有 `always`、`playing`、`fullscreen`。缺失或无效时读取旧键 `window/alwaysOnTop`，保存时仅 `always` 将旧键写为 `true`。 |
| 列表布局与几何 | `playlist/detached`、`playlist/visible`、`playlist/dockWidth`、`playlist/normalGeometry` | `false`、`false`、320 逻辑像素、空矩形 |
| 旋转和换片取景 | `video/userRotationDeg`、`video/autoRotateLandscape`、`video/resetViewOnOpen` | `0`、`false`、`false`，额外角度接受 0、90、180、270 |
| 视频比例窗口 | `window/sizePolicy`、`window/lastVideoScale` | `lastGeometry`、`1`，另有 `videoScale` 和 `fitWorkArea` 策略，比例接受 0.5、1、1.5、2 |
| 鼠标模式 | `input/standardMode` | `false`（缩放拖动） |
| 快捷键 | `shortcuts/<动作 ID>` | 缺少覆盖时使用动作默认键 |
| 截图目录 | `capture/directory` | Windows 图片目录的 `zopana` 子目录 |
| 播放历史及断点策略 | `history/enabled`、`history/resumePolicy` | `false`、`0`（询问；`1` 总是继续，`2` 从头） |

## 队列重播的解码线程 {#replay-threads}

播放器使用软件解码。首次打开时，libmpv 自动选择解码线程数。播放过的队列条目会在内存里记住上次确认的画面尺寸。若长边不超过 1280、短边不超过 720，且 Qt 报告可用逻辑处理器超过 8 个，重播该条目时通过 `loadfile` 单独指定 `vd-lavc-threads=8`，减少反复切换视频时的内存增长。其他情况仍由 libmpv 选择。检测到文件版本改变时清除尺寸记录。尺寸不写入设置或历史文件。

## 播放诊断 {#playback-diagnostics}

工具按钮通过 `PlayerActions::bindButton` 关联默认动作。先明确按钮的弹出模式，再绑定动作，防止 Qt 6.11.3 在更新动作状态时反复连接 `QAction::changed`。需要菜单的按钮保留各自的弹出方式。主窗回归会反复更新动作，并检查信号接收数量是否稳定。

反复换片时，进程私有内存仍可能增长。可用 `tests/gui/benchmarks/switch_memory.py` 比较同片静置、重开和换片，再用 `wgl_memory.py` 单独检查窗口绘制与线程的影响。单次交换的对照须分别记录预热和中点是否调用 `SwapBuffers`。一次交换就可能影响之后创建的多批线程。播放器中以每次确认加载为单位，单列暂停和释放后的余量。可测堆、工作集和私有字节存在重叠，不能相加。

暂停换片时，窗口可能在 libmpv 的首帧呈现超时之后才处理更新。新视频输出已确认、取景有效且没有可用帧时，`VideoWidget` 通知 `Player` 异步查询 `frame-drop-count`。仅当当前播放和变换仍有效且有呈现丢帧时才尝试重绘。验证见 `gui.playback.rotation` 中的 `stalledOpen`。其中的 `dropEvents` 按请求号记录缺帧通知、查询、回复与变换版本。只有提交后一直没有回复的请求才计为未完成。

滚轮缩放在动画启动时先算出一步取景，下一次绘制即可显示变化。锚点和目标倍率沿用原来的算法。平移期间缩放提示到期时，在下一次取景变化时隐藏。如果没有继续移动，32 ms 定时器负责隐藏。新的消息会取消上一次待处理的隐藏操作。框选与全图预览把半透明深色轮廓分段绘制，减少细线触发 Qt 并行绘制的开销。白色轮廓仍一次画完，保持虚线相位连续。

独立的呈现实验保留相同的 libmpv 软件解码，比较默认的 QOpenGLWidget 与使用离屏 OpenGL 和 D3D11 的 QRhiWidget。D3D11 只在单独的测试构建中启用，需要对应版本的 Qt 私有头文件。先用短组验证片号、帧号及完整 RGB，再关闭读回，按同一时钟对照同片静置、重开和交替换片。分别报告初始占用、后段增速、显存、CPU 和窗口提交时间。排除回退样本。提交信号只能说明 Qt 已提交画面。复查慢加载时，另加 `-TraceLoads` 单独跟踪命令提交、文件就绪、窗口提交及主线程心跳。可用 `-EventLoop` 区分 Qt Test 轮询等待，或用 `-TraceEngine` 按条目关联独立的引擎事件。启动方法和注入检查见源码中的 `tests/gui/presentation/README.md`。

`tests/gui/benchmarks/stalls.py` 按操作记录输入、绘制和交换时间。启用 `--phases` 后，F7 导航单独记录位置框、底图等待、缩小和读回、排队及绘制。拖动对照时，以请求的分界列为原响应终点，再按同一条输入关联后续合成和交换。两个终点的慢例可能重叠。暂停和播放分开统计，按相同片源和节奏比较重开与静置。

对照刚打开时，分界手柄可能在目标列之后才绘制。在已完成的分段记录目录上运行 `tests/gui/benchmarks/comparison_events.py`，可独立核对显示参考图、开启对照和四次边界操作从派发到窗口提交的耗时。加 `--drag` 可以从同一检查的基本事件中核对相邻拖动提交，区分输入派发间隔偏差与绘制、合成耗时的变化。无需启用 `--phases`。保存对照图时，诊断摘要的 `saveSchedule` 分别记录 GUI 线程提交任务和工作线程准备文件的耗时。二者可能重叠。

用 `tests/gui/benchmarks/decoded_planes.py` 可以单独核验同一恒定帧率样片在 FFmpeg 软件解码和 D3D11 回传后的逐帧像素，先统一为 NV12 或 P010，再计算校验值。该项不验证播放器输出、字幕或取景。

`decoder_campaign.py` 仅在测量程序内请求软件解码或 D3D11 硬解回传。产品默认仍用软件解码。对照时核对 `hwdec-current`，将回退和路径不明的样本分开。用同一素材分别测软软、硬硬及软硬组合。失败后保留原始记录。具备复测条件时重新测量整对。运行方法见源码中的 `tests/gui/benchmarks/README.md`。

## 维护翻译 {#translations}

界面文案用英文编写。带 `Q_OBJECT` 的类使用 `tr()`，自由函数使用带固定上下文的 `QCoreApplication::translate()`，静态表用 `QT_TRANSLATE_NOOP` 标记。标识符和快捷键作用域与显示文字分开，项目数量使用 `%n`。

运行 `cmake --build $build --target update_translations`，用 Qt Linguist 编辑译表。`translations/zopana_zh_CN.ts` 保存简中译文，`translations/zopana_en.ts` 仅保存英文复数形式。两份译表随源码一并提交。构建播放器后运行 `i18n` 测试。CI 会检查重新提取后译表是否保持不变。

增加语言时，在 `UiTranslations`、`SettingsStore`、设置窗口及 CMake 中登记偏好键值、匹配规则、语言原名和资源。添加应用译表，检查 Qt 标准控件译表，测试启动和切换。

## 源码布局

根目录的 `CMakeLists.txt` 负责应用入口、Qt 和 libmpv 依赖，以及可选的测试。播放器与 C++ 测试程序共用 `zopana_core` 静态库。新增实现文件时，在 `src/CMakeLists.txt` 的相应分组登记。同目录可以直接引用头文件名，跨目录从 `src/` 开始写相对路径，例如 `#include "playback/player.h"`。

| 路径 | 职责 |
| --- | --- |
| `src/main.cpp` | 启动播放器和会话，或进入列表元数据工作进程。 |
| `src/buildinfo.h` | 声明由 CMake 生成的版本信息，“关于”对话框和发布测试共用。 |
| `src/app/` | `SessionController` 管理偏好和窗口恢复。`PlaybackSession` 协调进度记录、断点续播、跳略播放与播完后的列表推进。 |
| `src/playback/` | libmpv 生命周期、异步命令、按文件处理的事件和轨道状态。 |
| `src/video/` | 视频区输入和 OpenGL 渲染，计算适窗、指针锚点及拖动边界。 |
| `src/playlist/` | 队列模型、播放顺序、媒体文件识别、片单读写、文件夹扫描、排序和元数据探测。 |
| `src/capture/` | 完整画面和当前取景截图、后台编码及截图版本校验。 |
| `src/settings/` | 偏好默认值、设置编辑合并、INI 配置与历史 JSON 读写。 |
| `src/ui/` | 主窗口组装各组件、处理 Windows 原生窗口消息，并管理主题。 |
| `src/ui/actions/` | 共享动作、快捷键、菜单树构建和菜单绘制。 |
| `src/ui/controls/` | 播放控制栏、控制小窗、音轨、字幕和截图操作。 |
| `src/ui/dialogs/` | 设置、关于、媒体信息、跳转时间和快捷键帮助对话框。 |
| `src/ui/playlist/` | 列表面板、行样式、停靠与浮动窗口、操作绑定和拖放导入。 |
| `src/ui/window/` | 视频区覆盖层、续播提示、全屏交互、跨屏窗口定位和按视频尺寸调整窗口。 |
| `tests/headless/` | 无窗口运行的存储、播放规则、播放列表、资源与便携包检查。 |
| `tests/gui/` | 使用桌面的播放、输入、渲染和便携包启动检查。`manual/` 保存人工验收清单。 |
| `tests/fixtures/` | 窗口测试使用的媒体生成器。 |
| `packaging/` | Windows 便携包脚本、随包说明和第三方依赖来源。 |

界面组件由 `MainWindow` 组装。`buildPlayerMenus` 返回动态子菜单的引用，`sessionUi()` 提供会话所需的组件引用。新增组件时沿用显式传递的方式。测试仍可通过控件的 `objectName` 定位窗口元素。修改播放列表时，队列规则放在 `PlaylistController`，列表操作与界面状态同步放在 `PlaylistControls`。

构建配置、素材路径和 CTest 入口见[运行测试](./build.md#tests)。

按文件属性或容器信息排序时，`MetadataProbe` 通过 `QProcess` 启动当前程序，使用一对管道传递 JSON 行。一个排序任务逐项读取，只复用一个工作进程；每个容器使用独立的 libmpv 上下文，在解封装时获取信息并关闭音视频输出。取消、超时和退出会终止工作进程。下一次排序会重新核对规范路径、文件大小和修改时间后再复用内存结果。
