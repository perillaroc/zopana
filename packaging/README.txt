zopana · Windows x64

English · 简体中文

The interface follows the system language preferences and falls back to English.
Press F5, open 语言 / Language, and select System default, English or 简体中文.
Click Apply or OK and restart zopana. Audio and subtitle preferences are separate.

Getting started
1. On Windows 11 x64, run the installer and launch zopana from Start. For the portable ZIP, extract the entire folder and open zopana.exe.
2. Click Open File or press Ctrl+O to play a local video using the current Windows audio output.
3. In Zoom and Pan mode, scroll over the video to zoom from 0.1× to 8× and drag to pan at any zoom level. R fits and centers the picture.
4. In Normal Playback mode, scroll for volume in steps of 5 percentage points and drag to move the window. In both modes, Ctrl+scroll zooms and Ctrl+drag pans. Double-click to play or pause. A single click keeps the playback state.
5. Over the video, Space plays or pauses, S stops, M mutes, V switches modes and +/− zooms. Ctrl+G jumps to a time. F1 shows current shortcuts and F7 opens the control window. Use Picture to navigate, save two views, preview the full frame or compare frames.
6. F11 or Enter enters full screen with hidden controls. Move the pointer to the top or bottom edge to reveal them. Maximizing keeps the controls visible. Esc closes one layer at a time.
7. Opening files replaces the queue. Ctrl+Shift+O or Ctrl+drop over the video appends files. Add Folder scans one folder level. Drop SRT, ASS, SSA or VTT files on a loaded video to add subtitles.
8. P toggles the playlist. Detach it from the header and press Ctrl+W in the detached window to hide it.
9. Left/Right seek by 5 seconds, Shift+Left/Right by 30 and Ctrl+Left/Right by 60. PageUp/PageDown switch items. In the playlist, Enter plays, Delete removes and Ctrl+Up/Down reorders.
10. J switches audio tracks, H toggles subtitles, K switches subtitle tracks and Ctrl+L loads external subtitles. The Audio and Subtitles menus control delays and subtitle size.
11. [ and ] change speed. Backspace resets it. D pauses and advances one frame. A and B set loop points at least 0.5 seconds apart. Ctrl+B clears the loop.
12. Ctrl+S saves the full frame without subtitles. Ctrl+Shift+S saves the current view with visible subtitles and black bars. Both save PNGs under Pictures\zopana by default. I shows media information and T toggles Always on Top.
13. The Playback menu controls repeat, shuffle and sorting. Sorting keeps the current video playing. The player saves sort preferences and starts with an empty queue.
14. Press the apostrophe key over the video to configure intro and outro skipping. Shift+apostrophe toggles it. Skipping starts off.
15. Alt+K rotates clockwise, Alt+Shift+K rotates counterclockwise and Ctrl+Alt+K resets extra rotation. Keys 1–5 set the window to 50%, 100%, 150%, 200% or fit the work area.
16. F5 opens Settings. Apply or OK saves changes. Cancel discards unapplied edits. F11, Enter over the video, Esc and Tab are reserved.
17. Playback history starts off. Enable it to keep up to 50 recent files. Resume requires more than 30 seconds played and more than 30 seconds remaining.
18. Speed, pitch, volume, mute, subtitles, mouse mode, rotation and window layout persist. Each launch starts with a centered, fitted picture.

Both packages include Qt, libmpv and the Microsoft Visual C++ x64 runtime. Keep the entire portable folder together. Use Get-FileHash -Algorithm SHA256 in PowerShell to compare a downloaded ZIP or installer with its .sha256 file.

Run a newer installer to upgrade. Uninstall from Windows Settings > Apps > Installed apps. Both packages share the current Windows user's settings and history. Uninstalling keeps these files.

See LICENSE for the Apache License 2.0 covering zopana's own source code. See notices/SOURCES.txt for third-party sources and licenses and notices/manifest.json for file sizes and SHA-256 checksums.

简体中文

界面默认跟随系统，未匹配时使用英文。按 F5 打开「语言 / Language」，选择「跟随系统」、English 或简体中文。点击「应用」或「确定」，下次启动时生效。音轨和字幕语言仍在「音频与字幕」中设置。

启动
1. 在 Windows 11 x64 上运行安装 EXE，然后从开始菜单打开 zopana。使用便携 ZIP 时，请完整解压并双击 zopana.exe。
2. 点击“打开文件”或按 Ctrl+O 选择一段本地视频。播放器使用 Windows 的当前音频输出设备。
3. 点击“暂停”。默认的“缩放拖动”模式下，在视频区上滚放大、下滚缩小，范围为 0.1×–8×。任意倍率下都可以按住左键拖动画面。
4. 在顶栏切到“常规播放”，在视频区上滚一格将音量增加 5 个百分点，按住左键可拖动窗口。两种鼠标模式下均可用 Ctrl+滚轮缩放、Ctrl+左键拖动画面。左键单击保持当前播放状态，双击暂停或继续播放。底栏的进度和音量滑块位于同一行，点击扬声器切换静音。
5. 视频区 S 停止、Space 重播，M 静音，方向键定位或调音量，V 切换模式，+/− 缩放（含数字小键盘），R 恢复适窗。Ctrl+G 输入跳转时间，F1 查看随当前绑定更新的完整快捷键帮助。按 F7 打开控制窗口，在“画面”页定位、保存常看位置、预览全图或逐帧对比。
6. 右上角的全屏和最大化都会铺满屏幕并盖住任务栏。点击全屏，或按 F11、视频区 Enter（含数字小键盘），会隐藏顶栏和底栏。鼠标移到对应边缘可唤出工具条，移开后立即收起。用键盘唤出的工具条在闲置 2.5 秒后隐藏。最大化时顶栏和底栏持续显示。Esc 一次处理一层，退出全屏时恢复进入前的窗口状态。
7. 打开支持多选替换列表；Ctrl+Shift+O 添加，视频区 Ctrl+拖放追加，列表区域按插入线放置。添加文件夹后台扫描一层目录，可取消。可向已加载媒体拖入 SRT/ASS/SSA/VTT 字幕。
8. 按 P 或点击列表按钮切换队列显隐。列表标题区可切换浮动窗口，浮动列表可以单独移动和调整大小，与主窗口共用一个任务栏项目。主窗口最小化和恢复时，已展开的浮动列表随之隐藏和显示。列表中按 Ctrl+W 或点击关闭可收起列表。
9. 视频区和进度条共用三档定位：←/→ 默认 5 秒，Shift+←/→ 默认 30 秒，Ctrl+←/→ 默认 60 秒。底栏后退／前进左键按小步定位，右键切项。视频区 PageUp/PageDown 切项。列表中按 Enter 或双击播放，Delete 移除，Ctrl+方向键上下重排。
10. J 切音轨，H 显隐字幕，K 切字幕轨，Ctrl+L 加载外挂字幕。同目录自动匹配同基名及语言后缀字幕；字幕随画面缩放，放大后可能裁切，R 恢复适窗。音频/字幕菜单提供延迟数值及归零，字幕还可调整字体缩放。
11. [ / ] 调整倍速，Backspace 恢复 1×。播放菜单提供速度预设和保持音调。D 暂停并向前一帧，A/B 设置至少相隔 0.5 秒的区间循环，Ctrl+B 清除；定位到区间外自动清除。
12. Ctrl+S 保存采用播放方向、校正像素比例的完整画面，无字幕或取景裁剪。Ctrl+Shift+S 保存当前取景（含可见字幕和黑边）。两者均无应用提示，后台写入 PNG，默认保存在系统图片目录的 zopana 子目录。I 查看媒体信息；T 只置顶主窗口。
13. 播放菜单提供不循环、单个循环、全部循环，随机播放可独立开启。「列表排序」可按文件属性、时长、标题等排序，也可反转、打乱或恢复添加顺序。排序不会换片；后台读取时可取消。重启只恢复排序条件，队列为空。
14. 播放菜单的「跳略播放」可设置每部媒体通用的片头、片尾跳略秒数，默认关闭。视频区按 ' 打开设置、Shift+' 切换总开关。新开或重播从片头后的时间开始；自动跳过片尾时按循环和随机策略接续。有效断点优先，手动定位到片尾可继续观看。
15. 视频区 Alt+K 顺时针旋转 90°，Alt+Shift+K 逆时针，Ctrl+Alt+K 复位额外角度。1–5 分别应用 50%、100%、150%、200% 或适合工作区。100% 按物理像素计算；屏幕放不下时会限幅。R 只恢复适窗取景。
16. 按 F5 打开设置，可改定位步长、截图目录、音轨和字幕偏好、断点策略、取景、窗口大小和快捷键。点击应用或确定后保存，取消会丢弃未应用的草稿。快捷键冲突可确认替换，F11/Enter、Esc、Tab 和系统保留键受保护。
17. 播放历史默认关闭。启用后最多保存 50 项。有效断点须播放超过 30 秒且距结尾超过 30 秒；默认暂停询问继续／从头，8 秒未选则使用片头设置。文件变化会使旧断点失效。暂停、换片和退出时会补存；自然结束或自动跳过片尾会清除该断点。
18. 倍速、音调、音量、静音、字幕设置、鼠标模式、旋转和窗口布局都会记住。重启后，画面从 1× 居中适窗开始。关闭或清除历史不影响这些偏好。便携版也把设置和历史保存在当前 Windows 用户的配置目录中。

安装版和便携版均随附 Qt 运行库、Windows 平台插件、OpenGL 软件后备、libmpv 和程序本地的 Microsoft Visual C++ x64 运行库。移动便携版时请保留整个目录。使用系统级运行库的管理员可安装微软的 Visual C++ v14 x64 Redistributable：
https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist

文件校验
用 PowerShell 的 Get-FileHash -Algorithm SHA256 计算所下载的 EXE 或 ZIP 的校验值，与对应的 .sha256 文件核对。

更新与卸载
运行新版安装 EXE 可覆盖升级。可以在 Windows 的「设置 → 应用 → 已安装的应用」中卸载 zopana。安装版和便携版使用同一份 Windows 用户设置和播放历史，卸载后仍会保留这些数据。

项目许可
zopana 自有源码采用 Apache License 2.0（Apache-2.0），完整许可文本见同目录的 LICENSE。

第三方许可
notices/SOURCES.txt 列出依赖版本、来源和许可材料，notices/manifest.json 记录随包文件的大小及 SHA-256。Lucide 图标的完整 ISC 与 Feather MIT 许可可在「帮助 → 关于 zopana → 第三方许可」查看，也随包保存在 notices/lucide-LICENSE.txt。
