import 'dart:typed_data';

import 'document_metadata.dart';
import 'outline.dart';
import 'raster_operation.dart';

/// 引擎错误码。与 `QwvStatus` 一一对应，**顺序不可变**：
/// Dart 侧按整数映射，重排会静默错位。
enum EngineErrorCode {
  ok,
  argument,
  io,
  format,
  locked,
  wrongPassword,
  unsupported,
  limit,
  canceled,
  truncated,
  internal,
}

/// Independent document encryption fact.  Unknown is used when the loaded
/// native library predates the security query; it is not "not encrypted".
enum DocumentEncryption { unknown, none, encrypted }

/// Current unlock state of the handle.
enum DocumentLockState { unknown, unlocked, locked, wrongPassword }

/// Effective print permission of the current session.  Unknown must not be
/// treated as allowed.  ReducedQuality permits only a low-quality print path;
/// a consumer that cannot enforce that limit must refuse to print.
enum DocumentPrintPermission { unknown, allowed, reducedQuality, denied }

/// Who authenticated the current session.  None covers an unencrypted
/// document and a locked or wrong-password handle.
enum DocumentSession { unknown, none, user, owner }

/// Encryption facts and effective permissions of an opened document.
class DocumentSecurity {
  const DocumentSecurity({
    this.encryption = DocumentEncryption.unknown,
    this.lockState = DocumentLockState.unknown,
    this.printPermission = DocumentPrintPermission.unknown,
    this.session = DocumentSession.unknown,
  });

  final DocumentEncryption encryption;
  final DocumentLockState lockState;
  final DocumentPrintPermission printPermission;
  final DocumentSession session;

  @override
  String toString() =>
      'DocumentSecurity(encryption: ${encryption.name}, '
      'lockState: ${lockState.name}, '
      'printPermission: ${printPermission.name}, '
      'session: ${session.name})';
}

/// 引擎抛出的唯一异常类型。
class EngineException implements Exception {
  EngineException(this.code, this.message, {this.page});

  final EngineErrorCode code;
  final String message;
  final int? page;

  @override
  String toString() => 'EngineException(${code.name}): $message';
}

/// 单页几何。
///
/// 约定与 Quirewise 视图 ABI 一致：单位 pt，原点在裁剪后页面的左上角，
/// y 轴向下；[width]/[height] 是**已应用裁剪与旋转**后的显示尺寸。
class PageInfo {
  const PageInfo({
    required this.index,
    required this.width,
    required this.height,
    required this.rotation,
    this.hasText = false,
    this.hasTransparency = false,
  });

  final int index;
  final double width;
  final double height;

  /// 原始旋转角：0 / 90 / 180 / 270（不做归一化）。
  final int rotation;
  final bool hasText;
  final bool hasTransparency;

  double get aspectRatio => width / height;
}

/// 打开后即可拿到的文档级信息。
class DocumentInfo {
  const DocumentInfo({
    required this.path,
    required this.pageCount,
    this.title,
    this.author,
    this.security = const DocumentSecurity(),
    this.repairCount,
    this.metadata = const DocumentMetadata(),
  });

  final String path;
  final int pageCount;

  /// `/Title` decoded as UTF-8 from the opened snapshot. `null` when the field
  /// is missing or unreadable; `''` when it is present and empty. [metadata]
  /// distinguishes those cases.
  final String? title;

  /// `/Author` decoded as UTF-8 from the opened snapshot; see [title].
  final String? author;

  /// Independent encryption state, unlock state, print permission and session
  /// identity.  With an older native library the encryption fact and print
  /// permission stay unknown while the lock state is still reported.
  final DocumentSecurity security;

  /// True when the file has an /Encrypt dictionary, false when it does not,
  /// and null when the loaded native library cannot report the fact.
  bool? get encrypted => switch (security.encryption) {
    DocumentEncryption.encrypted => true,
    DocumentEncryption.none => false,
    DocumentEncryption.unknown => null,
  };

  /// 打开时实际执行的修复动作数。引擎未提供此信息时为 null。
  final int? repairCount;

  /// Full metadata snapshot taken when the document was opened. Kept as Dart
  /// values, so it remains readable after the document is closed.
  final DocumentMetadata metadata;
}

/// 本次位图结果能依赖的原生诊断范围。
class RasterCoverage {
  const RasterCoverage({
    required this.operations,
    required this.imageDecode,
    required this.truncation,
    required this.completeAccounting,
  });

  /// `Raster.opsSkipped` 统计未应用的显示列表操作。
  final bool operations;

  /// 编码图像解码失败计入 `Raster.opsSkipped`。
  final bool imageDecode;

  /// `Raster.truncated` 能报告像素预算截断。
  final bool truncation;

  /// 原生构建声明：显示列表中被它整体拒绝应用的操作都已计入
  /// `Raster.opsSkipped`。不包含逐字形轮廓提取失败、空字形（空格/.notdef）、
  /// 内存分配失败或 render 层在生成显示列表前的省略。
  final bool completeAccounting;

  bool get coversRasterAccounting =>
      operations && imageDecode && truncation && completeAccounting;

  /// 没有可依赖的诊断事实。
  static const none = RasterCoverage(
    operations: false,
    imageDecode: false,
    truncation: false,
    completeAccounting: false,
  );

  /// ABI 2 的 `qwv_raster_page`：只有跳过计数，没有截断或完整计数声明。
  static const legacy = RasterCoverage(
    operations: true,
    imageDecode: true,
    truncation: false,
    completeAccounting: false,
  );

  @override
  String toString() =>
      'RasterCoverage(operations: $operations, imageDecode: $imageDecode, '
      'truncation: $truncation, completeAccounting: $completeAccounting)';
}

/// 位图完整性的可知程度。
enum RasterCompleteness {
  /// 已声明的诊断范围内没有跳过或截断，且原生确认计数完整。
  ///
  /// 这不等于“PDF 的全部特性均受支持”：render 层省略、逐字形轮廓失败、
  /// 缺失外观（由用途诊断负责）等本计数未覆盖的内容不在此结论内。
  complete,

  /// 已明确知道有操作未应用或像素被预算截断。
  incomplete,

  /// 动态库或请求路径提供的诊断不足，不能判断是否完整。
  unknown,
}

/// 已知的缺失原因（当前原生接口只能区分到这一粒度）。
enum RasterGap {
  /// 一个或多个显示列表操作未应用：未知操作类型、编码图像解码失败，
  /// 或文本/字体表索引越界（含软遮罩组内）。
  skippedOperations,

  /// 像素预算裁掉了图像底部的行，剩余位图是部分结果。
  truncated,

  /// 请求的用途应绘制某些注释/表单控件，但缺少可用的 `/AP /N` 外观：
  /// 位图省略了这些内容（`missingAppearances`/`missingWidgets` > 0）。
  missingAppearance,
}

/// 输出用途。`legacy` 保持历史绘制行为；`view`/`print` 走用途感知入口
/// （注释 `/F`、`/AS` 与可选内容 `/Usage` 按用途评估）。
enum RasterPurpose { legacy, view, print }

/// 一次位图渲染的诊断。`opsSkipped == 0` 本身不能证明内容完整。
class RasterDiagnostics {
  const RasterDiagnostics({
    required this.opsSkipped,
    required this.truncated,
    required this.coverage,
    this.missingAppearances = 0,
    this.missingWidgets = 0,
    this.needsAppearances = false,
  });

  final int opsSkipped;
  final bool truncated;
  final RasterCoverage coverage;

  /// 应绘制但缺少可用外观的注释数（含表单控件）。
  final int missingAppearances;

  /// 上述缺失中属于 Widget 表单控件的数量。
  final int missingWidgets;

  /// 文档声明 `/NeedAppearances`；为 true 且没有确认缺失时完整性至多 unknown。
  final bool needsAppearances;

  /// 仅当原生声明完整计数且没有已知缺失时才是 [RasterCompleteness.complete]。
  /// 跳过、截断或缺失外观任一出现即 [RasterCompleteness.incomplete]；
  /// 仅 `needsAppearances` 时不得判 complete，至少 unknown。
  RasterCompleteness get completeness {
    if (opsSkipped > 0 || truncated) return RasterCompleteness.incomplete;
    if (missingAppearances > 0 || missingWidgets > 0) {
      return RasterCompleteness.incomplete;
    }
    if (needsAppearances) return RasterCompleteness.unknown;
    if (coverage.coversRasterAccounting) return RasterCompleteness.complete;
    return RasterCompleteness.unknown;
  }

  Set<RasterGap> get gaps => {
    if (opsSkipped > 0) RasterGap.skippedOperations,
    if (truncated) RasterGap.truncated,
    if (missingAppearances > 0 || missingWidgets > 0)
      RasterGap.missingAppearance,
  };
}

/// 位图请求：只出 RGBA8（小端），区域与缩放都由调用方决定。
///
/// **区域坐标**是显示空间：旋转裁剪后页面的**左上**原点、x 向右、y 向下，
/// 单位显示点（与 [PageInfo.width]/[PageInfo.height] 一致，已含 UserUnit）。
/// 区间为 `[x, x+width] × [y, y+height]`；`width` 与 `height` 同时 > 0 才是
/// 区域请求，二者都为 0 表示整页。越界部分被裁掉；完全不相交或零面积抛
/// [EngineErrorCode.argument]。输出尺寸按**裁剪后的可见区域**与缩放计算。
///
/// **缩放优先级**：`outWidth`/`outHeight` 都 > 0 时按 `min(outWidth/区域宽,
/// outHeight/区域高)` 等比适配；只给一个时按该边；都不给时才使用 [scale]。
/// 输出尺寸为 `ceil(区域宽 × scale) × ceil(区域高 × scale)`，且不超过请求框。
/// [scale] 在给出任一输出尺寸时被忽略。
class RasterRequest {
  const RasterRequest({
    required this.page,
    required this.scale,
    required this.outWidth,
    required this.outHeight,
    this.x = 0,
    this.y = 0,
    this.width = 0,
    this.height = 0,
    this.maxPixels,
    this.allowTruncated = false,
    this.purpose = RasterPurpose.legacy,
  });

  final int page;

  /// 1.0 = 72 dpi。
  final double scale;

  /// 显示空间取景区域（左上原点、y 向下、显示点）；宽高都为 0 表示整页。
  /// 负的 x/y 允许，表示从页面外开始的越界请求，会被裁剪到页面内。
  final double x;
  final double y;
  final double width;
  final double height;

  final int outWidth;
  final int outHeight;

  /// 可选的像素预算上限（设备像素）。null 时使用 SDK 默认预算。
  ///
  /// 超出且 [allowTruncated] 为 false 时抛
  /// `EngineException(EngineErrorCode.limit)`；为 true 时返回保留顶部行的
  /// 部分位图，[Raster.truncated] 为 true。预算按输出像素数严格限制，
  /// 不足一整行时仍报 limit，不会越过预算分配。
  final int? maxPixels;

  /// 是否允许像素预算截断顶部以下的行。默认 false，保持旧调用者的严格行为。
  ///
  /// 旧动态库没有可截断入口；区域请求或 `allowTruncated=true` 会抛
  /// [EngineErrorCode.unsupported]，不会静默返回整页。
  final bool allowTruncated;

  /// 输出用途；默认 `legacy` 保持历史阅读行为。`view`/`print` 需要同时
  /// 提供统一 `qwv_raster_page_ex` 与 80B 报告的动态库，旧库会抛
  /// [EngineErrorCode.unsupported]，不会用 legacy 输出冒充指定用途。
  final RasterPurpose purpose;

  /// 区域请求：宽高同时为正。
  bool get hasRegion => width > 0 && height > 0;

  /// 整页请求：宽高都为 0。单边为 0 或负值属于非法请求。
  bool get isFullPage => width == 0 && height == 0;

  int get byteLength => outWidth * outHeight * 4;
}

/// 一页位图。`rgba` 长度恒为 `width * height * 4`，行间无 padding。
class Raster {
  Raster({
    required this.width,
    required this.height,
    required this.rgba,
    int opsSkipped = 0,
    bool truncated = false,
    this.diagnostics,
  }) : assert(rgba.length == width * height * 4, 'RGBA 长度必须等于 w*h*4'),
       _opsSkipped = diagnostics?.opsSkipped ?? opsSkipped,
       _truncated = diagnostics?.truncated ?? truncated;

  final int width;
  final int height;
  final Uint8List rgba;
  final int _opsSkipped;
  final bool _truncated;

  /// 渲染器报告跳过的显示列表操作数。
  ///
  /// 包括未知操作类型与图像解码失败等。0 只表示本次诊断没有报告跳过，
  /// **不能**据此证明页面全部内容均受支持；需要完整性结论时读取
  /// [diagnostics]。
  int get opsSkipped => _opsSkipped;

  /// 像素预算是否裁掉了图像底部的行。
  bool get truncated => _truncated;

  /// 原生诊断；手工构造但未提供诊断时为 null，此时完整性视为未知。
  final RasterDiagnostics? diagnostics;

  /// 完整性结论，不会把 `opsSkipped == 0` 单独当作完整。
  RasterCompleteness get completeness {
    final native = diagnostics;
    if (native != null) return native.completeness;
    if (_opsSkipped > 0 || _truncated) return RasterCompleteness.incomplete;
    return RasterCompleteness.unknown;
  }

  bool get isComplete => completeness == RasterCompleteness.complete;

  int get byteLength => rgba.length;
}

/// 文档源：一个句柄 = 一个文档，**不是线程安全的**。
///
/// 实现方负责：句柄释放（幂等）、取消（可从其他 isolate 触发）、
/// 以及内存预算（超限抛 [EngineErrorCode.limit]，绝不 OOM）。
abstract class DocumentSource {
  Future<DocumentInfo> open(String path, {String? password});

  Future<PageInfo> pageInfo(int page);

  /// 渲染一页。传入 [operation] 时使用可协作取消的原生入口（U07）；任务
  /// 被取消时抛 `EngineException(EngineErrorCode.canceled)`，不返回部分位图。
  /// 旧动态库不支持可取消入口时抛 `EngineErrorCode.unsupported`，不会静默
  /// 退化为不可取消的渲染。不传 [operation] 时行为与旧调用完全一致。
  Future<Raster> rasterize(RasterRequest request, {RasterOperation? operation});

  /// 书签目录（深度优先，压平）。空文档或没有目录时返回空列表。
  Future<List<OutlineEntry>> outline();

  /// 一页的文本快照；用于搜索与文本选择。
  Future<PageText> pageText(int page);

  /// 幂等；未打开时调用应直接返回。
  Future<void> close();

  bool get isOpen;
}
