# Changelog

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
