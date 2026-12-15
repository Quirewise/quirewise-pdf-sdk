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
失败、不支持的图像负载，以及没有可用字体程序/字形表的文本 op（例如未内嵌字体：
view 不提供字体程序，render 仍保留 TEXT op，但 `font_index` 无效或
`glyph_count == 0`；含软遮罩组内）。每个这样的 TEXT op 计 1，而不是每缺一个
字形计 1。逐字形轮廓提取失败、空字形、分配失败与 render 层省略不计入；各构建
声明的覆盖范围见 `pdf_raster.h` 的 `QW_PDF_RASTER_DIAG_*` 与
`qw_pdf_raster_diagnostic_coverage()`。该计数是发现漏绘的必要信号，但不能单独
证明输出完整：已有字形中个别缺少的 glyph id、被裁剪或透明覆盖的内容仍可能不
增加计数。文本、图像、描边、径向渐变、网格阴影与透明组均已实现。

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

## 屏幕与打印用途

`qw_pdf_raster_page_for_purpose(doc, page, purpose, &options, &image,
&diagnostics)` 与 `qwv_raster_page_for_purpose()` 接受显式用途
（`QW_PDF_PURPOSE_VIEW` / `QW_PDF_PURPOSE_PRINT`）。VIEW 按注释 `Hidden` /
`NoView` 和可选内容 `/AS /Event /View`、`/Usage /View` 过滤；PRINT 按
`Hidden` / `Print` 和 `/AS /Event /Print`、`/Usage /Print` 过滤。view、
render、raster 三层分别有 `*_for_purpose` 入口，旧入口保持原有阅读行为
（注释不按 `/F` 过滤，可选内容只看 `/D /ON`、`/OFF`）。

打印调用端必须读取诊断，不能用 `ops_skipped == 0` 证明完整：
`QwPdfRasterDiagnostics` 报告 `annotations_missing_appearance`、
`widgets_missing_appearance`、`needs_appearances` 与
`QW_PDF_RASTER_DIAG_FLAG_*`。存在应绘制但无可用 `/AP /N` 的注释时
`QW_PDF_RASTER_DIAG_FLAG_INCOMPLETE` 置位；此时位图缺少内容，不得当作完整
打印或屏幕输出。C 接口通过 `options.allow_truncated` 与 `image.truncated`
表达像素预算截断，预算不足默认返回 `ERR_RESOURCE_LIMIT`，同一次调用同时
返回跳过计数与缺失外观诊断。统一入口 `qwv_raster_page_ex()` 在一次调用内同时
接受 `purpose`（0=legacy/1=VIEW/2=PRINT）、区域、`max_pixels`/`allow_truncated`
与 `operation_id`（取消），并返回 `QwvRasterReport`（U02 九字段 + U03 三字段，
x64 80 字节）；预算不足仍返回 `ERR_RESOURCE_LIMIT` 且无部分输出，`allow_truncated`
时返回顶部并置 `truncated=1`。`qwv_raster_page_for_purpose()` 与
`qwv_raster_page_report()` 作为既有加性入口保留，但新调用端应使用统一 `ex`
入口获得一次调用的完整信号。

**两个 purpose 数值体系不同，切勿互换**：

| 入口（C / qwv） | 参数 | `0` | `1` | `2` | 其他值 |
|---|---|---|---|---|---|
| `qw_pdf_raster_page_for_purpose()`、`qw_pdf_view_page_annotations_for_purpose()` 等（`QwPdfPurpose`） | `purpose` | `VIEW` | `PRINT` | — | 参数错误 |
| `qwv_raster_page_for_purpose()`（U03） | `purpose` | `VIEW` | `PRINT` | — | `-1` |
| `qwv_raster_page_ex()` | `QwvRasterRequest.purpose`（`QWV_RASTER_REQUEST_*`） | `legacy` | `VIEW` | `PRINT` | `-1` |

- `for_purpose` 系列的 `0` 是**显式 VIEW**；统一 `ex` 的 `0` 是**历史 legacy
  绘制**（等价 `qwv_raster_page()`，不产生 U03 缺失外观诊断），`1/2` 才映射到
  `QwPdfPurpose` 的 `VIEW/PRINT`。因此不能把 `for_purpose` 的 `0` 当成 legacy，
  也不能把 `ex` 的 `0` 当作 VIEW 传给 `for_purpose`。
- 推荐新调用端只使用统一 `ex` 入口（`QWV_RASTER_REQUEST_LEGACY/VIEW/PRINT`
  常量），或只使用 `for_purpose`/`QwPdfPurpose`；不要把两套数字互相传递。
  Dart 侧只暴露 `RasterPurpose { legacy, view, print }`，数值映射由绑定内部处理。
- 旧库缺 `ex` 时不得把 legacy 输出冒充 PRINT/VIEW；PRINT 只按用途语义绘制，
  不检查也不代表打印权限（见下）。

用途与打印授权相互独立：PRINT 只决定“按打印语义绘制什么”，不检查、也不
代表打印权限。调用端必须先按 U01 的有效权限字段判断是否允许打印（含仅受限
质量时不得输出原始文档/全分辨率位图），再调用用途渲染；成功渲染不等于获得
授权。

合成样本、生成方式、像素区域断言与已知限制见
[`tests/data/purpose/README.md`](tests/data/purpose/README.md)；样本矩阵由
`tests/generate_purpose_samples.py` 生成，`tests/pdf_raster_purpose_matrix.py`
在 CTest 中逐区域断言。旧 `qwv_*` 符号与 ABI 2 保持不变；新调用端先探测
`qwv_raster_purpose_mask()` 或新符号，旧库缺能力时不得把屏幕输出当作打印输出。

## qwv 共享库 ABI 与镜像

共享库 `qwv_*` 的规范声明在 [`native/include/quirewise/qwv.h`](../native/include/quirewise/qwv.h)，
唯一实现是 [`bindings/quirewise_view_shim.c`](bindings/quirewise_view_shim.c)。shim 包含该头，
并在 x64 上以 `_Static_assert` 固定结构体尺寸与关键字段偏移（`QwvRasterRequest` /
`QwvRasterReport` 80B、`QwvMetadataInfo` 112B、`QwvPageInfoEx` 112B 等），
二者在同一构建内编译检查，避免声明与实现漂移。修改 qwv 结构或函数时，先改
`native/include/quirewise/qwv.h` 与 shim，再同步以下镜像：

- **Dart FFI**：`bindings/dart/lib/src/bindings.dart`（`Qwv*` Struct 与函数签名、
  `supports*` 能力探测）；旧库回退与路由矩阵见
  [`bindings/dart/RASTER_DIAGNOSTICS.md`](../bindings/dart/RASTER_DIAGNOSTICS.md)
  与 [`bindings/dart/MIGRATION-0.64.md`](../bindings/dart/MIGRATION-0.64.md)。
- **Python 验证脚本**：仓内 `native/tools/verify_security.py`、
  `verify_metadata.py`、`verify_page_geometry.py`、`verify_cancel.py`、
  `verify_raster_report.py`、`verify_native.py`。跨卡探针 `verify_shim.py`
  （314 checks，覆盖 80B request/report、区域/分带、预算、purpose）与
  `cross_probe.py`（340 checks）目前保留在交付证据中，**尚未入仓**；早期 U04
  的 301-check `verify_shim.py`（期望 purpose 1/2 返回 `-5`）与 56B 报告脚本
  已作废，不要复用。
- **文档**：本文件、[`../view/README.md`](../view/README.md)、
  [`../bindings/dart/README.md`](../bindings/dart/README.md)、根
  [`../README.md`](../README.md)。

`qwv` 保持 ABI 2：新增能力一律为加性符号，旧 16 个 `qwv_*` 符号的签名与调用
约定不变；旧库缺符号时调用方必须探测并按能力回退（见 Dart 迁移文档的旧库回退
矩阵）。`QUIREWISE_PDF_SDK_VERSION` 为 0.64.0；`native-v*` 发布标签由发布流程
打在当前候选上。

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
