# Quirewise PDF raster

RGBA8 rasterizer for the Quirewise PDF display list. It consumes
`quirewise-pdf-render` output and produces a top-down RGBA byte image that can
be uploaded as a texture or written as PNG by a host.

## 状态（v1）

已实现：

- 路径填充：`re`/`m`/`l`/`c`/`h`，非零与奇偶规则，曲线自适应折线化；
- 矩形裁剪（`W n`）：按像素掩码求交；
- 图形状态：`q/Q`、填充色、描边色、线宽、填充/描边常量透明度（ca/CA）；
- 混合模式：Normal/Multiply/Screen/Overlay/Darken/Lighten/ColorDodge/
  ColorBurn/HardLight/SoftLight/Difference/Exclusion/Hue/Saturation/Color/
  Luminosity 均参与像素混合；
- 描边：按线宽的距离场绘制，圆头/圆角（端点覆盖）；
- 文本：TrueType 字形轮廓填充（二次曲线扁平化、文本矩阵、cmap/hmtx），
  CFF 字形（/Encoding 字形名 → charset → 扁平化 charstring）同样填充；
  文本按显示列表的字体表/字形表绘制（form/annotation 内嵌字体同样生效）；
  Type3 的 CharProc 由 render 内联解释；Type0/Identity-H 按原始两字节码
  经 CIDToGIDMap（CFF 走 charset CID→GID）
  取字形；简单字体先经
  /Encoding（含 /Differences）与 /ToUnicode 解析 Unicode 再查 cmap；
- 渐变：`SHADING_AXIAL`、`SHADING_RADIAL`（逐像素解两圆参数，含 ramp stops
  与 extend），`MESH_GOURAUD`（三角形重心坐标插值）；
- 图像：8 位灰度/RGB/CMYK 原始样本（XObject + 内联），单位正方形 + CTM，
  最近邻采样并应用裁剪与 /SMask 覆盖；Indexed 调色板由 view 展开为 RGB；JPEG（DCT）经 quirewise-jpeg、JPEG 2000（JPX）经
  quirewise-jp2 解码后绘制；
- 页面范围：`CropBox`，按 `options->scale` 缩放，像素预算 `max_pixels`；
- 视口：`has_viewport` + `viewport_{x0,y0,x1,y1}` 只渲染页面指定矩形（缩略图）；
- 截断：预算不足时 `allow_truncated` 保留整宽、裁剪行，`image.truncated` 置 1；
- 加密句柄：`ERR_SECURITY`。

`ops_skipped` 统计光栅器整体未应用的显示列表操作：未知 op kind、编码图像解码
失败、不支持的图像负载，以及文本/字体表索引越界（含软遮罩组内）。逐字形轮廓
提取失败、空字形、分配失败与 render 层省略不计入；各构建声明的覆盖范围见
`pdf_raster.h` 的 `QW_PDF_RASTER_DIAG_*` 与 `qw_pdf_raster_diagnostic_coverage()`。
文本、图像、描边、径向渐变、网格阴影与透明组均已实现。

## 缩略图

`qw_pdf_raster_thumbnail(doc, page, max_w, max_h, options, &image)` 按最大边
等比缩放，不放大超过 `options->scale`；其余选项（背景、视口、预算）照常生效。

## 用法

```c
QwPdfRasterOptions options;
qw_pdf_raster_options_init(&options);
options.scale = 1.5;              /* 1.5 px per point */
QwPdfRasterImage image;
QwStatus status = qw_pdf_raster_page(doc, 0, &options, &image);
/* image.pixels: RGBA, image.width x image.height */
qw_pdf_raster_image_free(&image);
```

## 构建

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DQUIREWISE_TYPES_SOURCE_DIR=../quirewise-types `
  -DQUIREWISE_CORE_SOURCE_DIR=../quirewise-core `
  ... -DQUIREWISE_PDF_RENDER_SOURCE_DIR=../quirewise-pdf-render
cmake --build build
ctest --test-dir build --output-on-failure
```

依赖：types → core → pdf → pdf-view → pdf-render → pdf-raster（严格 DAG）。

## 像素 golden

`pdfrasterdump` 输出稳定摘要（尺寸、非背景像素数、包围盒、平均色、skipped），
`tests/pdf_raster_golden.py` 与 `tests/golden/*.txt` 对比；尺寸/skipped 精确，
计数与颜色带小容差以兼容不同编译器。格式有意变更后用::

    $env:QW_UPDATE_GOLDEN = "1"
    python tests/pdf_raster_golden.py <pdfrasterdump> tests/data/pdf tests/golden
