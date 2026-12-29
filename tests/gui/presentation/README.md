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
