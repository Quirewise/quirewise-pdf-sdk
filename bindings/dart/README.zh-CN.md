# Quirewise PDF Dart 绑定

[English](README.md) · 简体中文

使用 Dart 3.11 或更高版本打开 PDF、读取页面信息、目录和文本，以及渲染 RGBA 位图。无需 Flutter。每个文档实例仅在一个 isolate 中使用，用完后调用 `close()`。

从[对应的原生版本](https://github.com/Quirewise/quirewise-pdf-sdk/releases/tag/native-v0.2.5)下载 Windows x64 的 `quirewise.dll` 或 Linux x64 的 `libquirewise.so`。按 `SHA256SUMS` 核验后放到可执行文件旁，或将 `QUIREWISE_DLL` 设置为绝对路径。Dart 包版本跟随 SDK 接口，使用同一 `native-v` 标签选择经过配套测试的绑定和动态库。

本包为 **0.64.0**，对应 SDK 0.64.0。`native-v0.2.5` 是当前*已发布*的最新原生标签（SDK 0.63.0）；配套的 0.64.0 原生发布标签在候选发布时创建。配旧原生库时绑定仍可加载，并按能力探测回退（见下文“光栅诊断”与“取消”），但新的安全、元数据、几何、页码、查看器偏好与内容查询保持 `unknown`/`null`，区域、用途与取消请求抛 `unsupported`。0.64.0 含 Dart 源级破坏性变更；升级前请阅读 [MIGRATION-0.64.md](MIGRATION-0.64.md)。

```yaml
dependencies:
  quirewise_pdf:
    git:
      url: https://github.com/Quirewise/quirewise-pdf-sdk.git
      ref: native-v0.2.5
      path: bindings/dart
```

```dart
import 'package:quirewise_pdf/quirewise_pdf.dart';

Future<int> pageCount(String path) async {
  final pdf = QuirewiseDocumentSource();
  try {
    return (await pdf.open(path)).pageCount;
  } finally {
    await pdf.close();
  }
}
```

`DocumentInfo.security` 独立返回加密事实和当前会话的有效打印权限：

```dart
final info = await pdf.open(path, password: password);
switch (info.security.printPermission) {
  case DocumentPrintPermission.allowed:
    // 正常打印。
    break;
  case DocumentPrintPermission.reducedQuality:
    // 只能经不超过 150 dpi 的低质量路径打印，且不能导出原始文档或
    // 全分辨率位图；消费者无法执行该限制时拒绝打印。
    break;
  case DocumentPrintPermission.denied:
  case DocumentPrintPermission.unknown:
    // 不打印；未知不等于允许。
    break;
}
```

`info.encrypted` 对已加密文档（解锁后仍是）为 `true`，对未加密文档为 `false`；
旧动态库缺少安全查询接口时为 `null`。同一回退路径把 `printPermission` 和
`session` 保持为未知，绝不转成“允许”。`/PrintScaling` 是查看器偏好，不属于
权限位。

`DocumentInfo.metadata` 保存打开时从 `/Info` 读出的快照：`title`、`author`、
`subject`、`keywords`、`creator`、`producer`、`created`、`modified`（原始 PDF
日期字符串，例如 `D:20261215153000+08'00'`，时区后缀原样保留）。每个字段是
`MetadataField`，其 `state` 区分 `absent`（缺失，值为 `null`）、`empty`（存在但
为空串）、`present`（非空 UTF-8）、`invalid`（类型错误、内嵌 NUL、非法 UTF-8
或超过 64 KiB 字段上限）与 `unavailable`（加密且锁定）。`info.title` /
`info.author` 仍是可空字符串：缺失或不可读为 `null`，空串为 `''`。

```dart
final info = await pdf.open(path);
final title = info.metadata.title;
if (title.state == MetadataState.present) {
  print(title.value); // UTF-8 Dart 字符串，close() 后仍可读
}
if (info.metadata.infoState == MetadataInfoState.unavailable) {
  // 加密且锁定：带密码重新 open 才能读取元数据。
}
```

元数据取自 `open()` 已持有的同一内存快照，之后移动、替换或删除原文件都不会
改变它。字符串是 Dart 值副本，不依赖原生句柄生命周期。旧 ABI 2 动态库缺少
`qwv_metadata_info` 时，所有字段保持 `unknown`，`title`/`author` 为 `null`。
## 页面几何、逻辑页码与查看器偏好

`PageInfo` 把原始矩形（`mediaBox`、`cropBox`，PDF 用户空间，未旋转、未乘
`/UserUnit`）与显示尺寸（`width`、`height`，旋转后 CropBox × `/UserUnit`，
只乘一次）分开，并给出归一化后的顺时针 `rotation`。`label` 是逻辑页码
标签，与真实 0 基页序号 `index` 分开；`userRectToDisplay()` 与
`displayRectToUser()` 各只应用一次旋转与 `/UserUnit`。

```dart
final page = await pdf.pageInfo(0);
print('${page.index}: ${page.label} ${page.width}x${page.height}pt '
    'rotate=${page.rotation}');
print('raw crop=${page.cropBox} userUnit=${page.userUnit}');

final labels = await pdf.pageLabels(); // 旧库为 null
print(labels?.labelFor(2)); // 逻辑标签；无 /PageLabels 时按默认十进制
final prefs = await pdf.viewerPreferences(); // 旧库为 null
print(prefs?.printScalingNone); // 仅 /PrintScaling /None；不是打印权限
```

旧版 ABI 2 动态库不导出 `qwv_page_info_ex`、`qwv_view_preferences` 或
`qwv_page_labels`：`PageInfo` 仍通过旧 `qwv_page_info` 给出
`width`/`height`/`rotation`，原始矩形、`/UserUnit`、逻辑标签、查看器偏好
与页码规则为 null（未知），不用默认值冒充。文档锁定时几何、页码与偏好查询
抛 `EngineErrorCode.locked`。`ViewerPreferences.printScalingNone` 是查看器
偏好，有效打印权限取 `DocumentInfo.security.printPermission`，二者独立。

页面内容标志为三态且需显式开启：`pageInfo(page)` 是几何快速路径，
`hasText`、`hasTransparency`、`hasVisibleText`、`hasSearchableText` 保持
`null`（未知），不提取全文也不渲染；`pageInfo(page, detectContent: true)` 才
调用 `qwv_page_content_flags` 填充。`contentUnknownReason` 给出原因位
（`pageContentUnknown*` 常量；旧库或调用失败为 `pageContentUnknownUnavailable
= 1 << 31`）。`null` 表示未知，绝不能当作 `false`/`true`。

## 构建与验证

在 Linux 上准备 Git、CMake 3.21+、Ninja、C 编译器、Python 3.10+ 和 Dart。从 SDK 根目录运行以下命令，构建使用当前 SDK 和[锁定的依赖](../../native/sources.lock.json)。Windows 使用 x64 MSVC 环境和 clang-cl，动态库路径换成 `dist/quirewise.dll`，详见[双平台测试](../../.github/workflows/native.yml)。

```sh
python native/tools/clone_quirewise.py
python native/tools/build_native.py
python native/tools/verify_native.py dist/libquirewise.so --fixture build/smoke.pdf
python native/tools/verify_security.py dist/libquirewise.so

python native/tools/verify_metadata.py dist/libquirewise.so
python native/tools/verify_page_geometry.py dist/libquirewise.so
export QUIREWISE_DLL="$PWD/dist/libquirewise.so"
export QUIREWISE_TEST_PDF="$PWD/build/smoke.pdf"
cd bindings/dart
dart pub get
dart analyze
dart test
dart run example/migration_064.dart "$QUIREWISE_TEST_PDF"
```

`example/migration_064.dart` 是可运行的 0.63 → 0.64 迁移检查（可空内容标志、
`DocumentInfo(security:)`、自定义 `DocumentSource`、区域请求、显式打印与取消、
旧库回退），详细说明见 [MIGRATION-0.64.md](MIGRATION-0.64.md)。

## 光栅诊断

`Raster` 携带 `opsSkipped`、`truncated` 以及 `RasterDiagnostics`
（`completeness`、`gaps`、`coverage`、`missingAppearances`、`missingWidgets`、
`needsAppearances`）。统一 `qwv_raster_page_ex` 入口下，一次 `rasterize()`
同时处理显示空间区域（`x`/`y`/`width`/`height`，左上原点、显示点）、输出用途
`RasterPurpose`（`legacy` 历史绘制；`view`/`print` 用途感知注释与可选内容）、
像素预算 `maxPixels` 与截断 `allowTruncated`，并返回 U02 跳过/截断诊断与 U03
缺失外观字段。输出框优先级：`outWidth`/`outHeight` 都 > 0 时等比适配，只给
一边按该边，都不给才用 `scale`。缺失外观、`needsAppearances` 或截断都会使
完整性为 `incomplete`（仅 `/NeedAppearances` 时至少 `unknown`）；`opsSkipped
== 0` 本身不能证明完整。

旧库：整页请求回退到 `qwv_raster_page_report`（支持 `allowTruncated`）或旧
`qwv_raster_page`；干净页为 `unknown`，两者皆无时 `allowTruncated: true` 抛
`EngineException(EngineErrorCode.unsupported)`。区域、非 legacy 用途与取消绝不
降级为 legacy 整页输出。仅含 U07 取消符号、没有统一 `ex` 的库：整页取消回退到
`qwv_raster_page_cancellable`；该 ABI 2 入口不输出 `truncated`，因此带
`operation` 的 `allowTruncated: true` 会抛 `unsupported`，不会谎报
`truncated=false`。

阶段覆盖、错误映射表和兼容性约定见
[RASTER_DIAGNOSTICS.md](RASTER_DIAGNOSTICS.md)。

## 取消

长时间渲染可在同一 isolate 或另一 isolate 中协作取消。操作标识单次使用：
`RasterOperation.begin()` 取得标识，传给 `rasterize(..., operation: op)`，
按标识取消，最后 `release()`。排队阶段取消会让调用在页面工作与像素分配前
返回 `EngineErrorCode.canceled`；执行中取消由原生解释器/光栅循环在下一个
检查点观察。调用返回后再取消报告 `RasterCancelResult.tooLate`，不会丢弃
已完成的结果。取消后文档句柄仍可继续使用，但调用尚未返回时不得 `close()`。

```dart
final op = RasterOperation.begin();
try {
  final future = source.rasterize(
    RasterRequest(page: 0, scale: 2, outWidth: 1200, outHeight: 1600),
    operation: op,
  );
  // 另一 isolate：Isolate.run(() => cancelRasterOperation(op.id));
  final raster = await future;
} on EngineException catch (e) {
  if (e.code == EngineErrorCode.canceled) {
    // 不返回部分位图；句柄仍可用。
  }
} finally {
  op.release();
}
```

`RasterOperation.cancelById`、`rasterOperationState`、
`releaseRasterOperation` 只依赖整数操作标识，可在任意 isolate 调用。动态库
缺少 `qwv_operation_*` 符号时 `RasterOperation.begin()` 抛
`EngineErrorCode.unsupported`，不会静默退化为不可取消渲染；不传 `operation`
的旧 `rasterize(request)` 行为不变。

仅含 U07 取消符号、没有统一 `qwv_raster_page_ex` 的库：整页 legacy 取消回退到
`qwv_raster_page_cancellable`；该入口不输出 `truncated`，因此
`allowTruncated: true` 与 `operation` 同时使用会抛 `unsupported`，不会把可能
截断的结果报成 `truncated=false`；区域与非 legacy 用途请求仍抛 `unsupported`。
回退与 `allowTruncated` 互斥约定见
[RASTER_DIAGNOSTICS.md](RASTER_DIAGNOSTICS.md)。

统一库通过 `QwvRasterRequest.operation_id` 携带取消；预取消在页面、锁定与预算
检查之前即返回 `-12`。原生调用前的预检失败（锁定文档、非法区域/缩放/预算参数、
不可用操作）不会提交操作：新分配的操作保持 `queued`，调用方应在失败后
`release()`；提交后的取消/失败由原生操作表记为 `cancelled`/`-12` 或
`failed`/状态。
