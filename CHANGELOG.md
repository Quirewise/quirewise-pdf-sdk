# Changelog

## 0.65.0 - 2026-12-17

### 破坏性变更：共享库 C ABI 3（qwv）

- `QWV_ABI_VERSION` 2 → **3**；`qwv_abi_version()` 返回 3，新增
  `qwv_version_string()`、`qwv_abi_check()`、`qwv_status_name()` 与统一
  `qwv_capabilities()`。版本识别入口独立于所有结构，调用方必须在读取/填写
  任何结构前先检查 ABI 版本；返回 2 的旧库必须被明确拒绝，不探测符号、不
  自动降级。完整约定见 `docs/ABI-3.md` 与 `docs/MIGRATION-ABI-3.md`。
- 所有带布局门的结构以 `struct_size`、`abi_version`、`reserved` 开头；库在
  读取或写入任何其它字段前校验。旧 ABI 2 结构返回
  `QWV_STATUS_ERR_STRUCT_SIZE`（-16）或 `QWV_STATUS_ERR_ABI_MISMATCH`（-15）。
- **删除的 ABI 2 入口**：`qwv_open_file` / `qwv_open_file_with_repair`
  （→ `qwv_open_document` + `QwvOpenOptions`）；`qwv_page_info` /
  `qwv_page_info_ex`（→ `qwv_page_geometry`）；`qwv_page_text` /
  `qwv_page_text_free` / `QwvTextRun`（→ 文本快照）；`qwv_raster_page`、
  `qwv_raster_page_for_purpose`、`qwv_raster_page_ex`、`qwv_raster_page_report`、
  `qwv_raster_page_cancellable`、`qwv_raster_purpose_mask`、
  `qwv_raster_abi_version`、`qwv_raster_diagnostic_coverage`、`qwv_free_pixels`、
  `qwv_raster_report_free`、`qwv_cancel_capabilities`（→ 统一 `qwv_raster` /
  `qwv_capabilities` / `qwv_raster_free`）。无兼容层。
- **文档级字体配置**：`QwvFontOptions` + `qwv_set_font_options()` /
  `qwv_font_options()` / `qwv_refresh_fonts()`；默认离线确定性（系统目录
  关闭），显式用户/系统目录、确定性模式与两文档句柄隔离；`qwv_font_diagnostics`
  返回字体来源/替换/缺字诊断（稳定 `pdf/font/*`、`pdf/select/*` token）。
- **文本快照与交互**：`qwv_text_snapshot_open/close/info`、行/簇/图像/诊断、
  UTF-8↔UTF-16 转换、搜索、命中、逻辑/规范化/点选、选择复制、user/display/
  device 映射；支持阅读顺序模式（多栏、竖排、RTL、结构树、表格/公式）。
- **页分析**：`qwv_page_analysis` 暴露页类、隐藏文字/OCR/扫描、重复层、结构
  与可见性字节统计；`qwv_text_*` 快照提供隐藏/扫描/图像标志。
- **权限与取消**：PRINT 光栅要求有效打印权限为 ALLOWED 或
  REDUCED_QUALITY；DENIED/UNKNOWN 以 `ERR_SECURITY` 失败关闭。预取消仍优先
  于权限/预算/页工作；取消不使句柄失效。统一 `qwv_raster` 支持区域、预算、
  截断与 operation_id。
- **ABI/版本**：view ABI 33 → **34**（字体策略、字体诊断、页分析）；
  `pdf_font_render` bridge ABI 1 → **2**（`QwPdfFontRenderOptions`、
  `qw_pdf_font_renderer_create_ex`、诊断快照）；PDF 包 0.17.0 → **0.18.0**。
- **导出**：Windows `native/quirewise_view.def` 与 Linux
  `native/quirewise_view.map` 只导出 `qwv_*` 公共符号；符号清单由
  `native/tools/verify_abi.py` 与头文件比对。
- **共享组件导出控制**：`QUIREWISE_BUILD_SHARED=ON` 的 PDF 库与
  view/render/raster 共享库改用由公开头派生的导出清单（Windows `.def`、
  Linux version script）：PDF 142、view 153、render 5、raster 8 个公共符号；
  内部 `t13_*`、`qwpl_*` 等前缀不再自动导出。
- **修复（跨平台）**：文本搜索规范化的范围表计数曾把元素数当区间数，导致
  Linux 上越界读取并误判可忽略/空白字符；改为区间数后 Windows 与 Linux 的
  源文本、规范化文本、搜索与选择结果一致，文本交互与阅读顺序回归保持通过。
- **Dart 绑定（0.65.0，破坏性）**：`quirewise_pdf` 按 ABI 3 重做 FFI 与公开 API
  （同步值对象模型、86 个符号急切绑定、23 个结构尺寸门、UTF-8/UTF-16 簇区间
  换算、文本快照/选择/搜索/命中/映射、阅读顺序、字体策略与诊断、统一光栅、
  取消与页分析）；ABI 2 的 `DocumentSource`、旧符号探测与旧库自动降级路径删除，
  遇到 ABI 2 库在 `qwv_abi_version()` 处明确拒绝；新增独立阅读器示例
  `examples/dart_reader/`（报告真实库路径/SHA-256，0°/90° 标注图与验收测试）。
  迁移步骤见 `bindings/dart/MIGRATION-0.65.md`；CI 的 Dart 步骤改为真库测试与
  ABI 2 错库拒绝；旧版 0.64 迁移文档与示例随旧 API 一并移除。

### 阅读顺序快照模式（新增，默认行为不变）

- `pdf_view_semantic.h` 新增快照创建标志
  `QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER`（位 2；位 1 仍为未知标志被
  拒绝）。使用该标志创建快照时，视图读取 PDF 阅读顺序模块，按逻辑阅读顺序
  重建行视图、逻辑源文本、规范化文本、命中光标、选择、复制与搜索：多栏页按
  栏/带顺序、带有效结构树时按结构顺序、竖排按右起列序、RTL 按逻辑顺序；
  表格单元格与竖排列成为独立行；仅几何公式行不贡献字符也不贡献换行。默认
  快照（标志 0 或仅跳字形图标志）仍保持原有视觉行顺序与全部既有语义。
- 新增查询 `qw_pdf_view_text_reading_order_mode()` 与
  `qw_pdf_view_text_reading_order_flags()`（返回阅读顺序页标志：结构已核验/
  冲突、栏、跨栏元素、表格/公式、歧义、跨页续段、重排等）；非阅读顺序模式
  下分别为 0/0。
- `qw_pdf_view_text_cluster_line()`、`qw_pdf_view_text_line_cluster()` 与
  `QwPdfViewTextHit.line` 在阅读顺序模式下指向阅读顺序行视图，默认模式不变。
- 新增测试 `quirewise_pdf_view_reading_order_test`：覆盖跨栏、竖排、RTL、
  结构树、标签冲突、公式/表格、跨页续段、歧义栏与默认模式回归。快照 ABI
  版本与交互 ABI 版本保持 1（新增标志与两个查询为向后兼容扩展）。

### 文本布局集成（新增能力）

本段把统一文本布局接入显示列表与光栅器，并接入通用设备采样。

- **公开 ABI**：render 22 → 23、显示列表 21 → 22、raster 3 → 4，均为加性
  追加（旧字段偏移、旧 op 编号与旧 `qwv_*` 符号不变）；view ABI 33 不变，
  新增 `quirewise/pdf_view/pdf_view_layout.h`（`qw_pdf_view_page_layout`、
  `_free`、`_snapshot`、`_glyph`）。
- **显示列表**：`QwPdfDisplayList` 追加 `layout`、`layout_glyphs`、
  `layout_glyph_count`；`QwPdfRenderTextEntry` 追加
  `layout_glyph_offset/count/flags/reserved`；新增
  `QwPdfRenderLayoutGlyph`（布局字形矩阵、簇、源字节区间、可见性、
  `advance_1000`）。TEXT op 按布局发射并带
  `QW_PDF_RENDER_TEXT_FLAG_LAYOUT`；布局文本不再填充旧字体/字形表，
  `font_index == UINT32_MAX`，`glyph_count` 为布局字形数。旧 Type 3 与
  注释外观文本仍走旧路径。
- **页面变换**：页面 `/Rotate`、`/UserUnit` 与字形/Form 矩阵按
  `page_ctm ∘ glyph_matrix` 复合；Form/XObject 作用域按名称匹配布局 scope。
- **竖排回退**：页面布局先构建基础布局；竖排、多源或非一一映射的基础布局
  不进入复杂文本细化，细化层报告不支持或给出被拒绝的结果时，返回基础快照
  （`writing_mode`/`direction`/`quad`/位置保持原值，无部分细化结果，错误保持
  清零），并在 `report` 追加稳定警告
  `pdf/layout_extract/complex_fallback`。水平页保持原细化行为。
- **字体回退**：标准 14 等无内嵌字体经内置确定性回退绘出；光栅诊断新增
  `text_clusters_*`、`text_glyphs_*`、`text_missing_*` 与
  `QW_PDF_RASTER_DIAG_FLAG_TEXT_LAYOUT`，区分替代成功、缺字、不可映射、
  不可见、真空白、语义簇与未知可见性。
- **分带入口**：`QwPdfRasterOptions` 追加 `has_device_rect` +
  `device_{x0,y0,x1,y1}`；设备对齐分带在旋转与小数缩放下与整页渲染对应
  裁剪逐字节一致（路径、文字、图像与蒙版统一扣除设备分带原点）。旧
  `has_viewport` 仍保留 `ceil()` 契约（不改变旧行为）。
- **通用采样**：raster 新增内部通用设备采样入口 `pdf_sample.{h,c}`，锁定
  目标像素中心 `(x+0.5, y+0.5)`、源像素 `[i,i+1)` 且行 0 为顶行、直通
  Alpha 在预乘空间过滤。通用 RGB/RGBA/灰度图像走 AREA + 透明外部；蒙版、
  CMYK、二值及解码数组保留既有采样路径。BILINEAR 仅为显式模式，不替换
  通用路径。
- **测试**：新增坐标变换（含分带用例）、文本布局/诊断、通用采样与图像分带
  回归测试；更新 font/type1 测试为布局语义与诊断断言；render 显示列表
  golden 仅版本号与布局文本行变化。

### 字形缓存、生命周期与扫描性能（新增能力，默认行为不变）

- **文档隔离的字形缓存**：`pdf_glyph_cache` 以文档 token 为键区分字形缓存，
  完整键含字体身份、GID、变换/亚像素相位与字体策略；轮廓与蒙版分别缓存并
  统计重复解析与命中；缓存有预算上限，预算淘汰不影响像素结果。缓存状态
  不跨文档、不跨重新打开（reopen）复用。
- **线程与释放**：线程退出时通过 Windows FLS / POSIX pthread key 释放
  TLS 字形缓存；`qwv` 的 close/unlock/字体选项变更/刷新字体会立即释放
  对应缓存，避免关闭后悬挂或跨句柄泄漏。
- **密集扫描优化**：光栅扫描按路径排序合并，去除冗余状态切换；描边密集页
  的 4× 回退已消除，扫描结果与优化前逐字节一致（像素与文本 FNV 不变）。
- **测试**：新增 `qwv_lifecycle_test`（reopen、解锁、预算截断、取消、并发
  与线程退出），以及 `quirewise_pdf_raster_cache_test`、
  `quirewise_pdf_raster_lifecycle_test` 与 `raster_bench` 性能工具；
  SDK CTest 112 → 114，native 测试 4 → 5。

## 0.64.0 - 2026-12-16

本版本把 U01–U09、F 职责拆分/H 缺字诊断与 C 泄漏修复带入发行线，并包含
**Dart 源级破坏性变更**。
C ABI 保持（`qwv` ABI 2、view 33 / render 22 / raster 3），旧 `qwv_*` 符号签名
与调用约定不变；破坏性变更集中在 Dart 公开 API。0.64 的迁移文档与示例已在
0.65 中随旧 ABI 2 绑定一并移除；当前迁移步骤见 `bindings/dart/MIGRATION-0.65.md`。

### 破坏性变更与迁移（Dart，0.63 → 0.64）

- **D1 内容标志改为可空三态**：`PageInfo.hasText`、`PageInfo.hasTransparency`
  由 `bool` 改为 `bool?`；`pageInfo(page)` 默认快速路径不再检测内容（旧实现
  硬编码 `hasText: true`），内容字段保持 `null`（未知），只有
  `pageInfo(page, {detectContent: true})` 才调用 `qwv_page_content_flags`。
  新增 `hasVisibleText`、`hasSearchableText`、`contentUnknownReason` 与
  `has*Known`。迁移：用 `info.hasText == true`、`info.hasText ?? false` 或
  `info.hasTextKnown`；**`null` 表示未知，不得当成“无文字/无透明”**；对“可
  搜索/有透明”的断言请显式 `detectContent: true` 并处理 `null`；旧库缺符号
  时字段恒为 `null` 且 `contentUnknownReason` 含
  `pageContentUnknownUnavailable`。
- **D2 加密事实改为可空**：`DocumentInfo.encrypted` 由 `bool` 字段改为
  `bool?` getter（由 `security.encryption` 派生）；`DocumentInfo` 构造参数
  `encrypted` 移除，改用 `security:`。迁移：读 `info.security.printPermission`/
  `info.security.encryption` 或谨慎使用 `info.encrypted ?? false`；**`null` 是
  未知，不是未加密**；构造处改为 `DocumentInfo(..., security: ...)`；`lockState`
  仍可读。
- **D3 区域请求语义收紧**：`RasterRequest.isFullPage` 由
  `width <= 0 || height <= 0` 改为 `width == 0 && height == 0`（整页还要求
  `x == 0 && y == 0`）；新增 `hasRegion`（宽高同时为正）。单边为 0/负值、
  整页带非零原点、完全越界或零面积一律抛 `EngineException(argument)`，不再
  把单边请求静默当整页。迁移：整页请求把 `x/y/width/height` 全置 0；区域
  请求宽高都 > 0。
- **D4 `DocumentSource` 抽象接口扩展**：新增抽象方法 `viewerPreferences()`、
  `pageLabels()`；`pageInfo(int, {bool detectContent = false})` 与
  `rasterize(RasterRequest, {RasterOperation? operation})` 增加可选参数。
  迁移：自定义实现/Mock 必须实现两个新方法并同步签名，否则编译失败；仅作为
  调用方的代码源码兼容。旧库上两个新方法返回 `null`（未知），不要用默认值
  冒充。
- **D5 `DocumentInfo` 字段**：新增 `security`、`metadata`；`encrypted` 改为
  getter；`title`/`author` 语义不变（缺失/不可读为 `null`，空串为 `''`），值
  现在来自打开快照，空串与缺失可由 `metadata.*.state` 区分。
- **D6 打印需显式指定用途**：默认 `purpose = RasterPurpose.legacy` 保持历史
  阅读绘制。打印完整性诊断（`missingAppearances`/`missingWidgets`/
  `needsAppearances`/`completeness`）只有显式 `RasterPurpose.print` 才产生。
  权限（`security.printPermission`）、用途（`purpose`）与诊断三者独立：先查
  权限再渲染；`REDUCED_QUALITY` 只能走不超过 150 dpi 的低质量路径且不得输出
  原文档或全分辨率位图，消费者无法执行时按 `denied` 处理；`unknown` 不得
  打印；`complete` 只表示本报告覆盖的光栅阶段没有已知缺失，不代表 PDF 全部
  特性均受支持。
- **D7 旧库回退语义**：旧库缺统一 `qwv_raster_page_ex` 时区域/用途请求抛
  `unsupported`；`allowTruncated` 仅 U02 报告入口支持（发行基线抛
  `unsupported`）；仅有 U07 取消符号的库对整页 legacy 取消回退到
  `qwv_raster_page_cancellable`，该入口不输出 `truncated`，因此与
  `allowTruncated: true` 互斥并抛 `unsupported`；无取消符号时
  `RasterOperation.begin()`/`rasterize(operation:)` 抛 `unsupported`。安全
  权限、元数据、几何、页码、偏好与内容标志在旧库上保持 `null`/`unknown`，
  不得转成 `false`/`allowed`。迁移：Dart 与动态库按同一发行配套升级，不要
  跨版本混用后依赖静默降级。
- **D8 包版本**：Dart `quirewise_pdf` `0.63.0` → `0.64.0`，SDK 版本轴
  （`VERSION`/`version.cmake`）同步为 `0.64.0`。按预 1.0 语义化版本，源级
  破坏性变更递增 minor（0.64.0）；C ABI 未破坏，故不升 major。原生动态库需
  配套新的 `native-v*` 发布标签；旧标签仍可加载并走旧库回退。

### 新增与修复

- 安全与打印权限（U01）：新增 `qw_pdf_view_security_info()` 与 qwv
  `qwv_security_info()`，独立返回加密事实、解锁状态、会话身份（无/用户/
  所有者）与有效打印权限（未知/允许/仅受限质量/禁止）；Dart
  `DocumentInfo.security`、`DocumentSecurity` 与可空 `encrypted`。加密事实
  不因解锁改变，`UNKNOWN` 不得当允许；`/PrintScaling` 偏好与权限分离。
  SDK 锁将 `quirewise-pdf` 升到 `fd95777`（基于 U 兼容 `13cdb71` =
  `2a706b6` 治理拆分 + `a9c150e` 泄漏修复 + `8ec06ff` TeX 空格 + U01
  `a238c60` 权限/会话接口，并新增公共读契约 `quirewise/pdf/pdf_model.h`、
  由 `quirewise/pdf/pdf.h` 统一导出；U 兼容无 Type1 变体，发行锁不含 Type1
  字形映射）。
- 光栅诊断（U02）：`qw_pdf_raster_diagnostic_coverage()`、qwv
  `qwv_raster_page_report`/`qwv_raster_report_free`/`qwv_raster_diagnostic_coverage`
  与统一 80 字节 `QwvRasterReport`（九字段前缀 + U03 三字段）；`ops_skipped`
  覆盖未知操作、编码图像解码失败、没有可用字体程序/字形表的文本 op（未内嵌
  字体等；每个 TEXT op 计 1，H 缺字诊断）与文本/字体表越界（含软遮罩组）。Dart
  `Raster.{opsSkipped,truncated,completeness,isComplete,diagnostics}`、
  `RasterDiagnostics`（含 `missingAppearances`/`missingWidgets`/
  `needsAppearances`）、`RasterGap.missingAppearance`。
- 区域/预算/用途/取消统一入口（U03×U04×U07）：新增 `qwv_raster_page_ex`
  （`QwvRasterRequest` x64 80 字节：`purpose` 0=legacy/1=VIEW/2=PRINT、区域、
  预算、`operation_id`；`QwvRasterReport` 80 字节）与
  `qwv_raster_abi_version()=3`。同一调用返回跳过、截断、缺失外观与取消结果；
  预取消 `-12` 优先于锁定/预算；失败不分配像素。保持 ABI 2 与旧符号。
- 可见行为变化（U04 `/UserUnit` 修复）：旧入口 `qw_pdf_raster_page()` 与
  `qwv_raster_page()` 的光栅范围改按显示尺寸（有效 CropBox × `/UserUnit`，
  只乘一次）计算；`/UserUnit != 1` 的页面输出尺寸随之改变（例如
  `/UserUnit 2`、100×50 用户空间页面在 scale=1 时由旧的 100×50 变为
  200×100，像素数相应增加），`/UserUnit == 1` 的页面像素不变。这属于尺寸
  计算修复，但旧调用方可观察到输出宽高变化：需要保持旧尺寸的调用方应自行
  换算，或按显示尺寸更新缓存/布局预期。维护者需确认是否接受该行为变化
  （0.65 起另见 `bindings/dart/MIGRATION-0.65.md` 的 ABI 3 迁移说明）。
- Dart 区域与用途：`RasterRequest` 增加显示空间 `x/y/width/height`、
  `maxPixels`、`allowTruncated`、`purpose`（`RasterPurpose`）；输出框优先于
  `scale`；`rasterize(..., operation:)` 映射 `operation_id`。旧库缺统一
  `qwv_raster_page_ex` 时：区域/用途请求明确 `unsupported`；可截断请求仅
  U02 报告入口（`qwv_raster_page_report`）支持，发行基线（无报告入口）抛
  `unsupported`；取消在仅含 U07 取消符号的库回退到
  `qwv_raster_page_cancellable`（不输出 `truncated`，因此与
  `allowTruncated=true` 互斥并抛 `unsupported`），无取消符号时取消请求抛
  `unsupported`。不把整页充当局部，也不把 legacy 输出冒充指定用途。
- 文档元数据（U05）：`qw_pdf_view_metadata()` 从打开快照读取 `/Info`（标题、
  作者、主题、关键词、创建者、生成程序、创建/修改日期），每字段区分
  缺失/空/存在/损坏/锁定不可用；qwv `qwv_metadata_info`/`qwv_metadata_free`；
  Dart `DocumentMetadata`/`MetadataField` 与 `DocumentInfo.metadata`。旧库保持
  `unknown`。
- 取消与操作生命周期（U07）：view 取消令牌与 `qw_pdf_view_op_*` 操作表、
  `qw_pdf_raster_page_op`/`qw_pdf_render_page_op`、qwv
  `qwv_cancel_capabilities()`、`qwv_operation_open/cancel/state/release`、
  `qwv_raster_page_cancellable`，Dart `RasterOperation`/跨 isolate 取消。
  `qw_pdf_raster_thumbnail` 锁定错误由 `-1` 统一为 `-13` 并先清零输出。
- 原生消费者（U06）：MSVC 静态消费者可链接 `Quirewise::PdfRaster`
  （`/experimental:c11atomics` 等修正），新增 `raster/examples/native_consumer.c`
  与 `quirewise_native_consumer` 测试；SDK 锁将 `quirewise-core` 升到
  `06e90321`。
- 页面内容标志（U09）：`qw_pdf_view_page_content_flags()` 与
  `qwv_page_content_flags()` 三态报告文字、可见文字、可搜索文字、透明与未知
  原因位；Dart `PageInfo.hasText`/`hasTransparency` 改为 `bool?`，新增
  `hasVisibleText`/`hasSearchableText`/`contentUnknownReason` 与
  `pageInfo(page, {detectContent = false})`（默认快速路径保持未知）。
- 泄漏修复（C `a0a16b6` 移植）：`qw_pdf_view_image_from_stream` 错误路径与
  图像快照析构统一经 `qw_pdf_view_image_free` 释放 `/SMask` 副本与临时路径；
  新增 `quirewise_pdf_view_image_test` 与 `/SMask` 夹具，`/SMask` 样本在
  ASan/LSan 下零泄漏；新增 Type 1 几何测试（发行锁下走 gid 0 门控分支）与
  夹具。
- 新增屏幕/打印用途接口 `QwPdfPurpose` 与 view/render/raster 的 `*_for_purpose`
  入口：VIEW 按注释 `Hidden`/`NoView` 与 `/AS /Event /View`、`/Usage /View`
  过滤，PRINT 按 `Hidden`/`Print` 与 `/AS /Event /Print`、`/Usage /Print`
  过滤。新增 `qwv_raster_purpose_mask()` 与 `qwv_raster_page_for_purpose()`，
  保持 ABI 2 与全部旧 `qwv_*` 符号；除上述 `/UserUnit` 光栅尺寸修复外，
  旧入口的默认阅读行为与像素不变。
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
- 模块拆分与依赖治理（F/H 合流）：view/render/raster 按职责拆分为颜色、图像、
  字体、绘制、页面内容、导航、词法/文本/绘制、光栅路径/颜色/绘制/字形等单元，
  五个历史超限文件均降至 1500 行/96 KiB 以内（新拆单元最大 1304 行 /
  51,579 B；仓库内最大文件仍为既有的 `view/src/pdf_view_content.c` 1348 行 /
  50,862 B）；SDK 改由 `quirewise/pdf/pdf.h`（`pdf_model.h`）访问 PDF 对象模型，不再包含
  `quirewise/pdf/internal/pdf_internal.h`；`pdf_raster` 显式声明
  `Quirewise::Jbig2`。新增按行为拆出的 `quirewise_pdf_view_resources_test`、
  `quirewise_pdf_raster_layers_test` 与缺字诊断的
  `quirewise_pdf_raster_font_test`；既有测试、断言与断言样本全部保留。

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
