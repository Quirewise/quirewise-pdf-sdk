# quirewise-pdf-view

应用层 PDF 句柄层。它不做渲染，只把 **quirewise-pdf** 的解析结果变成
一个可持有、可解锁、可查询的稳定句柄：

- `QwPdfViewDoc`：打开（内存/文件）、关闭、错误契约；
- `qw_pdf_view_open_file()` 在返回前关闭输入文件，后续操作使用内存快照。
- `qw_pdf_view_repair_count(doc)` 返回打开或最近一次成功解锁时记录的修复动作数。
  默认关闭修复。设置 `options.repair_level = QW_REPAIR_R1` 可尝试重建交叉引用表。
  即使恢复多个对象，重建一次也只计一次。文档无修复或句柄为空时返回 0。
- `QwPdfViewPageInfo`：MediaBox / CropBox / Rotate / UserUnit，旋转后的
  width/height（点）；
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
- 所有可失败入口返回 `QwStatus`，错误经 `QwError` 暴露；二进制数据只走
  指针 + 长度。

## 依赖方向

```
quirewise-types ← quirewise-core ← quirewise-pdf ← quirewise-pdf-view
```

`quirewise-pdf` 的解析器契约以 `quirewise/pdf/internal/pdf_internal.h` 安装；
该头文件是内部 ABI，不承诺稳定，随解析器一起演进。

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
