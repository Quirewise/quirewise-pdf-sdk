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
| `render/` | `Quirewise::PdfRender` | 内容流 → 版本化显示列表（路径/文本/图像/渐变/网格/图案/注释外观/透明组/SMask/OCG/统一文本布局）；**不产生像素** | `QUIREWISE_PDF_RENDER_ABI_VERSION` + `QW_PDF_DISPLAY_LIST_VERSION` |
| `raster/` | `Quirewise::PdfRaster` | 显示列表 → RGBA8 位图：扫描转换、混合模式、字形轮廓、布局文本与内置回退、图像采样（通用采样入口）、设备对齐分带/视口/截断/缩略图；**不解析 PDF** | `QUIREWISE_PDF_RASTER_ABI_VERSION` |

## 文档索引

- [`view/README.md`](view/README.md)：文档句柄、加密三态与打印权限、元数据、页面几何/逻辑页码/查看器偏好、屏幕与打印用途、协作取消（`qw_pdf_view_op_*`、64 槽/单次、取消后句柄可用、与 `close` 顺序）、页面内容标志（三态/未知/`unknown_reason`）、页面布局（`pdf_view_layout.h`，含复杂文本细化）。
- [`render/README.md`](render/README.md)：内容流 → 版本化显示列表；统一文本布局、`page_ctm` 复合与 Form scope 匹配。
- [`raster/README.md`](raster/README.md)：光栅器、区域/预算/截断、purpose 数值对照表、缩略图、qwv 公共头与镜像清单； 文本诊断、设备对齐分带（`has_device_rect`）与 通用 通用采样入口。
- Dart 绑定：[`bindings/dart/README.md`](bindings/dart/README.md)（English）、[`bindings/dart/README.zh-CN.md`](bindings/dart/README.zh-CN.md)（简体中文）、[`bindings/dart/MIGRATION-0.65.md`](bindings/dart/MIGRATION-0.65.md)（0.64 → 0.65 破坏性变更与迁移，ABI 2 → 3）；独立阅读器示例与验收测试：[`examples/dart_reader/README.md`](examples/dart_reader/README.md)（无需 LumaLeaf，报告真实库路径/SHA-256 并输出标注图）。
- 共享库 ABI：[`docs/ABI-3.md`](docs/ABI-3.md)（ABI 3 参考：版本门、结构、所有权、权限/取消、导出）与 [`docs/MIGRATION-ABI-3.md`](docs/MIGRATION-ABI-3.md)（ABI 2 → 3 迁移）。头文件：[`native/include/quirewise/qwv.h`](native/include/quirewise/qwv.h)。
- 变更记录：[`CHANGELOG.md`](CHANGELOG.md)；动态库封装与验证脚本见 `native/`。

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

`quirewise-pdf`（解析与写出）**不在**本仓库，它有自己的消费者（CLI 转换路径）。
SDK 通过其公共读契约 `quirewise/pdf/pdf.h`（含 `quirewise/pdf/pdf_model.h`）访问
对象模型与提取接口；解析器/写入器内部 ABI 继续独立维护。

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

## 共享库 ABI 3（`qwv`）

SDK 0.65.0 的共享库是 **ABI 3**：Windows 产物 `quirewise.dll`，Linux 产物
`libquirewise.so`。调用方必须先用 `qwv_abi_version()` 确认返回 3；返回 2 的
旧库必须明确拒绝，不探测旧符号、不自动降级。结构在读取或写入前校验
`struct_size`、`abi_version` 与 `reserved`，ABI 2 结构分别以
`struct_size`（-16）或 `abi_mismatch`（-15）失败。ABI 2 的打开/页几何/页文本/
光栅/取消旧入口已删除，替换表与完整规则见 `docs/ABI-3.md` 和
`docs/MIGRATION-ABI-3.md`。

```powershell
$src = (Resolve-Path ..).Path
cmake -S native -B native-build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DQUIREWISE_SRC_DIR="$src" `
  -DQUIREWISE_VIEW_BUILD_TESTS=ON
cmake --build native-build --parallel
ctest --test-dir native-build --output-on-failure
```

`QUIREWISE_SRC_DIR` 指向含兄弟源码检出（`quirewise-types`、`quirewise-core`、…、
`quirewise-pdf`）的目录，且**必须是绝对路径**（组件会按各自源码目录解析兄弟仓；只写
`..` 会在 render/raster 的 `add_subdirectory` 中解析到错误位置）。SDK 仓库与它们并列时
用 `(Resolve-Path ..).Path` 得到该绝对路径，独立构建时直接传绝对路径。

`native/sources.lock.json` 是本仓库公开 CI 用的 11 个**已公开可获取**的固定提交；
本地候选的源码组合以发布清单/已物化布局为准，不得把尚未公开的本地提交写进该锁。
`native/tools/build_native.py` 会拒绝 `.native/src` 中与锁提交不一致的检出；
`native/tools/clone_quirewise.py` 在拉取后同样校验 HEAD。遇到不一致时重新运行
clone 脚本，不要跳过校验或把本地提交冒充公开依赖。

原生测试只包含公开头并链接共享库：`qwv_abi_test`、`qwv_text_test`、
`qwv_raster_test`、`qwv_lifecycle_test` 与 `qwv_consumer`。
`native/tools/verify_abi.py` 将动态导出表与 `qwv.h` 的 `QWV_API` 声明逐一比对。

## 加密事实、会话与打印权限

`qw_pdf_view_security_info()`（quirewise-pdf-view ABI 34）独立返回：

- `encryption`：未加密或已加密；解锁后仍保持已加密；
- `lock_state`：已解锁、锁定或最后一个密码被拒绝；
- `session`：无会话、用户或所有者（空密码只尝试用户槽位）；
- `print_permission`：未知、允许、仅受限质量或禁止。锁定 / 密码错误 /
  `/P` 无法解释时为未知，调用方不得把未知当作允许。

`REDUCED_QUALITY` 要求调用方走不超过 150 dpi 的低质量打印路径，且不能把
原始文档或全分辨率位图直接交给打印机；无法执行该限制时应拒绝打印。
`/PrintScaling` 属于查看器偏好，与权限位无关，单独通过
`qw_pdf_view_preferences()` 读取。

动态库 ABI 3 的 `qwv_security_info()` 返回同一组事实。`qwv_raster()` 对
PRINT 用途强制权限：有效打印权限为 `ALLOWED` 或 `REDUCED_QUALITY` 时才渲染；
`DENIED` 与未知都以 `security`（-13）失败关闭，VIEW 不受打印权限限制。
`/PrintScaling` 仍只是查看器偏好。旧库探测与自动降级已删除；调用方先通过
`qwv_abi_version()` 做版本门。

## 文档元数据

`qw_pdf_view_metadata()` 从已打开句柄的同一内存快照读取 `/Info`：标题、作者、
主题、关键词、创建者、生成程序、创建日期与修改日期。字符串复用解析器的元数据
解码逻辑（PDFDocEncoding、带 BOM 的 UTF-16BE、带 BOM 的 UTF-8）并统一返回
UTF-8；不按路径重开、不提取页面内容。`/Title`、`/Author` 等字段各自报告
`ABSENT`、`EMPTY`、`PRESENT`、`INVALID` 或 `UNAVAILABLE`：缺失、空字符串、
损坏/超长字段（单字段原始数据上限 64 KiB）和加密锁定分别有明确状态，互不混淆。
一个损坏字段只影响自身，页码与页面查询不受影响。日期按 PDF 原始字符串返回
（例如 `D:20261215153000+08'00'`），时区后缀原样保留。

返回值中的字符串指针借用句柄 arena，在 `qw_pdf_view_close()` 或下一次成功的
`qw_pdf_view_unlock()` 之前有效，无需也不能由调用方释放。动态库 ABI 3 的
`qwv_metadata_info()` 校验 `QwvMetadataInfo` 布局门，返回的字符串是调用方
拥有、需用 `qwv_metadata_free()` 释放的 UTF-8 副本；元数据不可用或缺失时
字段状态明确，不把未知当成空字符串。
### 原生静态消费者（Windows x64）

不需要 Dart 或共享 DLL 时，可以直接静态链接 `Quirewise::PdfRaster`。最小示例是
`raster/examples/native_consumer.c`：在内存中构造 PDF，用
`qw_pdf_view_open_memory()` 打开后立即覆写并释放输入，连续 20 次用
`qw_pdf_raster_thumbnail()` 生成 128 × 96 缩略图，释放图像并关闭；同时覆盖空输入、
损坏输入、像素预算、图像反复释放和锁定文档。

```powershell
# 先按上面的构建命令配置（--target 只构建消费者与所需库）
cmake --build build --target quirewise_native_consumer
build\raster\quirewise_native_consumer.exe
build\raster\quirewise_native_consumer.exe --encrypted raster\tests\data\pdf\encrypted-rc4.pdf
```

MSVC 19.51 x64（Visual Studio 18 2026）与 MinGW GCC 15.2 x64 均已验证。CMake 会为
MSVC 的 view 目标启用 C17 与 `/experimental:c11atomics`：MSVC 的 `<stdatomic.h>` 需要
这两项才能使用 C11 原子操作，默认的 `/std:c11` 会报 C1189。core 的
`QW_ARENA_TRACE` 调用位置在 MSVC 下改用 `_ReturnAddress()`，不再引用
`__builtin_return_address`。该示例源文件同时是合法 C++（实测 `g++ -x c++` 与
MSVC `/Tc` 都能链接同一组静态库并运行）。`--encrypted` 使用固定夹具，密码为
`secret`。MSVC 默认使用 `/MD`，目标机需要 VC 运行库；若希望单文件分发，可加
`-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`（`/MT`），此时消费者只导入
`KERNEL32.dll`。

安装后消费时，先构建全部目标（依赖的 `*_BUILD_TOOL` 也会被安装）：

```powershell
cmake --install build --prefix <prefix>
cmake -S consumer -B consumer\build -G Ninja -DCMAKE_PREFIX_PATH=<prefix>
```

外部工程执行 `find_package(QuirewisePdfRaster CONFIG REQUIRED)` 后链接
`Quirewise::PdfRaster` 即可。消费者只用 `quirewise/pdf_raster/pdf_raster.h` 与
`quirewise/pdf_view/pdf_view.h` 及其传递头文件；静态库清单见安装前缀
`lib/cmake/QuirewisePdfRaster/QuirewisePdfRasterTargets.cmake`。C SDK 与
`native/sources.lock.json` 固定的 11 个依赖均为 MIT；`native/` 的共享 DLL 封装与工具
为 Apache-2.0，原 MIT 声明保留在 `native/LICENSES/MIT.txt`。

## 版本与发布

- `VERSION` / `version.cmake` 是唯一版本源；三个组件的 `project(... VERSION ...)`
  都取自它，不再各自 bump。
- 发布由统一的 superbuild 装配；本仓库不单独出产物。
- 历史：本仓库由 `quirewise-pdf-view`、`quirewise-pdf-render`、`quirewise-pdf-raster`
  三个仓库合并而成，三条历史都保留在 git 图里（`import ... under ...` 提交）。

## 许可

MIT，见 `LICENSE`。各组件目录下的 `LICENSE` 为合并前原件。

## Licensing · 许可

The C SDK is MIT licensed. The [Dart bindings](bindings/dart/LICENSE) and [shared library wrapper and tools](native/LICENSE) use Apache-2.0 with the original MIT notices retained in each directory.

C SDK 采用 MIT 许可。Dart 绑定、动态库封装和配套工具采用 Apache-2.0 许可，各目录均保留原 MIT 声明。
