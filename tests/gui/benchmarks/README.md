# 播放性能对照

在同一台 Windows 桌面上使用相同素材、编译器、Qt、libmpv 和显示缩放。准备按原方案留存的基线可执行文件和新构建的 `zopana_rendering`、`zopana_interface_release`。基线程序需要支持 `baseline-perf FIXTURES OUTPUT`。以有效 DPR 1 运行，`$scale` 为原生 DPR 的倒数。

```powershell
& ./tests/gui/benchmarks/compare-rendering.ps1 -BuildDir $build -FixtureDir $fixtures -BaselineExe $baseline -ReportDir $reports -ScaleFactor $scale -QtRoot $qt
python ./tests/gui/benchmarks/rendering-evidence.py $reports
```

程序轮换两版本三次，记录首帧、CPU、工作集、专用内存及丢帧。如需比较两个版本的产品渲染器，将同一份取样程序分别与两份产品源码构建，传入旧版程序并加上 `-BaselineMode production-perf`。早期播放控制性能对照使用提交 `aaf036aebabb5ef04efa74ca8790267c53ae3432`。千项队列的吞吐记录随 `gui.playlist.sort` 生成。

已有旧版三档 DPI 报告可使用 `tests/headless/reports/media-evidence.py` 或 `session-evidence.py` 重新汇总。它们读取原报告目录内的二进制与素材清单，保留历史文件名。
