# quirewise-pdf-sdk

[Dart bindings](bindings/dart/README.md) · [Dart 接入指南](bindings/dart/README.zh-CN.md)

Quirewise 的应用层 PDF 栈：**一个仓库，三个库，一个版本**。

```
quirewise-pdf  →  view  →  render  →  raster
                (句柄)   (显示列表)   (像素)
```

| 目录 | 库 / 目标 | 作用 | 稳定 ABI |
|---|---|---|---|
| `view/` | `Quirewise::PdfView` | 文档句柄、页几何、加密三态、outline/link、文本层（run + 字符 quad）、图像 blob 与字体程序、句柄预算、引用计数 | `QUIREWISE_PDF_VIEW_ABI_VERSION` |
| `render/` | `Quirewise::PdfRender` | 内容流 → 版本化显示列表（路径/文本/图像/渐变/网格/图案/注释外观/透明组/SMask/OCG）；**不产生像素** | `QUIREWISE_PDF_RENDER_ABI_VERSION` + `QW_PDF_DISPLAY_LIST_VERSION` |
| `raster/` | `Quirewise::PdfRaster` | 显示列表 → RGBA8 位图：扫描转换、混合模式、字形轮廓、图像采样、视口/截断/缩略图；**不解析 PDF** | `QUIREWISE_PDF_RASTER_ABI_VERSION` |

## 为什么合并

这三个组件原本是三个仓库。四天内它们分别产生了 59 / 42 / 57 个版本、彼此锁步演进
（一次特性同时改三个仓），测试夹具重复 43%，而对内只有一个消费者、对外只交付
一个 C API / 一个 Python 模块。仓库边界没有对齐变更边界。

合并后：

- **一个版本轴**：`version.cmake` 里的 `QUIREWISE_PDF_SDK_VERSION`，三个组件共用；
- **三套 ABI 契约不变**：每个头文件里的 `*_ABI_VERSION` 仍然独立演进，消费者按需
  校验；显示列表仍是 append-only 的长期 ABI；
- **一份测试与夹具**：`view/render/raster` 各自的测试目录与 golden 基线在同一棵树里；
- **一次 CI**：跨层改动是一个 PR、一次构建。

`quirewise-pdf`（解析与写出）**不在**本仓库，它有自己的消费者（CLI 转换路径）和
不稳定的内部 ABI，继续独立维护。

## 构建

需要解析器与共享包（同 workspace 内的兄弟仓库），或已安装的前缀：

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DQUIREWISE_TYPES_SOURCE_DIR=../quirewise-types `
  -DQUIREWISE_CORE_SOURCE_DIR=../quirewise-core `
  -DQUIREWISE_PDF_SOURCE_DIR=../quirewise-pdf `
  -DQUIREWISE_CRYPTO_SOURCE_DIR=../quirewise-crypto `
  -DQUIREWISE_DEFLATE_SOURCE_DIR=../quirewise-deflate `
  -DQUIREWISE_PNG_SOURCE_DIR=../quirewise-png `
  -DQUIREWISE_JPEG_SOURCE_DIR=../quirewise-jpeg `
  -DQUIREWISE_JP2_SOURCE_DIR=../quirewise-jp2 `
  -DQUIREWISE_JBIG2_SOURCE_DIR=../quirewise-jbig2 `
  -DQUIREWISE_CCITT_SOURCE_DIR=../quirewise-ccitt
cmake --build build
ctest --test-dir build --output-on-failure
```

单个组件也可以单独构建（`cmake -S view -B build-view`），版本从 `../version.cmake`
继承；这仅用于调试，发布与 CI 走仓库根目录。

## 消费

```cmake
add_subdirectory(quirewise-pdf-sdk)
target_link_libraries(app PRIVATE Quirewise::PdfView)    # 只要句柄/文本层
target_link_libraries(app PRIVATE Quirewise::PdfRaster)  # 要像素（会带上 render/view）
```

或安装后：

```cmake
find_package(QuirewisePdfView CONFIG REQUIRED)
find_package(QuirewisePdfRender CONFIG REQUIRED)
find_package(QuirewisePdfRaster CONFIG REQUIRED)
```

安装仍然产出三套 CMake 包（`QuirewisePdfView` / `QuirewisePdfRender` /
`QuirewisePdfRaster`），`find_package` 用法与合并前一致。

## 加密事实、会话与打印权限

`qw_pdf_view_security_info()`（quirewise-pdf-view ABI 33）独立返回：

- `encryption`：未加密或已加密；解锁后仍保持已加密；
- `lock_state`：已解锁、锁定或最后一个密码被拒绝；
- `session`：无会话、用户或所有者（空密码只尝试用户槽位）；
- `print_permission`：未知、允许、仅受限质量或禁止。锁定 / 密码错误 /
  `/P` 无法解释时为未知，调用方不得把未知当作允许。

`REDUCED_QUALITY` 要求调用方走不超过 150 dpi 的低质量打印路径，且不能把
原始文档或全分辨率位图直接交给打印机；无法执行该限制时应拒绝打印。
`/PrintScaling` 属于查看器偏好，与权限位无关，单独通过
`qw_pdf_view_preferences()` 读取。

动态库 `qwv` 保持 ABI 2。新符号 `qwv_security_info` 按需探测；旧库没有该
符号时，Dart 绑定把加密事实、打印权限和会话身份保持为未知，而不是当作未加密
或允许。

## 版本与发布

- `VERSION` / `version.cmake` 是唯一版本源；三个组件的 `project(... VERSION ...)`
  都取自它，不再各自 bump。
- 发布由 `quirewise-dist` 的 superbuild 统一装配；本仓库不单独出产物。
- 历史：本仓库由 `quirewise-pdf-view`、`quirewise-pdf-render`、`quirewise-pdf-raster`
  三个仓库合并而成，三条历史都保留在 git 图里（`import ... under ...` 提交）。

## 许可

MIT，见 `LICENSE`。各组件目录下的 `LICENSE` 为合并前原件。

## Licensing · 许可

The C SDK is MIT licensed. The [Dart bindings](bindings/dart/LICENSE) and [shared library wrapper and tools](native/LICENSE) use Apache-2.0 with the original MIT notices retained in each directory.

C SDK 采用 MIT 许可。Dart 绑定、动态库封装和配套工具采用 Apache-2.0 许可，各目录均保留原 MIT 声明。
