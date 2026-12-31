# Quirewise PDF Dart 绑定

[English](README.md) · 简体中文

通过 Quirewise 共享库打开 PDF、读取页面几何与元数据、按阅读顺序读取文本、搜索、
选择、复制、映射坐标并渲染 RGBA 页面。本包面向**共享库 ABI 3** 与 **0.67.0**
SDK；Flutter 可选。

动态库为 Windows x64 的 `quirewise.dll` 或 Linux x64 的 `libquirewise.so`，须与
Dart 包使用同一发行版本。任何 `qwv_abi_version()` 不等于 3 的库都会被明确拒绝；
不再探测旧符号，也不再回退到 ABI 2 路径。

```yaml
dependencies:
  quirewise_pdf:
    git:
      url: https://github.com/Quirewise/quirewise-pdf-sdk.git
      ref: v0.67.0
      path: bindings/dart
```

从 0.64.0 升级请先读 [MIGRATION-0.65.md](MIGRATION-0.65.md)：0.65.0 是破坏性
版本，FFI 层、值对象 API、统一文本快照模型与库加载方式均已重做。C 侧契约见
[`docs/ABI-3.md`](../../docs/ABI-3.md) 与
[`docs/MIGRATION-ABI-3.md`](../../docs/MIGRATION-ABI-3.md)。

## 加载与版本门

`QuirewiseNative.load()` 的解析顺序：

1. 显式参数 `libraryPath`；
2. 环境变量 `QUIREWISE_DLL`；
3. 可执行文件同目录的 `quirewise.dll` / `libquirewise.so`；
4. 当前目录的同名文件。

显式路径或 `QUIREWISE_DLL` 不会被其它候选替代。加载器先读取文件字节（用于报告
SHA-256），打开库后**只**调用 `qwv_abi_version()`：

- 返回值不是 3：在解析其它符号、读取任何结构之前抛出
  `QuirewiseIncompatibleLibraryException`；
- 通过后调用 `qwv_abi_check(3)`，急切绑定全部 86 个公开符号，并核对 23 个 Dart
  结构尺寸与冻结的 64 位 ABI 3 布局。

```dart
final native = QuirewiseNative.load();
print('${native.libraryPath} sha256=${native.librarySha256} '
    'abi=${native.abiVersion} version=${native.version} '
    'symbols=${native.boundSymbolCount}');
```

失败类型：`QuirewiseLibraryMissingException`（缺库）、
`QuirewiseLibraryLoadException`（不可读、权限拒绝或不是共享库）、
`QuirewiseIncompatibleLibraryException`（ABI 不匹配）、
`QuirewiseStatusException`（原生调用返回非零 `QwvStatus`）。

## 快速开始

```dart
import 'package:quirewise_pdf/quirewise_pdf.dart';

void main() {
  final document = QuirewiseDocument.open('paper.pdf');
  try {
    final page = document.pageGeometry(0);
    print('${page.width}x${page.height} pt, rotate=${page.rotation}');

    final snapshot = document.textSnapshot(
      0,
      flags: TextSnapshotFlags.readingOrder,
    );
    try {
      print(snapshot.sourceText);
      final hit = snapshot.hitTest(12.75, 189.85);
      if (hit.isHit) {
        final selection = snapshot.selectLogical(hit.caretU16, hit.caretU16 + 2);
        try {
          print(selection.copyText());
        } finally {
          selection.close();
        }
      }
    } finally {
      snapshot.close();
    }

    final image = document.raster(
      0,
      request: const RasterRequest(scale: 2.0, purpose: RasterPurpose.view),
    );
    print('${image.width}x${image.height} RGBA bytes=${image.bytes}');
  } finally {
    document.close();
  }
}
```

绑定是同步 FFI。文档句柄不是线程安全的：每个 isolate 使用一个句柄，用完关闭。
需要保持界面响应时把长任务放到辅助 isolate；操作 id 是进程级的，因此可从其它
isolate 取消正在运行的渲染。

## 文档、几何、安全与元数据

| API | 说明 |
|---|---|
| `QuirewiseDocument.open(path, {password, repairLevel, fontPolicy, native})` | 打开 UTF-8 路径；加密文档以锁定状态打开 |
| `pageCount`、`documentBytes`、`repairCount`、`lockState` | 文档事实 |
| `unlock([password])` | 解锁；错误密码抛出 `security`(-13) |
| `securityInfo` | 加密事实、锁定状态、有效打印权限、会话 |
| `metadata`、`title`、`author` | `/Info` 快照；Dart 副本在 `close()` 后仍可读 |
| `pageGeometry(index)` | 原始 MediaBox/CropBox、旋转、显示尺寸、`/UserUnit` |
| `viewPreferences` | `/ViewerPreferences` 子集 |
| `pageLabels` | `/PageLabels` 范围与 `labelFor(index)` |
| `outline` | 扁平化目录项 |
| `pageContentFlags(index)` | 三态内容标志（`bool?`，不猜测） |
| `pageAnalysis(index)` | 显式页分析（隐藏文本、扫描/OCR、重复层、结构） |
| `textSnapshot(index, {flags})` | 文本快照；调用方关闭 |
| `raster(index, {request})` | 统一光栅入口；返回复制的 RGBA8 |
| `fontPolicy`、`setFontPolicy`、`refreshFonts`、`fontDiagnostics` | 文档级字体策略与诊断 |
| `close()` | 释放句柄；幂等 |

`PageGeometry` 把原始框（PDF 用户空间、未旋转、未乘 `/UserUnit`）与显示尺寸
（旋转后的有效 CropBox 乘一次 `/UserUnit`）及归一化顺时针 `rotation` 分开。
`PdfRect userRectToDisplay(...)` / `displayRectToUser(...)` 只应用一次旋转与
`/UserUnit`，互为逆变换。

加密文档以锁定状态打开。`open` 传入错误密码仍会返回句柄，其 `lockState` 为
`DocumentLockState.wrongPassword`；`unlock` 传错密码抛出 `security`(-13)，句柄
仍可继续尝试。所有者密码授予全部权限。

`SecurityInfo.printPermission` 与 `/PrintScaling` 无关：

| `PrintPermission` | 阅读器处理 |
|---|---|
| `allowed` | 正常打印 |
| `reducedQuality` | 只允许不超过 150 dpi、且不能导出原文档或全分辨率位图的低质量打印路径 |
| `denied` | 不得打印；用户解锁后 `VIEW` 仍可渲染 |
| `unknown` | 不得打印；`unknown` 永远不等于 `allowed` |

`denied`/`unknown` 的 `PRINT` 请求由库以 `security` 失败关闭；预取消优先于权限
检查。

对 `reducedQuality`，绑定在调用库之前对每个 `PRINT` 光栅请求强制执行 150 dpi
上限：

```dart
final document = QuirewiseDocument.open('restricted.pdf', password: 'user');
// reducedQuality：dpi = scale * 72，因此 scale 必须 <= 150 / 72。
final page = document.raster(
  0,
  request: const RasterRequest(
    purpose: RasterPurpose.print,
    scale: 2.0, // 144 dpi：允许
  ),
);
try {
  document.raster(
    0,
    request: const RasterRequest(
      purpose: RasterPurpose.print,
      scale: 4.0, // 288 dpi：原生调用前拒绝
    ),
  );
} on QuirewiseReducedQualityPrintException catch (error) {
  print('refused ${error.requestedDpi} dpi > ${error.maxDpi} dpi');
}
```

`scale` 是每显示点的设备像素，1 显示点 = 1/72 英寸，故 `dpi = scale * 72`；
`PrintPolicy.reducedQualityMaxDpi`（150）与
`PrintPolicy.reducedQualityMaxScale`（`150 / 72`）给出上限。精确的 150 dpi
边界可接受（浮点容差），超过即抛出
`QuirewiseReducedQualityPrintException`（含 `scale`、`requestedDpi`、`maxDpi`），
不分配像素且句柄仍可用。检查位于 `RasterImage.capture`，因此
`document.raster` 与直接 capture 调用都受约束。`VIEW` 永不受限；`allowed`
会话（包括 owner 解锁）也不受限。绑定不提供原文档或全分辨率导出接口，因此
≤ 150 dpi 光栅路径是 `reducedQuality` 会话唯一的 `PRINT` 路径；若消费者自行
增加导出，也必须保持低质量路径。

`PageContentFlags` 为三态：`true`、`false` 或 `null`（未确定）。`unknownReason`
携带 `PageContentUnknown` 位；不得把 `null` 当作不存在。`PageAnalysis` 独立、
显式启用，不改变页面几何或内容标志，也不触发光栅化。

## 文本快照、簇与交互

`textSnapshot(index, flags: ...)` 的 `flags` 为 0（视觉行与绘制顺序）或
`TextSnapshotFlags.readingOrder`（多栏、竖排、RTL、结构树、表格与公式的阅读
顺序），可再或上 `TextSnapshotFlags.skipGlyphImages`（只为统一接受；不会生成
合成字形图）。

- **文本模型**：`sourceText` 是逻辑页文本（按行序、行间一个 `U+000A`）；
  `normalizedText` 应用搜索规范化（兼容连字展开、可选变音符折叠、零宽移除、
  简单大小写折叠、空白折叠、行末连字符连接）。
- **偏移**：交互偏移为 UTF-16 码元（`*U16`），字节偏移为 UTF-8 字节。簇区间
  为半开 `[start, end)`，无字形或未映射簇可为空。转换不拆代理对；内部偏移
  映射到其标量起点。
- **簇**：`TextCluster` 含身份、可见性、书写模式、方向、标志、字形/源计数、
  两种范围、原点、基线、推进与用户空间选区四边形。
- **选择**：`selectLogical`、`selectNormalized`、`selectPoints` 扩展到整簇，
  不拆连字、组合序列、ActualText 或代理对。`TextSelection` 拥有复制的文本、
  簇 id 与四边形，快照关闭后仍有效；用 `close()` 释放。
- **搜索**：在规范化文本上运行；`search(query, fromNormU16: ...)` 返回规范化
  偏移，`normalizedRangeToLogical` / `logicalRangeToNormalized` 在规范化与逻辑
  偏移间换算。空查询或越界查询返回 `found == false` 且成功。
- **命中**：用户空间（pt，`y` 向上）。未命中返回 `TextHitKind.none`，
  `cluster`/`line` 为 `TextHit.noIndex`（`0xFFFFFFFF`）。

`TextMapping.init(native, pageGeometry, {viewport, scale, mirrorX, mirrorY})`
在用户、显示与设备空间之间映射。设备像素中心为 `(px + 0.5, py + 0.5)`；视口
范围按 `ceil()` 契约。`hitTestSpace` 与 `selectPointsSpace` 通过映射接受显示或
设备坐标。用 `dispose()` 释放映射。

### UTF-8、UTF-16 与负例

`offsets.dart` 在进入原生调用前校验输入：

```dart
final bytes = strictUtf8Encode('A\u{20000}\uFE01B😀'); // 13 个 UTF-8 字节
final text = strictUtf8Decode(bytes);                   // 严格解码，不产生 U+FFFD
final piece = sliceUtf16(text, 1, 4);                   // U+20000 + VS16
final span = sliceUtf8(bytes, 0, 8);                    // 同一段，字节范围
final offset = utf16OffsetToUtf8Byte(text, 2);          // 1（标量起点）
```

- `strictUtf8Encode` / `strictUtf8Decode` 拒绝非法 UTF-8、超长编码、编码后的
  代理项、超出 U+10FFFF 的值与孤立代理项。
- `sliceUtf16` / `sourceTextForU16Range` 拒绝负长度、反向、越界以及会拆开代理对
  的端点。
- `sliceUtf8` / `sourceTextForByteRange` 拒绝负长度、反向、越界、落在多字节
  序列内部或非法 UTF-8。
- 原生换算入口对越界簇与偏移返回 `invalid_argument`，对原始非法 UTF-8 查询
  返回失败且不改写结果结构；含 NUL 的查询抛出 `ArgumentError`。

## 光栅、权限与取消

`RasterRequest` 选择用途（`view`/`print`）、`scale`（每显示点的设备像素）、
`maxPixels`（0 使用 4096×4096 默认预算）、可选的显示空间 `region`
（`PdfRect`，左上原点，`y` 向下）、`allowTruncated` 与可选 `operationId`。
没有 legacy 用途。`RasterImage.capture` 复制 RGBA8 像素（自上而下、无行填充）
并释放原生报告，因此结果在 `document.close()` 后仍有效。

- 预算不足抛出 `resourceLimit`(-11)，不分配像素。
- 截断需显式 `allowTruncated: true`；结果报告 `truncated == true` 且
  `width * height <= maxPixels`。
- `coverage`、`opsApplied`、`opsSkipped`、`annotationsMissingAppearance`、
  `widgetsMissingAppearance`、`needsAppearances` 描述报告。
- `pixelAt(x, y)` 返回 `(r, g, b, a)`；`nonWhitePixelCount()` 统计白底墨迹。

```dart
final operation = RasterOperation.begin(document.native);
try {
  final image = document.raster(
    0,
    request: RasterRequest(scale: 4.0, operationId: operation.id),
  );
  // 运行中取消可能输掉竞态，此时图像完整返回。
} on QuirewiseStatusException catch (error) {
  if (error.status == QwvStatus.cancelled) {
    // 不会返回部分像素；句柄仍可用。
  }
} finally {
  operation.release();
}
```

操作 id 进程内唯一且单次使用。取消幂等，可从任何能访问操作表的 isolate 发起
（`RasterOperation.cancelById` 配合已加载的绑定）。预取消在页面、权限与预算
工作之前返回 `cancelled`；运行中取消在光栅检查点观察，可能输掉竞态。取消不会
关闭或使文档句柄失效。`release()` 返回 `done`、`unknown` 或 `busy`。

## 字体策略与诊断

字体策略为文档级、按句柄隔离。默认策略（`FontFlags.defaultFlags`）允许已配置
的用户目录（默认为空）并关闭系统发现，因此离线且确定。库把目录字符串复制进
句柄。

```dart
final document = QuirewiseDocument.open(
  'paper.pdf',
  fontPolicy: FontPolicy.userDirectories(['/opt/reader/fonts']),
);
document.setFontPolicy(FontPolicy.deterministic); // 仅嵌入程序与内置资产
document.refreshFonts();                          // 丢弃缓存选择
for (final diagnostic in document.fontDiagnostics(0)) {
  print('${diagnostic.code}: ${diagnostic.message}');
}
```

- `FontFlags.allowUserDirs` 按顺序探测配置的 `userDirs`。
- `FontFlags.allowSystem` 探测配置的 `systemDirs`，为空时探测平台默认目录。
  宿主字体只读，不得复制进包、日志或输出。
- `FontFlags.deterministic` 忽略用户与系统目录。
- `setFontPolicy(null)` 重置为默认策略。非法策略（未知标志、缺失目录指针）会被
  拒绝且不改变当前策略；打开时传入非法策略同样失败。

`fontDiagnostics(page)` 按当前策略解析页面布局与全部字形，返回来源与选择事件，
如 `pdf/select/identified`、`pdf/select/deterministic`、
`pdf/select/mapped_builtin`、`pdf/select/mapped_user`、
`pdf/font/deterministic`、`pdf/font/missing`。`FontDiagnostic.code` 为稳定标识；
`message` 可能变化；`path` 仅作提示，可能指向被读取的宿主字体。

## 目录与测试

- `lib/`：包实现（`quirewise_pdf.dart` 为公开入口）。
- `example/quickstart.dart`：可运行快速开始。
- `test/`：真实库测试；夹具在 `test/fixtures/`。
- `tool/load_probe.dart`：带稳定退出码的加载探针。
- `../../examples/dart_reader/`：独立阅读器示例与验收套件（不依赖 LumaLeaf）。

测试只使用真实动态库与真实夹具；既有 ABI 3 套件缺少配置时直接失败而不是跳过；可选的视图编辑/扫描套件仅在未设置 `QUIREWISE_PDF_VIEW_DLL` 时明确跳过（见下文）：

| 环境变量 | 用途 |
|---|---|
| `QUIREWISE_DLL` | 被测 ABI 3 `quirewise.dll` 或 `libquirewise.so` |
| `QUIREWISE_ABI2_LIBRARY` | 真实 ABI 2 旧库，仅用于错库拒绝测试 |
| `QUIREWISE_TEST_FONT_DIR` | 含字体文件的目录，用于用户目录字体策略测试 |
| `QUIREWISE_PDF_VIEW_DLL` | 可选：以 `QUIREWISE_PDF_SDK_BUILD_EDIT=ON` 构建的共享 `Quirewise::PdfView`；启用视图编辑/扫描 Dart 真库测试 |
| `QUIREWISE_EXPECT_SHA256` | 可选：期望的库 SHA-256 |

```sh
cd bindings/dart
dart pub get
dart format --output=none --set-exit-if-changed lib test
dart analyze
dart test -r expanded

# 独立阅读器示例与验收测试
cd ../../examples/dart_reader
dart pub get
dart test
dart run bin/quirewise_reader.dart \
  --pdf ../../bindings/dart/test/fixtures/text/cjk-lines.pdf \
  --lib "$QUIREWISE_DLL" --out reader-out --zoom 2.0 --rotate 0 --query 国家图书馆
```

测试覆盖：版本/布局门与全部导出符号；缺库、损坏库、权限拒绝与真实 ABI 2 旧库；
打开/关闭/重开、修复、UTF-8 路径；几何、页码与偏好；元数据；内容标志与页分析；
安全与打印权限；文本快照、簇、UTF-8/UTF-16 偏移、选择、复制、搜索、命中与
映射；6 个阅读顺序夹具；字体策略与诊断；光栅模式、区域、预算、截断、不可见
文本、权限与取消；以及 0° 与 90° 下的阅读器序列与标注图断言。

旧库拒绝测试所需的真实 ABI 2 二进制可从历史 native 发行版下载，或由更早的 SDK
标签构建；测试先确认它报告 ABI 2 且仍导出 `qwv_open_file`，再断言加载器明确拒绝。

## 限制

- 绑定为同步 FFI，且仅支持 x64；加载时核对结构尺寸，非 64 位进程会被拒绝。
- 句柄非线程安全，调用运行期间不得关闭；取消不会使句柄失效。
- 运行中取消可能输掉与已完成渲染的竞态；预取消的验收结果是确定的，跨 isolate
  运行测试同时接受 `cancelled` 与 `completed` 两种结果。
- 原始 `Qwv*` 结构为内部类型，测试用其构造布局门负例；应用代码使用值对象。
- 宿主系统字体为显式启用且只读。不存在的字体目录是诊断而非错误，解析器会回退
  到嵌入程序与内置资产。
- 示例阅读器默认取规范化文本首个词作为查询，并要求页面至少有 2 个簇；可用
  `--query` 指定搜索词，或把它作为真实查看器的起点。


## 可选视图编辑/扫描 Dart 消费者

`lib/src/view_edit.dart` 中新增的 `ViewEditDocument` / `ViewEditNative` 由
`package:quirewise_pdf` 导出，通过 FFI 调用以
`QUIREWISE_PDF_SDK_BUILD_EDIT=ON` 构建的共享 `Quirewise::PdfView`（要求 PDF
库以 EDIT+SCAN 构建并具备 ImgProc/Vision 包）。它直接消费 C11
`qw_pdf_view_edit_*` API：内存打开、枚举/查找绘制、读像素、RGBA8 或
Gray8+alpha 替换、绘制实例/页面旋转、Gray8 扫描纠偏 detect/preview/apply、
撤销/重做和编辑后 PDF 序列化。

设置环境变量 `QUIREWISE_PDF_VIEW_DLL` 指向该共享库即可用真实原生调用运行
`test/view_edit_test.dart`；未设置时该可选测试组明确显示为跳过（既有 ABI 3
测试仍要求 `QUIREWISE_DLL`）。视图编辑 ABI 与 ABI 3 `quirewise.dll` 分离，
绝不回退加载它。Dart 绑定不暴露 PDF Edit project journal；event 11 重放由
PDF/C11 证据覆盖。
