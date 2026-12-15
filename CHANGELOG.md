# Changelog

## Unreleased

- 新增屏幕/打印用途接口 `QwPdfPurpose` 与 view/render/raster 的 `*_for_purpose`
  入口：VIEW 按注释 `Hidden`/`NoView` 与 `/AS /Event /View`、`/Usage /View`
  过滤，PRINT 按 `Hidden`/`Print` 与 `/AS /Event /Print`、`/Usage /Print`
  过滤。新增 `qwv_raster_purpose_mask()` 与 `qwv_raster_page_for_purpose()`，
  保持 ABI 2 与全部旧 `qwv_*` 符号；旧入口的默认阅读行为与像素不变。
- 新增注释用途快照与渲染/光栅诊断（缺 `/AP /N`、Widget 子集、
  `/NeedAppearances`、用途标志与不完整标志），新增合成用途样本
  `raster/tests/data/purpose/` 与逐区域像素断言矩阵；调用端不得以
  `ops_skipped == 0` 判定打印完整。
- 页面几何与查看器偏好：新增 `qwv_page_info_ex`（原始 MediaBox/CropBox、
  归一化旋转、UserUnit 与显示尺寸）、`qwv_view_preferences`（含
  `print_scaling_none`）与 `qwv_page_labels`/`qwv_page_labels_free`
  （逻辑页码范围，`start_page` 为真实 0 基页序号）。保持 ABI 2 与全部旧
  `qwv_*` 符号；旧库缺符号时原始边界、UserUnit、标签与偏好保持未知。
- Dart `PageInfo` 增加原始 `mediaBox`/`cropBox`/`hasCropBox`/`userUnit` 与
  逻辑 `label`，提供 `userRectToDisplay()`/`displayRectToUser()`（旋转与
  UserUnit 各一次）；`DocumentSource` 增加 `viewerPreferences()` 与
  `pageLabels()`（`PageLabels.labelFor()` 默认十进制 1 基）。打印缩放偏好
  与有效打印权限独立。新增合成样本 `view/tests/data/pdf/` 及生成器
  `view/tests/generate_geometry_samples.py`。

## 0.63.0 - 2026-12-14

- 显示列表版本升至 21。文字指令增加字距、词距和延迟裁剪字段。
  直接读取显示列表的应用需同步更新。光栅化使用 quirewise-pdf 0.17.0
  新增的 CFF 矩阵接口，建议同时更新 quirewise-jp2 至 0.14.0。
- 恢复 `TJ` 数组中的文字，按文本矩阵推进字位，处理字距、词距和数值颜色。
- 修复文字串超过 512 字节后丢字、后续字位错乱的问题。按 `Tz`、`Ts`
  和文本矩阵定位文字，保留负字号和零字号，随 `q/Q` 恢复字体、行距和渲染模式。
- 合并同一 `BT/ET` 中多段文字的裁剪区域，闭合字形描边，恢复描边颜色和线宽。
  修复不同 Form 使用同名字体时的缓存冲突。
- 应用完整的 CFF 顶层字体矩阵，配套更新 quirewise-pdf，正确跳过
  Type 2 字形初始移动指令中的可选宽度。隔离 Type 3 字形绘图状态，
  避免字形颜色影响后续文字和页面图形。
- 字形填充和文字裁剪共用 non-zero 覆盖掩码。修正轮廓间的错误连线、
  非零绕数区间遗漏和 TrueType 全部控制点均在曲线外时的闭合错误。
  每行纵向采样 16 次，横向按覆盖长度积分，保留重叠笔画和细横线。
  复测原 `cjk-embedded.pdf`，在 1、2、3 倍下均更接近 Ghostscript 和
  MuPDF。0.62.0 的掉笔画现象受旧扫描线算法影响，无法据此推断字体朝向。
- 修正图像行序、镜像、Indexed ICC 调色板和透明组混合。Form 使用自身的
  图像资源，保留软遮罩和 Decode 参数，退出时恢复绘图状态。
- 支持独立 JBIG2 扫描页及缩小后的灰度覆盖。配套更新 quirewise-jp2 以读取
  兼容列表附带 JPX 的 JP2 图像，更新 quirewise-pdf 以修正 Identity-H
  包装的非 CID 键控 CFF 字形选择。

## 0.62.0

- 修复渲染时内存随调用次数增长的问题，两条根因分别处理：
  - view 层每次文本 run 都把嵌入字体程序重新拷贝进文档 arena，渲染一次就
    永久增加一份字体大小的内存（样例字体约 2 MB，每次渲染两份）。现在按字体流
    缓存解码结果，每个文档每份字体只解码一次。
  - 光栅层成功返回时忘记释放 `glyph_mask` 与 `text_clip`，每次渲染泄漏
    1 字节/输出像素。改为一处 `qw_raster_ctx_release()` 统一释放，含异常路径
    上仍打开的透明组缓冲。
- 新增 `qw_pdf_view_document_bytes()`：返回文档 arena 当前占用字节，供内存预算
  与回归测试使用。
- 增补两个回归测试：重复请求字体程序不增长 arena；重复渲染同一页 arena 不增长、
  进程私有内存不积累。旧版在两者上都失败（28 次渲染 arena 由 14.7 MB 增至
  133 MB）。
- 文字填充规则仍是 even-odd，未改为规范暗示的 non-zero。按 Ghostscript 对照
  测量：在 `text-type0-cff.pdf` 与 `simple-tounicode.pdf` 上 non-zero 更接近
  （109 个差异像素中 81 个、116 个中 106 个），但在一个嵌入字体样例上会把
  Ghostscript 保留的 7,577 个墨迹像素判为空白，说明字形轮廓朝向对部分字体
  不可靠。先修朝向再做规则切换，测量方法与结论记在
  `qw_raster_text_fill()` 的注释里。

## 0.61.0

- 修复 Windows 下打开 PDF 后文件一直被占用的问题。`qw_pdf_view_open_file()`
  在返回前就会关闭文件，读取超限和解析失败时也会释放句柄。
- 释放解析时的内存输入源，在关闭文档和重新解锁时清理旧页面内容缓冲区。
- 新增 `qw_pdf_view_repair_count(doc)`，统计打开或最近一次成功解锁时记录的修复动作。
  默认修复级别仍为 0，公开结构体和 ABI 版本保持不变。
- 修正 JPEG 扫描页和蒙版的上下方向，复用不透明轴对齐 JPEG 的采样偏移。

## 0.60.0

- 合并 `quirewise-pdf-view` (0.59.0)、`quirewise-pdf-render` (0.42.0)、
  `quirewise-pdf-raster` (0.57.0) 为一个仓库、一个版本轴；三个库与三套 ABI
  契约保持不变（`QUIREWISE_PDF_VIEW_ABI_VERSION` 33、
  `QUIREWISE_PDF_RENDER_ABI_VERSION` 22 / 显示列表 20、
  `QUIREWISE_PDF_RASTER_ABI_VERSION` 3）。
- 根目录 `CMakeLists.txt` 作为 umbrella：一次配置即构建三个组件，并把
  `QUIREWISE_PDF_{VIEW,RENDER,RASTER}_SOURCE_DIR` 指向仓内子目录，使 superbuild
  与仓内构建使用同一组变量。
- 版本唯一来源 `version.cmake`；各组件的 `project(... VERSION ...)` 从中读取，
  单独构建组件时回退到它。
- 安装产物保持三套 CMake 包（`QuirewisePdfView` / `QuirewisePdfRender` /
  `QuirewisePdfRaster`），`find_package` 用法不变。
