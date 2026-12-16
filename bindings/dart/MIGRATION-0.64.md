# 从 0.63 迁移到 0.64（Dart 绑定）

本指南对应 `quirewise_pdf` **0.64.0** 与 SDK **0.64.0**（`VERSION`/`version.cmake`）。
C ABI 保持不变（`qwv` ABI 2、view 33 / render 22 / raster 3），旧 `qwv_*` 符号签名
与调用约定不变；破坏性变更集中在 Dart 公开 API。可运行示例见
[`example/migration_064.dart`](example/migration_064.dart)，逐项复核编号 D1–D8
来自 `evidence/review/manual-interface-review.md` §7.1。

## 版本决策

- 包版本 `0.63.0` → `0.64.0`（`pubspec.yaml`），SDK 版本轴同步为 `0.64.0`。
- 预 1.0 语义化版本：源级破坏性变更递增 minor（0.64.0）；C ABI 未破坏，不升
  major。包名、依赖约束（`ffi`、`lints`、`test`、SDK `^3.11.0`）不变。
- 原生动态库需配套新的 `native-v*` 发布标签；**旧库（`native-v0.2.5`，SDK
  0.63.0）仍可加载**，绑定按能力探测走回退（见下文“旧库回退矩阵”）。发布时
  由维护者创建新 tag 并同步 README 中的 `ref`；本地候选未发布，不伪造 tag。
- 0.64.0 不提供 `unlock()`：Reader 若需“同句柄解锁/刷新”，目前只能
  `close()` 后 `open(password:)`（见“已知限制”）。

## 破坏性变更总表

| # | 变更 | 0.63 | 0.64 | 迁移动作 |
|---|---|---|---|---|
| D1 | `PageInfo.hasText`/`hasTransparency` | `bool`；`pageInfo()` 硬编码 `hasText: true` | `bool?`；默认 `null`（未检测），仅 `pageInfo(page, {detectContent: true})` 检测 | 用 `== true` / `?? false` / `has*Known`；未知不得当 false |
| D2 | `DocumentInfo.encrypted` | `final bool`；构造参数 `encrypted` | `bool?` getter（由 `security.encryption` 派生）；构造改用 `security:` | 读 `security.encryption`/`printPermission`；`null` 是未知 |
| D3 | `RasterRequest.isFullPage` | `width <= 0 \|\| height <= 0` | `width == 0 && height == 0`（且 `x/y` 为 0）；新增 `hasRegion` | 整页全 0；区域宽高均 > 0；单边 0/负值→`argument` |
| D4 | `DocumentSource` 抽象接口 | `pageInfo(int)`、`rasterize(RasterRequest)` | 新抽象 `viewerPreferences()`/`pageLabels()`；`pageInfo(..., {detectContent})`、`rasterize(..., {operation})` | 自定义实现/Mock 补方法与签名 |
| D5 | `DocumentInfo` 字段/构造 | `path,pageCount,title,author,encrypted,repairCount` | 新增 `security`/`metadata`；`encrypted` 为 getter；`title`/`author` 由快照填充 | 改用 `security:`；用 `metadata.*.state` 区分空串/缺失 |
| D6 | 打印/用途语义 | 默认单一路径 | 默认 `purpose = legacy`；打印完整性诊断仅在显式 `RasterPurpose.print` 产生；权限/用途/诊断独立 | 打印前查 `printPermission`，显式传 `purpose: RasterPurpose.print`，读诊断 |
| D7 | 旧库回退 | — | 缺 `ex`：区域/用途 `unsupported`；`allowTruncated` 仅 U02 报告入口；U07-only 取消回退 `cancellable` 且与 `allowTruncated` 互斥 | Dart 与动态库配套升级；按能力探测，不依赖静默降级 |
| D8 | 包版本 | `0.63.0` | `0.64.0`（SDK 同步 `0.64.0`） | 更新依赖约束与原生 tag |

非破坏/加性变更：`Raster` 构造参数与 getter、`RasterRequest` 新可选字段
（`maxPixels`/`allowTruncated`/`purpose`）、新枚举/类（`DocumentSecurity`、
`DocumentMetadata`、`MetadataField`、`PageLabels`、`ViewerPreferences`、
`RasterCoverage`、`RasterCompleteness`、`RasterGap`、`RasterPurpose`、
`RasterDiagnostics`、`RasterOperation`、`RasterCancelResult`、
`RasterOperationState`）、`PageInfo` 新可选字段、`DocumentInfo` 新字段。

## D1 可空内容标志

```dart
// 0.63（旧语义：pageInfo() 永远给出 true/false）
final page = await pdf.pageInfo(0);
if (page.hasText) { /* 可搜索 */ }

// 0.64：默认快速路径只读几何，内容字段为 null（未知），不会提取全文/渲染
final fast = await pdf.pageInfo(0);
final searchableUnknown = fast.hasText;          // null
final known = fast.hasTextKnown;                 // false

// 需要内容事实时显式开启（调用 qwv_page_content_flags，仍不提取全文/整页渲染）
final page = await pdf.pageInfo(0, detectContent: true);
final searchable = page.hasSearchableText == true; // 只有明确的 true 才算
final noText = page.hasText == false;              // 只有明确的 false 才算“无文字”
final conservative = page.hasText ?? false;        // 未知时按保守分支处理
if (page.hasTextKnown) { /* 已知（true/false） */ }
if ((page.contentUnknownReason & pageContentUnknownUnavailable) != 0) {
  // 旧库缺 qwv_page_content_flags，或调用失败：全部为 null，不得当作“无文字/无透明”
}
```

- 字段：`hasText`、`hasVisibleText`、`hasSearchableText`、`hasTransparency`
  均为 `bool?`；`contentUnknownReason` 为 `QW_PDF_VIEW_CONTENT_UNKNOWN_*` 位
  （见 `view/README.md` 的 U09 节）；`pageContentUnknownUnavailable = 1 << 31`
  表示旧库或调用失败。
- 语义：`null` 是未知，不是 `false`，也不是 `true`。旧 `pageInfo()` 硬编码
  `hasText: true` 的行为已移除；升级后若仍写 `if (page.hasText)`，Dart 会在
  空安全下报错，请按上例迁移。
- 快速路径保证：`pageInfo(page)` 不扫描内容；`rasterize()` 也不触发内容检测；
  重复调用 `pageInfo(page, detectContent: true)` 会命中已检测缓存。

## D2 可空加密事实与 D5 `DocumentInfo`

```dart
// 0.63
final info = await pdf.open(path, password: pw);
if (info.encrypted) { /* 加密 */ }
const DocumentInfo(path: p, pageCount: n, encrypted: true);

// 0.64
final info = await pdf.open(path, password: pw);
final encrypted = info.encrypted; // true / false / null（旧库未知）
switch (info.security.printPermission) {
  case DocumentPrintPermission.allowed:
    // 正常打印
    break;
  case DocumentPrintPermission.reducedQuality:
    // 只能走 <=150 dpi 低质量路径，且不得输出原文档/全分辨率位图；
    // 无法执行时按 denied 处理
    break;
  case DocumentPrintPermission.denied:
  case DocumentPrintPermission.unknown:
    // 不打印；unknown 不是允许
    break;
}
const DocumentInfo(
  path: p,
  pageCount: n,
  security: DocumentSecurity(encryption: DocumentEncryption.encrypted),
);
if (info.metadata.title.state == MetadataState.present) {
  // info.title 为 UTF-8 字符串；空串（empty）与缺失（absent）由 state 区分
}
```

- `info.encrypted` 为 `true`（加密，解锁后仍为 `true`）、`false`（未加密）或
  `null`（旧库无 `qwv_security_info`）。`null` 表示未知，**不是未加密**。
- `info.security.encryption`/`lockState`/`printPermission`/`session` 始终可读；
  旧库上除 `lockState`（来自 `qwv_lock_state`）外均为 `unknown`。
- 旧字段 `title`/`author` 仍为可空字符串：缺失/不可读为 `null`，空串为 `''`；
  更细的状态用 `info.metadata.*.state`（`MetadataState`）。

## D3 区域请求语义

```dart
// 整页：x/y/width/height 全 0
const full = RasterRequest(page: 0, scale: 1, outWidth: 0, outHeight: 0);
assert(full.isFullPage && !full.hasRegion);

// 区域：显示空间（旋转裁剪后左上原点、y 向下、显示点），宽高都 > 0
const region = RasterRequest(
  page: 0, scale: 1, outWidth: 0, outHeight: 0,
  x: 0, y: 0, width: 200, height: 120,
);
assert(!region.isFullPage && region.hasRegion);

// 以下在 0.64 抛 EngineException(EngineErrorCode.argument)，不会静默当整页：
//   RasterRequest(page: 0, scale: 1, outWidth: 0, outHeight: 0, width: 10)             // 单边
//   RasterRequest(page: 0, scale: 1, outWidth: 0, outHeight: 0, width: -1, height: 10) // 负值
//   RasterRequest(page: 0, scale: 1, outWidth: 0, outHeight: 0, x: 5)                  // 整页带非零原点
```

- `isFullPage` 仅当 `width == 0 && height == 0`；`hasRegion` 仅当宽高同时为正。
- 输出尺寸：`outWidth`/`outHeight` 都 > 0 时按 `min(outW/区域宽, outH/区域高)`
  等比适配，只给一边按该边，都不给才用 `scale`；输出为
  `ceil(可见宽×scale) × ceil(可见高×scale)` 且不超过请求框。完全越界或零面积
  抛 `argument`。
- 区域坐标与 `PageInfo.width/height` 同为显示点（已含 `/UserUnit` 与旋转）；
  `/UserUnit` 只乘一次，不要再乘。

## D4 自定义 `DocumentSource`

0.64 的抽象接口：

```dart
abstract class DocumentSource {
  Future<DocumentInfo> open(String path, {String? password});
  Future<PageInfo> pageInfo(int page, {bool detectContent = false}); // 新可选参数
  Future<ViewerPreferences?> viewerPreferences();                    // 新抽象方法
  Future<PageLabels?> pageLabels();                                  // 新抽象方法
  Future<Raster> rasterize(RasterRequest request, {RasterOperation? operation}); // 新可选参数
  Future<List<OutlineEntry>> outline();
  Future<PageText> pageText(int page);
  Future<void> close();
  bool get isOpen;
}
```

自定义实现必须实现 `viewerPreferences()`/`pageLabels()` 并同步可选参数，否则
编译失败；仅调用 `DocumentSource` 的代码源码兼容。完整可编译实现见
[`example/migration_064.dart`](example/migration_064.dart) 的
`MigrationDocumentSource`。旧库上两个新方法返回 `null`（未知），不要用默认值
冒充；`pageInfo(page, detectContent: true)` 在旧库上返回全 `null` 并带
`pageContentUnknownUnavailable`。

## D6 显式打印：权限、用途、诊断三者独立

打印前按以下顺序处理，缺一不可（可封装成消费侧单一判断函数）：

1. **权限**：读 `info.security.printPermission`。
   - `allowed`：可打印。
   - `reducedQuality`：只能走 ≤150 dpi 的低质量路径，且不得输出原文档或
     全分辨率位图；消费端无法执行时按 `denied` 处理。
   - `denied` / `unknown`：不打印（`unknown` 不是允许）。
2. **用途**：打印调用显式传 `purpose: RasterPurpose.print`，才会走 U03 用途
   感知路径（注释 `/F`、`/AS`、可选内容 `/Usage` 按打印语义评估），并产生
   缺失外观诊断。默认 `RasterPurpose.legacy` 保持历史阅读绘制，不产生 U03
   缺失外观诊断。成功 PRINT 渲染**不代表**获得打印授权。
3. **诊断**：读取 `raster.diagnostics` / `raster.completeness`：
   - `opsSkipped > 0`（未知操作、编码图像解码失败，或没有可用字体程序/字形表
     的 TEXT op，如未内嵌字体）、`truncated == true`、`missingAppearances > 0`
     或 `missingWidgets > 0` → `incomplete`；
   - 仅 `needsAppearances == true` → 至多 `unknown`；
   - `complete` 只表示本报告覆盖的光栅阶段没有已知缺失，**不代表 PDF 全部
     特性均受支持**，也不排除渲染层之前的省略、已有字形中个别缺失的 glyph id
     或被裁剪/透明覆盖的内容；`opsSkipped > 0` 是发现漏绘的必要信号，不能单独
     证明输出完整。
   - `opsSkipped == 0` 不能单独证明完整。

```dart
final permission = info.security.printPermission;
if (permission == DocumentPrintPermission.denied ||
    permission == DocumentPrintPermission.unknown) {
  return; // 不打印
}
final scale = permission == DocumentPrintPermission.reducedQuality
    ? 150.0 / 72.0  // <=150 dpi；消费端还必须禁止导出原文档/全分辨率位图
    : 1.0;
final raster = await pdf.rasterize(
  RasterRequest(
    page: 0, scale: scale, outWidth: 0, outHeight: 0,
    purpose: RasterPurpose.print,
  ),
);
final d = raster.diagnostics;
final complete = raster.completeness == RasterCompleteness.complete;
// 打印就绪 = 权限允许 && 用途诊断完整 && 无跳过/截断/缺失外观
```

- 用途枚举在 Dart 层是 `RasterPurpose`，其数值映射由绑定内部处理；C 层
  `qwv_raster_page_for_purpose()` 的 purpose 是 `0=VIEW/1=PRINT`，而统一
  `qwv_raster_page_ex()`/`QwvRasterRequest.purpose` 是
  `0=legacy/1=VIEW/2=PRINT`，**两套数值不可互换**；新 C 调用端只用 `ex` 或
  `QWV_RASTER_REQUEST_*` 常量。Dart 调用方不要直接传数字。
- 示例见 [`example/migration_064.dart`](example/migration_064.dart)：`allowed`
  直接打印；`reducedQuality` 默认拒绝，`--allow-reduced` 时按 150 dpi 演示；
  `denied`/`unknown` 拒绝。

## D7 旧库回退矩阵

Dart 在运行期按导出符号探测能力（`QuirewiseBindings.tryLoad()`；变量
`bindings` 的能力 getter 可在诊断/日志中使用）。缺符号时保持 `null`/`unknown`
或抛 `EngineException(unsupported)`，**不**把未知转成 `false`/`allowed`，**不**
把整页充当区域，**不**把 legacy 输出冒充 `VIEW`/`PRINT`。

| 旧库能力 | `pageInfo` 内容字段 | security/metadata/几何/页码/偏好 | 区域 | 非 legacy 用途 | `allowTruncated` | 取消（`operation`） |
|---|---|---|---|---|---|---|
| 发行基线（无 ex / report / cancel 等，如 `native-v0.2.5`） | `null` + `pageContentUnknownUnavailable` | `null`/`unknown`（`encrypted == null`） | `unsupported` | `unsupported` | `unsupported` | `RasterOperation.begin()`/`rasterize(operation:)` 抛 `unsupported` |
| 仅 U02 报告入口 | 同上 | 同上 | `unsupported` | `unsupported` | 可用（走 `qwv_raster_page_report`） | `unsupported` |
| 仅 U07 取消符号（无统一 `ex`） | 同上 | 同上 | `unsupported` | `unsupported` | 与 `operation` 同时使用时 `unsupported`（回退入口不输出 `truncated`，不会报成 `truncated=false`） | 整页/legacy 回退 `qwv_raster_page_cancellable` |
| 统一库（0.64 配套，含 `ex`+80B report） | 三态 | 实际值/未知原因 | 支持 | 支持 | 支持（预算不足且不允许时报 `limit`） | 支持（`operation_id`） |

- `allowTruncated: true` 在无报告入口的旧库上抛 `unsupported`；预算不足且
  `allowTruncated: false` 时抛 `EngineException(limit)`；`allowTruncated: true`
  时返回保留顶部行的部分位图并置 `truncated == true`。
- 旧库整页、legacy 取消回退（U07-only）不输出 `truncated`；`allowTruncated=true`
  与之互斥并抛 `unsupported`，不会把可能截断的结果报成 `truncated=false`。
- `Raster.completeness`：统一库按 `coverage` 计算；旧库 `coverage` 为 legacy
  （无截断/完整计数声明），干净页为 `unknown`，损坏图片为 `incomplete`。
- 升级建议：Dart 与动态库按同一发行配套；若必须配旧库，按上表处理
  `unsupported` 与 `unknown`，并在 UI 中显式提示能力缺失。

## `/UserUnit` 与旧 C 入口（C 调用方注意）

Dart 的几何/区域/`PageInfo` 自 0.64 前即按显示尺寸（旋转后 CropBox ×
`/UserUnit` 一次）工作；但 C 层旧入口 `qw_pdf_raster_page()` 与
`qwv_raster_page()` 在 0.64 中**改为按显示尺寸计算光栅范围**：`/UserUnit != 1`
的页面输出尺寸会变化（例如 `/UserUnit 2`、100×50 用户空间页面，scale=1 时由
旧的 100×50 变为 200×100，像素数相应增加），`/UserUnit == 1` 的页面像素不变。
这是 U04 的尺寸计算修复，但旧 C 调用方可观察到输出宽高变化：

- 若 C 消费端缓存/布局依赖旧输出尺寸，请按显示尺寸更新预期或自行换算；
- Dart 绑定不受此变化影响（一直按显示尺寸）；
- 维护者需确认是否接受该行为变化（见 `CHANGELOG.md` 的“可见行为变化”条）。

## U07-only 取消回退与 `allowTruncated` 互斥（Dart 与 C）

仅有 U07 取消符号、没有统一 `ex` 的库：整页 legacy 取消请求回退到
`qwv_raster_page_cancellable`。该 ABI 2 入口没有 `truncated` 输出，因此
`rasterize(request, operation: op)` 且 `request.allowTruncated == true` 会抛
`unsupported`；区域、非 legacy 用途同样 `unsupported`。详见
[`RASTER_DIAGNOSTICS.md`](RASTER_DIAGNOSTICS.md) 的“动态库能力探测与旧库回退”。

## 已知限制（0.64 未变）

- **无 `unlock()`**：Dart 只有 `open(password:)`；同句柄解锁/刷新 metadata/security
  需 `close()` 后重开。若文件在打开后被替换，重开会读到新文件，不满足 U05 的
  快照一致性；需要同句柄流程时请排期后续 API。
- **`REDUCED_QUALITY` 执行责任在消费端**：SDK 只暴露权限枚举；≤150 dpi 与
  “不得输出原文档/全分辨率位图”由消费端保证。
- **无打印就绪聚合 helper**：需消费端组合权限 + `purpose: print` + 诊断
  + `printPermission`（建议封装单一函数并加测试）。
- **`complete` 不是“PDF 全特性支持”**：仅覆盖本报告声明的光栅计数阶段。

## 迁移检查清单

- [ ] 搜索 `hasText`/`hasTransparency` 读取处，改为 `== true`/`?? false`/
      `has*Known`；需要内容事实的路径加 `detectContent: true` 并处理 `null`。
- [ ] 搜索 `.encrypted` 与 `DocumentInfo(... encrypted: ...)`，改读
      `security.encryption`/`printPermission`，构造改 `security:`；`null` 按未知。
- [ ] 检查 `RasterRequest`：整页全 0；区域宽高均 > 0；不再依赖单边 0。
- [ ] 自定义 `DocumentSource`/Mock：补 `viewerPreferences()`/`pageLabels()` 与
      新可选参数签名。
- [ ] 打印调用：先查 `printPermission`；显式 `purpose: RasterPurpose.print`；
      读诊断；`reducedQuality`/`unknown` 按上文处理。
- [ ] 旧库场景：确认 `unsupported`/`unknown` 的处理；升级动态库到配套 tag。
- [ ] C 调用方：检查 `/UserUnit != 1` 页在旧入口上的输出尺寸预期。

## 本地验证（候选）

在 `bindings/dart` 下（`QUIREWISE_DLL` 指向已构建的动态库，
`QUIREWISE_TEST_PDF` 指向测试 PDF）：

```sh
dart pub get
dart format --output=none --set-exit-if-changed lib test example
dart analyze
dart test -r expanded
dart run example/migration_064.dart "$QUIREWISE_TEST_PDF"
```

旧库验证：把 `QUIREWISE_DLL` 换为旧 ABI 2 动态库，设置
`QUIREWISE_EXPECT_LEGACY=1` 后跑 `dart test`（新能力用例按设计 skip），并运行
`dart run example/migration_064.dart "$QUIREWISE_TEST_PDF"` 检查回退分支。

`permissions-print-reduced.pdf`（密码 `user`）可配合
`--password user --allow-reduced` 演示 `REDUCED_QUALITY` 分支：

```sh
dart run example/migration_064.dart test/fixtures/permissions-print-reduced.pdf \
  --password user --allow-reduced
```

示例对关键不变量做断言并以非零退出码报告失败；它同时是 0.64 迁移的编译期
（自定义 `DocumentSource`、`DocumentInfo(security:)`）与运行期（三态/区域/
打印/取消/旧库回退）检查。
