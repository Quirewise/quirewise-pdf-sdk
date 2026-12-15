# U07 取消/资源上限合成样本

三个公开合成 PDF，覆盖长任务取消与像素预算组合。均由
`native/tools/make_cancel_samples.py` 确定性生成，不复制任何私有文档；每个
文件第 2 页是 600×800 pt 的小矢量页，用于验证取消后同一句柄继续翻页。

| 文件 | SHA-256 | 大小 | 用途 |
|---|---|---:|---|
| `scan-large.pdf` | `6dc6f72af9e002bf486d1e81116d52267381f32fc2c8db1705d220bdffc76aac` | 314,477 B | 第 1 页 4000×3000 RGB JPEG 扫描样张（DeviceRGB/DCTDecode）；光栅化约 90–140 ms，其中 JPEG 解码约 40–90 ms 且不可中断，取消在解码返回后的行循环被观察 |
| `vector-heavy.pdf` | `2b5119a6855a2a35038cf27937ff2a131495b668c3d3fc2203d5c1ad18a6fcf0` | 200,010 B | 第 1 页 120 个填充矩形 ×2 组 + 20,000 段折线；600×800@2x 光栅化约 350–500 ms，填充/描边逐行轮询 |
| `render-heavy.pdf` | `d7f78ca6c58126d44583033185ed3c2a183fb0e7d68e839286bd9ed006912d99` | 37,071 B | 第 1 页 400,000 个 `m` 操作（Flate 压缩内容流）；显示列表构建约 110–200 ms，用于执行中取消渲染阶段；光栅执行仅 400k 个 MOVE_TO，像素工作很少 |

生成命令（确定性；JPEG 需要 Pillow，缺失时 `--scan-format auto` 回退为 Flate
原始灰度图，文件哈希会不同，因此贴出的哈希对应 `--scan-format jpeg`）：

```sh
python native/tools/make_cancel_samples.py --out raster/tests/data/cancel \
  --image-width 4000 --image-height 3000 --scan-format jpeg \
  --rects 120 --segments 20000 --moves 400000
```

验证命令：

```sh
# Windows（MinGW 构建）
ctest --test-dir build-win -R "cancel" --output-on-failure
# Linux
ctest --test-dir build-linux -R "cancel" --output-on-failure
# 长驻压力（U10 可加大 --rounds；默认 10 轮由 CTest 运行）
build-win/raster/quirewise_pdf_raster_cancel_stress --rounds 200
```

预期（`--rounds` 压力）：`handle_delta=0`，文档 arena 不增长，
`rss_delta_kb` 远小于 24 MiB 阈值；取消延迟与 `latency_ms` 由测试打印。
`scan-large.pdf` 的执行中取消延迟包含 JPEG 解码的不可中断剩余时间。
