# quirewise-pdf-render

PDF 内容流 → **版本化显示列表**（M1，v1 子集）。

v1 覆盖路径与图形状态：

- `q/Q`、`cm`、`w`、`RG/rg/G/g/K/k`；
- `m/l/c/v/y/h/re`（`v`/`y` 归一化为三次曲线）；
- `f/F/f*`、`S/s`、`B/b/B*/b*`、`W/W*`、`n`；
- 每条路径/几何 op 记录当时的 CTM；
- TEXT 由 BT/ET 解释器在内容顺序中发出（Tf/Td/TD/Tm/T*/TL/Tj/TJ/'/"），
  记录 Tm 矩阵、字号、颜色与字符串表；字宽尚未接入，advance 用半 em 近似；
- IMAGE 在 Do 出现处发出（内容顺序），放置用单位正方形 + 当时 CTM；载荷
  来自页面图像表，编解码载荷保持原始 media type；Form XObject 暂不展开。

显示列表格式是长期 ABI：op 只追加、编号不复用、每个记录带 `kind`/`size`，
未知 op 由消费者按 `size` 跳过。v1 的 `size == sizeof(QwPdfRenderOp)`。

文本、图像 XObject、shading/pattern/function、注释外观流是后续增量；它们的
op 编号保持空缺，追加时不影响已发布的编号。

## 依赖

```
quirewise-types ← quirewise-core ← quirewise-pdf ← quirewise-pdf-view ← quirewise-pdf-render
```

页面内容由 `qw_pdf_view_page_content()` 借出（已解码、已拼接），渲染包不重复
解析 PDF 对象模型。

## 构建

```cmake
add_subdirectory(quirewise-pdf-sdk)
target_link_libraries(app PRIVATE Quirewise::PdfRender)
```

## 状态

已完成（文本布局集成后）：显示列表 v22 / render ABI 23，覆盖路径、文本、图像、
渐变、网格、图案、注释外观与透明组；R2（RGBA 输出）由 `raster/` 子目录交付。

## 统一文本布局

页面有文本时，`qw_pdf_render_page[_for_purpose]()` 先通过 view 的
`qw_pdf_view_page_layout()` 取得布局快照（字形布局与复杂文本细化），
显示列表带 `layout` 与 `layout_glyphs`。每个 TEXT op 以
`QW_PDF_RENDER_TEXT_FLAG_LAYOUT` 标记，`layout_glyph_offset/count` 指向
布局字形切片；`font_index == UINT32_MAX`，旧字体/字形表不再被布局文本
填充（旧字段保留给 Type 3 与注释外观的文本路径）。

`QwPdfRenderLayoutGlyph` 记录字形矩阵（已按 `page_ctm ∘ glyph_matrix` 复合
页面 `/Rotate`、`/UserUnit` 与 Form CTM）、簇、源字节区间、可见性、映射
来源、书写方向与 `advance_1000`（沿书写轴的布局位移 / em，用于光栅器 hint
判定）。Form/XObject 按名称匹配布局 Form scope 压栈；注释外观与图案等布局
未建模的流压入 `NO_SCOPE` 并继续走旧文本路径。`QwPdfRenderDiagnostics`
的布局创建失败会记录 `layout_error` 并回退到旧文本路径。显示列表
`version` 为 22。

竖排（或其它不在复杂文本细化子集内的）页面由页面布局桥返回基础布局
快照（加稳定回退警告），显示列表保留其 `writing_mode = vertical`、
`direction = TTB` 与原始 `selection_quad`/矩阵；`advance_1000` 按书写轴
（竖排为矩阵 `c`/`d` 方向）计算，光栅器据此绘制竖排字形。

## 屏幕与打印用途

`qw_pdf_render_page_for_purpose(doc, page, purpose, &list, &diagnostics)` 在
解释内容流与注释外观时按 `QwPdfPurpose` 评估 `/OC` 与注释 `/F`：VIEW 使用
`Hidden`/`NoView` 与 `/AS /Event /View`、`/Usage /View`，PRINT 使用
`Hidden`/`Print` 与 `/AS /Event /Print`、`/Usage /Print`。显示列表布局与版本
不变，仅 `QwPdfDisplayList.flags` 标记用途（`QW_PDF_DISPLAY_LIST_FLAG_*`）；
`QwPdfRenderDiagnostics` 汇总应绘制但缺 `/AP /N` 的注释、Widget 子集与
`/NeedAppearances`。历史 `qw_pdf_render_page()` 保持原行为（注释不按 `/F`
过滤，可选内容只看 `/D /ON`、`/OFF`），不写用途标志。

## 内联图像

`BI … ID <data> EI` 由 view 扫描并给出偏移与载荷；解释器在 `BI` 处产出
`IMAGE`（单位正方形 + 当时 CTM），然后从 `EI` 之后继续词法。目前支持
无过滤样本与 DCTDecode。

## 图像条目复用与所有权

同一显示列表内，重复绘制同一间接图像对象且翻转、`/Decode`、`/SMask`、尺寸、
位深、分量和介质类型一致时，后续 `IMAGE` op 引用已有 `images[image_index]`，
不再复制条目或载荷。键是 view 解析出的 PDF 对象身份
（`qw_pdf_view_image_resource_id_in_scope()`）加解释参数，不是资源名或内容相等；
同名 Form 遮蔽、相反翻转、不同 `/Decode`、遮罩与不同对象同像素都会得到独立
条目。内联图像与零身份的直接对象保持逐次复制。

条目仍由显示列表独占：`images` 中每个条目拥有自己的载荷、介质类型与遮罩，
多个 op 只共享条目索引；`qw_pdf_display_list_free()` 所有权约定不变。复用表是
单次渲染的临时状态，不跨页、不跨显示列表，也不构成解码缓存或预算淘汰。

## 阴影

`sh` 在显示列表里产出 `SHADING_AXIAL`（kind 30，轴向端点）或
`SHADING_RADIAL`（kind 31，两个圆）：两个 RGB 端色、函数指数、extend 与
CTM。端色之外还有 `stops/ramps` 表：FunctionType 3（stitching）按线段给出
多段色带，FunctionType 0（采样）折线化为最多 16 个色标；只有 2 停靠点时用 op
的 `exponent`。其它着色/函数类型暂不产出 op。

## 平铺图案

`scn` 与 `SCN` 分别选择填充和描边图案，`q` 与 `Q` 保存和恢复两项选择。
`QwPdfRenderPattern` 记录边界框、步长、矩阵、着色类型和瓦片指令区间。
页面回放必须跳过这些定义，即使后续没有绘制使用它们。
图案内容可继续选择嵌套图案：外层条目先登记，内层条目随后追加并把区间嵌在外层
区间内；深度上限 8，自引用在达到上限时以 RESOURCE_LIMIT 失败。选择图案时记录
调用前的条目索引，不能假定最后追加的条目就是被选中的外层图案。
图案作用域内的 Type3 字体通过当前资源域解析，其 CharProc 直接解释为该图案的
绘制指令，因而无需开启文字回放开关。

读取 `pattern_index` 前先检查 `pattern_count`。无表时实色绘制保留旧值 0。
有表时 -1 表示实色，非负值为从 0 开始的图案索引。显示列表可以记录未着色
瓦片的调用方颜色。旧 CPU 仅回放有色矩形瓦片填充；启用 Graphics 时适配器把
定义区间转换为 `QgrPatternResource` 并输出 FILL_PATTERN/STROKE_PATTERN，由
Render 分派 Raster 后端。详见[平铺契约](../docs/TILING-PATTERNS.md)。

## 网格阴影

`sh` 对 ShadingType 4/5 产出 `MESH_GOURAUD`（kind 40）：显示列表带
`mesh_vertices`（位置 + RGB）与 `mesh_triangles`（索引）表，op 记录区间；
消费者按三角形做 Gouraud 插值。type 5 按 /VerticesPerRow 展开为格点三角形；
type 6（Coons）与 type 7（张量补丁）均按 6×6 采样细分为三角形。

## 可选 Graphics 显示列表输出

当 `QUIREWISE_PDF_SDK_USE_GRAPHICS=ON`（顶层 `QUIREWISE_PDF_SDK_USE_GRAPHICS`，
`Quirewise::Graphics` 由 `QUIREWISE_GRAPHICS_SOURCE_DIR` 源码树或已安装包提供）
时，Render 自身编译并导出内部单一适配器（`src/pdf_render_graphics_adapter.c`），
安装公开头 `quirewise/pdf_render/pdf_render_graphics.h` 并在共享库导出：

- `qw_pdf_display_list_to_graphics(list, borrow_images, &out)`：把已解释的
  `QwPdfDisplayList` 转为冻结的独立 `QgrDisplayList`；`borrow_images==0` 深拷贝
  每个图像条目的载荷/遮罩/媒体类型，非 0 借用 PDF 显示列表的只读存储（调用方
  须在释放 PDF 列表前销毁 Graphics 列表，Raster 路由即如此使用）。渐变 stops 与
  网格数组两种策略下均按值复制。不支持 op、未平衡状态 fail-closed 返回
  `QW_STATUS_ERR_UNSUPPORTED` 且不返回部分列表；OOM 单独返回；NULL 参数返回
  `QW_STATUS_ERR_INVALID_ARGUMENT` 并清零输出。
- `qw_pdf_render_page_to_graphics(doc, page, purpose, &out, diagnostics)`：以
  `purpose` 语义解释页面（过滤规则同 `qw_pdf_render_page_for_purpose`），转换时
  深拷贝图像并在返回前释放中间 PDF 列表；诊断结构透传。渲染错误原样返回，
  Graphics 子集之外的内容返回 `QW_STATUS_ERR_UNSUPPORTED` 且输出为 NULL。

该公开输出与 Raster 的 Graphics 路由共用同一转换函数，不再各自编译适配器副本；
默认 OFF 构建不编译适配器、不安装该头、不导出符号。Render 包配置在 ON 时添加
`find_dependency(QuirewiseGraphics CONFIG)`；共享库导出表见
`cmake/quirewise_pdf_render_graphics.{map,def}`。

## 回归基线

`pdfrenderdump` 把显示列表打印成规范化摘要（op kind/CTM/几何/文本/字体/
图像 media 与 FNV-1a 载荷哈希），`tests/pdf_render_golden.py` 与
`tests/golden/*.txt` 逐夹具对比。格式有意变更后用：

```powershell
$env:QW_UPDATE_GOLDEN = "1"
python tests/pdf_render_golden.py <pdfrenderdump> tests/data/pdf tests/golden
```
