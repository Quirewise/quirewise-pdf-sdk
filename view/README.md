# quirewise-pdf-view

应用层 PDF 句柄层。它不做渲染，只把 **quirewise-pdf** 的解析结果变成
一个可持有、可解锁、可查询的稳定句柄：

- `QwPdfViewDoc`：打开（内存/文件）、关闭、错误契约；
- `qw_pdf_view_open_file()` 在返回前关闭输入文件，后续操作使用内存快照。
- `qw_pdf_view_repair_count(doc)` 返回打开或最近一次成功解锁时记录的修复动作数。
  默认关闭修复。设置 `options.repair_level = QW_REPAIR_R1` 可尝试重建交叉引用表。
  即使恢复多个对象，重建一次也只计一次。文档无修复或句柄为空时返回 0。
- `QwPdfViewPageInfo`：原始 MediaBox / CropBox（用户空间，未旋转、未乘
  UserUnit）、归一化 Rotate、UserUnit，以及旋转后的显示尺寸 width/height
  （显示点，UserUnit 只乘一次）；详见下节；
- 加密三态：`UNLOCKED` / `LOCKED` / `WRONG_PASSWORD`，`qw_pdf_view_unlock()`
  在不销毁句柄的前提下重新打开；
- 安全状态：`qw_pdf_view_security_info()` 独立返回文档加密事实（不因解锁变成
  `NONE`）、当前解锁状态、会话身份（无 / 用户 / 所有者）和有效打印权限
  （未知 / 允许 / 仅受限质量 / 禁止）。锁定或密码错误时打印权限为未知；
  未知不得当作允许。空密码只按用户密码尝试，所有者密码拥有全部权限。
- 仅受限质量（`REDUCED_QUALITY`）要求走低质量打印路径（不超过 150 dpi，且
  不把原始文档或全分辨率位图交给打印机）；调用方无法执行该限制时不得打印，
  按禁止处理。`/PrintScaling` 是查看器偏好，不是权限位，二者分开查询。

- 文档元数据：`qw_pdf_view_metadata()` 从打开快照的 `/Info` 读取标题、作者、
  主题、关键词、创建者、生成程序和日期，统一解码为 UTF-8。每个字段报告
  `ABSENT` / `EMPTY` / `PRESENT` / `INVALID` / `UNAVAILABLE`，缺失、空值、
  损坏/超长（原始数据上限 64 KiB）与加密锁定分开表示；损坏的可选字段不影响
  页码和页面查询。字符串借用句柄 arena，在关闭或下一次成功解锁前有效，不能
  由调用方释放；重复查询不增长 arena；
- 页面布局（`quirewise/pdf_view/pdf_view_layout.h`）：
  `qw_pdf_view_page_layout(doc, page, &layout, &error)` 在 view 内完成
  字形布局与 复杂文本细化并返回只读快照；`qw_pdf_view_layout_snapshot`
  借出快照供 render 读取字形矩阵、簇、Unicode 与 ActualText，
  `qw_pdf_view_layout_glyph` 按 id 取字形；`qw_pdf_view_layout_free` 释放布局
  并清理 PDF 字体缓存。view ABI 33 不变，新增符号均为加性。
- 所有可失败入口返回 `QwStatus`，错误经 `QwError` 暴露；二进制数据只走
  指针 + 长度。

## 依赖方向

```
quirewise-types ← quirewise-core ← quirewise-pdf ← quirewise-pdf-view
```

`quirewise-pdf` 的读取契约以公共头 `quirewise/pdf/pdf.h` 安装（含
`quirewise/pdf/pdf_model.h` 的对象模型、流解码与字形轮廓接口），view 只包含该
公共头；解析器/写入器内部实现仍保留在 `include/quirewise/pdf/internal/pdf_internal.h`，
该内部头不承诺稳定，随解析器一起演进。

## 构建

```cmake
add_subdirectory(quirewise-pdf-sdk)
target_link_libraries(app PRIVATE Quirewise::PdfView)
```

或安装后用 `find_package(QuirewisePdfView CONFIG REQUIRED)`。

## 状态

已完成（0.61.0）：句柄、修复计数、page_info、加密三态与 unlock、outline/link/PageLabels、
图像 blob 与字体程序、文本 run + 字符 quad、句柄预算与原子引用计数。
渲染与光栅在 `render/`、`raster/` 子目录，见仓库根 README。

## 线程与预算契约（R8 / R9）

- 打开后的解析结果不可变；**句柄本身非线程安全**，推荐“每线程一个句柄”；
- 快照（QwPdfViewPageText/PageImages/PageFonts）由调用方拥有，创建后
  可跨线程只读，释放时把占用归还给句柄预算；
- QwLimits 在打开时固定：max_bytes 限制输入字节数，max_memory 限制
  句柄上未归还的快照总字节数，超限返回 QW_STATUS_ERR_RESOURCE_LIMIT。

## 屏幕与打印用途

`QwPdfPurpose` 区分 `QW_PDF_PURPOSE_VIEW` 与 `QW_PDF_PURPOSE_PRINT`。
`qw_pdf_view_page_annotations_for_purpose()` 返回每个注释的原始 `/F`、`/AP /N`
可用性、`/AS` 选中的状态名、`/OC` 用途可见性与绘制决定，并汇总
`missing_appearance`、`missing_widget_appearance` 与 `/NeedAppearances`；
`qw_pdf_view_page_forms_for_purpose()`、`qw_pdf_view_page_images_for_purpose()`、
`qw_pdf_view_oc_visible_in_scope_for_purpose()` 与
`qw_pdf_view_image_in_scope_for_purpose()` 按用途评估 `/OC`，后者供渲染器解析
Form 与注释外观作用域内的图像。

历史入口（`qw_pdf_view_page_annotations/forms/images` 与
`qw_pdf_view_oc_visible_in_scope`、`qw_pdf_view_image_in_scope`）保持原行为：
注释不按 `/F` 过滤，可选内容只看默认配置 `/D` 的 `/ON`、`/OFF`，不评估 `/AS`
与 `/Usage`。需要规范屏幕或打印语义的调用端使用显式用途入口。

## 图像对象身份

`qw_pdf_view_image_resource_id_in_scope()` 只解析作用域内的 `/XObject` 图像流，
返回 `QwPdfViewImageResourceId`（PDF 对象号与代号），不解码载荷。同一间接对象
在重复查询和不同作用域中保持同一身份；同名遮蔽资源、不同对象即使像素相同也
身份不同。直接图像对象合法但对象号为零，返回全零身份；调用端不得用名称或载荷
相等替代身份。身份只在所属文档句柄打开期间有意义。`render` 用它在单个显示列表
内复用相同翻转与解释参数的图像条目，绝不跨显示列表缓存。

## 协作取消与单次操作（U07）

长任务（显示列表生成与光栅化）可经单次操作令牌协作取消，取消表由 view 层统一
管理，render/raster 的 `*_page_op` 入口共用：

- `qw_pdf_view_op_open(&op)` 分配进程内唯一、永不重用的操作标识；操作单次使用
  （`COMPLETED`/`CANCELLED`/`FAILED` 后不得再次提交，需新开操作）。同时最多
  跟踪 64 个操作，表满时回收最旧的已完成项；用完调用
  `qw_pdf_view_op_release(op)` 释放（`0` 成功、`1` 未知、`2` 执行中不可释放）。
- `qw_pdf_view_op_cancel(op)` 可从任意线程调用且幂等：排队阶段（尚未进入原生
  调用）立即置 `CANCELLED`；执行中仅置请求标志、状态保持 `RUNNING` 直到调用
  返回。返回 `0` 已接受、`1` 之前已请求、`2` 已完成（太晚，不会追溯取消已完成
  结果）、`3` 未知/已释放；`op == QW_PDF_VIEW_OP_NONE` 返回 `-1`。
- `qw_pdf_view_op_state(op, &state, &status)` 读取状态与最近一次 `QwStatus`；
  状态为 `QUEUED`/`RUNNING`/`COMPLETED`/`CANCELLED`/`FAILED`。排队中取消后
  调用在页面工作与像素分配前返回 `QW_STATUS_ERR_CANCELLED`（-12）。
- `qw_pdf_render_page_op()` 与 `qw_pdf_raster_page_op()` 接受 `QwPdfViewOpId`；
  观察取消时返回 `QW_STATUS_ERR_CANCELLED`，释放已分配的像素/显示列表缓冲并
  保持输出清零，不产生部分结果。`QW_PDF_VIEW_OP_NONE` 等价于旧入口。
- 取消**不关闭也不使句柄失效**：取消后句柄仍可继续翻页、查询与渲染，直到
  `qw_pdf_view_close()`/`qw_pdf_view_release()`；但调用尚未返回时不得关闭句柄，
  应等待调用返回后再 `close()`。取消优先级高于锁定与预算检查；若取消请求与
  渲染完成竞速，以调用返回状态为准（可能仍返回 `OK`/`COMPLETED`）。
- 取消是错误而非部分结果：`-12` 映射为 `canceled`，不返回部分位图；预取消
  优先于锁定与预算检查。共享库 ABI 3 统一以 `qwv_operation_*` 与
  `QwvRasterRequest.operation_id` 表达取消；ABI 2 旧库不受支持，调用方须先用
  `qwv_abi_version()` 确认 ABI 3 并在版本门处明确拒绝，不得探测旧符号或退化
  为不可取消的渲染。Dart 层用法见 `bindings/dart/README.md`。

## 页面内容标志（U09）

`qw_pdf_view_page_content_flags()` 只读报告页面的结构性内容事实，返回
`QwPdfViewPageContentFlags`：`has_text`、`has_visible_text`、
`has_searchable_text`、`has_transparency` 均为三态（`-1` 未确定、`0` 无、
`1` 有），`unknown_reason` 给出未知原因位（`QW_PDF_VIEW_CONTENT_UNKNOWN_*`）：

- `has_text`：页面内容流、被调用的 Form XObject/平铺图案或已绘制注释外观中出现
  非空字符串的文本显示操作符（`Tj`/`TJ`/`'`/`"`）；默认隐藏的可选内容层仍计入。
- `has_visible_text`：上述文本被实际绘制（文本渲染模式不是 3/7、有效绘制 alpha
  非零、不在隐藏 OCG 下），且其近似包围盒与裁剪框及当前裁剪区域相交；不分析
  对比度、精确字形覆盖或被后续不透明内容遮挡。
- `has_searchable_text`：仅页面自身内容流中的文本显示操作符，范围与
  `qw_pdf_view_page_text()` 一致（不可见/被裁剪文字仍计入；仅存在于 Form、
  图案或注释外观中的文字不计入）。
- `has_transparency`：可达的 `/ExtGState` 填充/描边 alpha<1、非 Normal 混合模式
  或 `/SMask`；带 `/SMask`/`/Mask`/`/SMaskInData`/`/ImageMask` 的图片；页面或
  被调用 Form 的 `/Group /S /Transparency`；或带 `/IM true`/`/Mask` 的内联图片。
  隐藏可选内容层也计入（结构性判断）。

字段为 `-1` 仅当未找到证据且扫描无法确认“不存在”时出现，原因由
`unknown_reason` 指明；调用方必须把 `-1` 当作未知，**不得**当作 `false`。
该调用只读、不分配调用方内存、不提取全文也不整页光栅化，不会让几何快速路径
（`qw_pdf_view_page_info`）变慢。锁定文档返回 `QW_STATUS_ERR_SECURITY`，空句柄/
空输出/越界页返回 `QW_STATUS_ERR_INVALID_ARGUMENT`；输出结构先清零并写入
`struct_size`。共享库 ABI 3 的 `qwv_page_content_flags()` 报告同一组三态事实；ABI 2 旧库不受
支持，调用方须先过 `qwv_abi_version()` 版本门。Dart 的 `PageContentFlags`
三态字段、`PageContentUnknown` 原因位与 `pageContentFlags()` 见
`bindings/dart/README.md`。

## 页面几何、逻辑页码与查看器偏好

三种坐标/编号概念保持分开：

| 概念 | 来源 | 单位与方向 |
|---|---|---|
| 原始矩形 | `media_box`、`crop_box`（无 `/CropBox` 时等于 `media_box`） | PDF 用户空间：左下原点、y 向上、用户单位；未旋转、未乘 `/UserUnit` |
| 显示尺寸 | `width`、`height` | 显示点：旋转后有效 CropBox × `/UserUnit`，**只乘一次**；显示空间为左上原点、y 向下 |
| 真实页序号 | `index`、`QwPdfViewPageLabel.start_page` | 0 基页树索引 |
| 逻辑页码 | `/PageLabels` 的 `prefix` + `style`/`start_number` | 字符串标签；无 `/PageLabels` 或首个范围之前按默认十进制 1 基编号 |

`rotation` 为归一化后的 `/Rotate`（0/90/180/270），顺时针应用。显示区域
`[X0,X1]×[Y0,Y1]` 换算回 C 视口使用的未旋转用户空间时，先令
`sx = X / user_unit`、`sy = (H - Y) / user_unit`（`H` 为显示高度），再按
`rotation` 反解；`examples/page_geometry.c` 给出完整可运行示例。`/UserUnit`
已在 `width`/`height` 中生效，映射设备像素时不得再乘一次。

`qw_pdf_view_page_labels()` 只读取 `/PageLabels` 的 `/Nums` 数组（不展开
`/Kids`），`start_page` 是真实 0 基页序号。`qw_pdf_view_preferences()` 返回
`/ViewerPreferences` 子集；`print_scaling_none` 仅在 `/PrintScaling /None`
时为 1，缺失或其它值为 0（查看器默认，不是未知）。偏好与有效打印权限
（`qw_pdf_view_security_info().print_permission`）相互独立，不得互相推导。
锁定句柄调用页码或偏好查询返回 `QW_STATUS_ERR_SECURITY`；缺失
`/ViewerPreferences` 或键时返回已知默认值（false/0）。


## Optional edit/scan consumer (`pdf_view_edit.h`)

With `QUIREWISE_PDF_SDK_BUILD_EDIT=ON` (default OFF) the view component also
builds `src/pdf_view_edit.c` and installs
`include/quirewise/pdf_view/pdf_view_edit.h` (ABI version 1).  The option forces
the linked PDF build to `QUIREWISE_PDF_BUILD_EDIT=ON` and
`QUIREWISE_PDF_BUILD_SCAN=ON`, and therefore requires the optional ImgProc and
Vision packages used by the PDF Gray8 scan implementation.

`QwPdfViewEdit` is the application-facing C11 consumer of the PDF Edit API:
open memory, page/draw counts and draw lookup, borrowed pixel reads, opaque
RGBA8 or Gray8+alpha draw replacement, draw-instance/page rotation, Gray8 scan
deskew detect/preview/apply (8-bit DeviceGray and DeviceRGB scan targets; RGB previews/applies use the image8 lossless path), undo/redo, `QwError` reporting and memory
serialization (`qw_pdf_view_edit_write_memory`, freed with
`qw_pdf_view_edit_free`).  Scan previews are malloc-owned and released with
`qw_pdf_view_edit_scan_preview_destroy`; preview never mutates the PDF and
`apply` commits one undoable Gray replacement.  Editing requires an
unencrypted PDF.  Without the option the existing view headers, ABI 34 and
exports are unchanged; enabling it only adds `qw_pdf_view_edit_*` exports.

The expanded-canvas scan variants and the page-box reframe are also exposed:
`qw_pdf_view_edit_scan_preview_expanded()` returns the complete rotated
Gray8 canvas (`width`/`height` = rotated dimensions, `crop_x`/`crop_y` = 0,
reason `scan.preview_expanded_ready`), `qw_pdf_view_edit_scan_apply_expanded()`
commits it through the R2 resized Gray replacement, and
`qw_pdf_view_edit_scan_reframe_expanded()` fills
`QwPdfViewEditScanReframeInfo` and expands the effective page MediaBox (and an
explicit/inherited CropBox) to the placed rectangle of the single
scan-eligible draw (one undoable revision, journal event 12; a no-op when the
rectangle already fits).  With the option on, the shared view exports gain
33 additive `qw_pdf_view_edit_*` symbols (22 from the original surface plus
the three expanded/reframe consumers, the image8 rewrite and the seven
capture-correction consumers below).

The capture-correction consumers mirror the PDF Edit scan geometry API
(linked PDF `9bafc99` or newer): `qw_pdf_view_edit_scan_detect_quad()` fills
`QwPdfViewEditScanQuadInfo` (eligibility, Vision state, corners, homography,
confidence and rectified dimensions) and never mutates; only
`detection_state == 2` (FOUND) is applicable.
`qw_pdf_view_edit_scan_preview_perspective()`/`_apply_perspective()`,
`..._scan_preview_dewarp()`/`_apply_dewarp()` and
`..._scan_preview_crop(x, y, width, height)`/`_apply_crop(...)` operate on the
single editable 8-bit DeviceGray/DeviceRGB draw of an eligible IMAGE_ONLY
page.  Perspective and dewarp apply only on Vision FOUND and otherwise return
status -5 with `pdf/scan_quad_low_confidence`, `pdf/scan_quad_not_detected`,
`pdf/scan_dewarp_low_confidence` or `pdf/scan_dewarp_not_detected` and zero
the output; an out-of-range crop returns `pdf/scan_crop_out_of_range`.
Previews return malloc-owned tight Gray8 or RGB24 samples in the existing
`QwPdfViewEditScanPreview` (`pixels_size` reflects the components) and never
mutate.  Apply commits one lossless replacement (Gray event 11, RGB image8
event 13) with the R2 wrapper when dimensions change; undo/redo, save and
reopen reproduce it.  Pages with multiple draws, vector text or annotations
are refused at eligibility with `pdf/scan_not_eligible`; every failure leaves
the editor, history and bytes unchanged (no flattening, no silent fallback).

`qw_pdf_view_edit_replace_draw_image8()` replaces one draw with opaque 8-bit
DeviceGray/DeviceRGB samples through the PDF Edit image8 API: lossless
unfiltered samples or a baseline JPEG (`encoding = 1`), which is explicitly
lossy and refused with status -5 / `pdf/edit_lossy_not_allowed` unless
`allow_lossy` is non-zero (the original image stays intact on refusal).
It is the consumer of the PDF journal event 13 used by the Dart
`replaceDrawImage8` binding.
