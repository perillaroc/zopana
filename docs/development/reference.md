# 源码与配置

## 配置与历史文件 {#settings-files}

应用和组织标识固定为 `zopana`。文件位于 Qt 为当前 Windows 用户选择的目录中，便携版也使用这些目录。

| 文件 | 位置 |
| --- | --- |
| 设置 | `QStandardPaths::AppConfigLocation/settings.ini` |
| 播放历史 | `QStandardPaths::AppLocalDataLocation/history.json` |

`settings.ini` 的当前 schema 为 2。旧配置读取时使用已有合法值，缺失或无效字段取默认值。首次成功保存旧配置时写入 `schemaVersion=2`，更高的已有版本号和未知字段均保留。有效自定义键优先于与其冲突的普通默认键，显式清空的绑定也会保留。

设置对话框应用时将已编辑字段与当前运行时偏好合并，再原子替换 INI。运行时偏好变更在约 700 ms 后合并保存，正常关闭时补存。画面缩放与拖动仅在本次运行中生效，旧版本的取景字段会在保存配置时移除。历史 JSON 由工作线程单独写入。保存失败时播放器会提示，当前播放仍可继续。[应用设置和历史操作](../guide/settings.md)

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
| 字幕字体和轨道语言 | `tracks/subtitleScale`、`tracks/audioLanguages`、`tracks/subtitleLanguages` | `1`（范围 0.5–2）、两个空字符串；语言为逗号分隔的代码 |
| 普通窗口几何、最大化和置顶 | `window/normalGeometry`、`window/maximized`、`window/alwaysOnTop` | 空矩形（由应用放置）、`false`、`false` |
| 列表布局与几何 | `playlist/detached`、`playlist/visible`、`playlist/dockWidth`、`playlist/normalGeometry` | `false`、`false`、320 逻辑像素、空矩形 |
| 旋转和换片取景 | `video/userRotationDeg`、`video/resetViewOnOpen` | `0`、`false`，额外角度接受 0、90、180、270 |
| 视频比例窗口 | `window/sizePolicy`、`window/lastVideoScale` | `lastGeometry`、`1`，另有 `videoScale` 和 `fitWorkArea` 策略，比例接受 0.5、1、1.5、2 |
| 鼠标模式 | `input/standardMode` | `false`（缩放拖动） |
| 快捷键 | `shortcuts/<动作 ID>` | 缺少覆盖时使用动作默认键 |
| 截图目录 | `capture/directory` | Windows 图片目录的 `zopana` 子目录 |
| 播放历史及断点策略 | `history/enabled`、`history/resumePolicy` | `false`、`0`（询问；`1` 总是继续，`2` 从头） |

## 源码布局

正式程序和实验工具链接共享的 `zopana_core` 静态库。根目录的 `CMakeLists.txt` 管理应用入口、依赖和可选验证工具。`src/CMakeLists.txt` 定义核心库，libmpv SDK 通过 `MPV_ROOT` 引用。

| 路径 | 职责 |
| --- | --- |
| `src/main.cpp` | 启动主窗口和播放器，或按内部工作模式读取列表元数据。 |
| `src/ui/` | 主窗口、共享 QAction、控制栏、视频状态页、主题、快捷键帮助及媒体菜单。 |
| `src/playback/` | libmpv 生命周期、异步命令、按文件处理的事件和轨道状态。 |
| `src/video/` | 视频区输入和 OpenGL 渲染，计算适窗、指针锚点及拖动边界。 |
| `src/playlist/` | 播放队列、播放顺序、停靠与独立列表，以及可取消的文件夹扫描、列表排序和元数据探测。 |
| `src/capture/` | 完整画面和当前取景截图、后台编码及截图版本校验。 |
| `src/settings/` | INI 配置、快捷键编辑、窗口记忆、最近文件和断点续播。 |
| `tests/headless/` | 无窗口运行的存储、播放规则、播放列表、资源与便携包检查。 |
| `tests/gui/` | 使用桌面的播放、输入、渲染和便携包启动检查。`manual/` 保存人工验收清单。 |
| `tests/fixtures/` | 窗口测试使用的媒体生成器。 |
| `packaging/` | Windows 便携包脚本、随包说明和第三方依赖来源。 |

构建配置、素材路径和 CTest 入口见[运行测试](./build.md#tests)。

按文件属性或容器信息排序时，`MetadataProbe` 通过 `QProcess` 启动当前程序，使用一对管道传递 JSON 行。一个排序任务逐项读取，只复用一个工作进程；每个容器使用独立的 libmpv 上下文，在解封装时获取信息并关闭音视频输出。取消、超时和退出会终止工作进程。下一次排序会重新核对规范路径、文件大小和修改时间后再复用内存结果。
