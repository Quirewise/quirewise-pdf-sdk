import 'dart:math' as math;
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

/// `PageInfo.contentUnknownReason` 位：与 C `QW_PDF_VIEW_CONTENT_UNKNOWN_*`
/// 一一对应（`qwv_page_content_flags` 的 `unknown_reason`）。
const int pageContentUnknownContentFilter = 1 << 0;
const int pageContentUnknownStreamDecode = 1 << 1;
const int pageContentUnknownFormDepth = 1 << 2;
const int pageContentUnknownFormCycle = 1 << 3;
const int pageContentUnknownOpLimit = 1 << 4;
const int pageContentUnknownResource = 1 << 5;
const int pageContentUnknownSyntax = 1 << 6;
const int pageContentUnknownPattern = 1 << 7;
const int pageContentUnknownAnnotation = 1 << 8;
const int pageContentUnknownVisibility = 1 << 9;
const int pageContentUnknownInlineImage = 1 << 10;

/// Dart 侧补充位：旧动态库没有 `qwv_page_content_flags`，或该调用失败。
/// 此时所有内容字段为 null（未检测），不得当作 false。
const int pageContentUnknownUnavailable = 1 << 31;

/// 单页几何与内容标志。
///
/// 约定与 Quirewise 视图 ABI 一致：单位 pt，原点在裁剪后页面的左上角，
/// y 轴向下；[width]/[height] 是**已应用裁剪与旋转**后的显示尺寸。
///
/// 原始边界与显示尺寸严格分开：
/// - [mediaBox] / [cropBox]：原始 PDF 用户空间矩形（左下原点、y 向上），
///   未旋转、未乘 UserUnit；
/// - [width] / [height]：显示点尺寸 = 旋转后 CropBox × [userUnit]，只乘一次；
/// - [rotation]：归一化后的 /Rotate（0/90/180/270），顺时针应用到显示；
/// - [index]：真实 0 基页序号；[label] 是逻辑页码标签，二者分开。
///
/// 旧版动态库（缺 `qwv_page_info_ex`）只通过旧 `qwv_page_info` 给出
/// [width]/[height]/[rotation]；[mediaBox]、[cropBox]、[hasCropBox]、
/// [userUnit]、[label] 为 null（未知），不得按默认值猜测。
///
/// 内容字段 [hasText]、[hasTransparency]、[hasVisibleText]、
/// [hasSearchableText] 为三态：`null` 表示未检测或无法可靠判断，
/// `true`/`false` 表示已检测到有/无。默认快速读取（`pageInfo(page)`）只读
/// 几何，内容字段保持 `null`；只有 `pageInfo(page, detectContent: true)`
/// 才调用原生 `qwv_page_content_flags` 填充它们。未知（`null`）不得当成
/// “无文字/无透明”或“可搜索”。
class PageInfo {
  const PageInfo({
    required this.index,
    required this.width,
    required this.height,
    required this.rotation,
    this.mediaBox,
    this.cropBox,
    this.hasCropBox,
    this.userUnit,
    this.label,
    this.hasText,
    this.hasTransparency,
    this.hasVisibleText,
    this.hasSearchableText,
    this.contentUnknownReason = 0,
  });

  final int index;
  final double width;
  final double height;

  /// 归一化后的 /Rotate：0 / 90 / 180 / 270；显示时顺时针应用到页面。
  final int rotation;

  /// 原始 /MediaBox（PDF 用户空间，未旋转、未乘 UserUnit，单位 pt）。
  /// 旧版动态库缺扩展几何时为 null。
  final PdfRect? mediaBox;

  /// 原始有效 CropBox；无 /CropBox 时等于 [mediaBox]。未旋转、未乘 UserUnit。
  /// 旧版动态库缺扩展几何时为 null。
  final PdfRect? cropBox;

  /// 页面是否有 /CropBox 并生效；旧版动态库为 null。
  final bool? hasCropBox;

  /// /UserUnit，默认 1.0；已经且只乘一次到 [width]/[height]。
  /// 旧版动态库为 null。
  final double? userUnit;

  /// 逻辑页码标签（如 `Cover 1`、`i`、`App-b`）。没有 /PageLabels 或位于首个
  /// 范围之前时使用 PDF 默认十进制 1 基编号。它与真实 0 基页序号 [index]
  /// 分开；旧版动态库为 null（未知）。
  final String? label;

  /// 页面是否存在文字层（页面内容、被调用的 Form/平铺图案、注释外观中的
  /// 文本显示操作符）。`null` = 未检测/未知。
  final bool? hasText;

  /// 页面是否使用透明：ExtGState 的 alpha<1、非 Normal 混合模式或 /SMask，
  /// 带 /SMask、/Mask、/SMaskInData 或 /ImageMask 的图片，被调用的透明组
  /// Form，或带掩码的内联图片。隐藏图层也计入（结构性判断）。
  /// `null` = 未检测/未知。
  final bool? hasTransparency;

  /// 是否存在可见文字：文本未被渲染模式 3/7、零 alpha、隐藏 OCG 隐藏，
  /// 且其近似包围盒与裁剪框/当前裁剪区域相交。对比度与覆盖不检测。
  /// `null` = 未检测/未知。
  final bool? hasVisibleText;

  /// 是否存在可搜索文字：页面内容流本身（与 `pageText()` 提取范围一致）
  /// 含文本显示操作符。不可见（Tr 3）或被裁剪的文字仍算可搜索；仅存在于
  /// Form XObject、平铺图案或注释外观中的文字不算。`null` = 未检测/未知。
  final bool? hasSearchableText;

  /// 未知原因位（[pageContentUnknownContentFilter] 等）。0 表示没有未知项；
  /// 即使个别字段已确定，未读区域的原因位仍会保留。
  final int contentUnknownReason;

  bool get hasTextKnown => hasText != null;
  bool get hasTransparencyKnown => hasTransparency != null;
  bool get hasVisibleTextKnown => hasVisibleText != null;
  bool get hasSearchableTextKnown => hasSearchableText != null;

  double get aspectRatio => width / height;

  /// 原始用户空间矩形 → 显示空间矩形（左上原点、y 向下、显示点）。
  ///
  /// /Rotate 与 /UserUnit 各应用一次，非零 CropBox 原点在这里被减去。
  /// 旧版动态库缺少原始几何（[cropBox] 或 [userUnit] 为 null）时抛
  /// [StateError]。
  PdfRect userRectToDisplay(PdfRect rect) {
    final crop = _requireRawGeometry();
    final uu = userUnit!;
    final a = _userPointToDisplay(rect.x0, rect.y0, crop, uu);
    final b = _userPointToDisplay(rect.x1, rect.y1, crop, uu);
    return PdfRect(
      math.min(a.$1, b.$1),
      math.min(a.$2, b.$2),
      math.max(a.$1, b.$1),
      math.max(a.$2, b.$2),
    );
  }

  /// 显示空间矩形 → 原始用户空间矩形（撤销旋转、裁剪原点与 UserUnit 一次）。
  ///
  /// 旧版动态库缺少原始几何时抛 [StateError]。
  PdfRect displayRectToUser(PdfRect rect) {
    final crop = _requireRawGeometry();
    final uu = userUnit!;
    final a = _displayPointToUser(rect.x0, rect.y0, crop, uu);
    final b = _displayPointToUser(rect.x1, rect.y1, crop, uu);
    return PdfRect(
      math.min(a.$1, b.$1),
      math.min(a.$2, b.$2),
      math.max(a.$1, b.$1),
      math.max(a.$2, b.$2),
    );
  }

  PdfRect _requireRawGeometry() {
    final crop = cropBox;
    if (crop == null || userUnit == null) {
      throw StateError('PageInfo 缺少原始几何（旧版动态库）：无法换算坐标');
    }
    return crop;
  }

  (double, double) _userPointToDisplay(
    double x,
    double y,
    PdfRect crop,
    double uu,
  ) {
    switch (rotation) {
      case 0:
        return ((x - crop.x0) * uu, (crop.y1 - y) * uu);
      case 90:
        return ((y - crop.y0) * uu, (x - crop.x0) * uu);
      case 180:
        return ((crop.x1 - x) * uu, (y - crop.y0) * uu);
      case 270:
        return ((crop.y1 - y) * uu, (crop.x1 - x) * uu);
      default:
        throw StateError('未知旋转角 $rotation（应为 0/90/180/270）');
    }
  }

  (double, double) _displayPointToUser(
    double x,
    double y,
    PdfRect crop,
    double uu,
  ) {
    final dx = x / uu;
    final dy = y / uu;
    switch (rotation) {
      case 0:
        return (crop.x0 + dx, crop.y1 - dy);
      case 90:
        return (crop.x0 + dy, crop.y0 + dx);
      case 180:
        return (crop.x1 - dx, crop.y0 + dy);
      case 270:
        return (crop.x1 - dy, crop.y1 - dx);
      default:
        throw StateError('未知旋转角 $rotation（应为 0/90/180/270）');
    }
  }
}

/// `/PageLabels` 编号样式；数值与 `QwPdfViewPageLabel.style` 一致。
enum PageLabelStyle {
  decimal(0),
  upperRoman(1),
  lowerRoman(2),
  upperAlpha(3),
  lowerAlpha(4);

  const PageLabelStyle(this.value);
  final int value;
}

/// 一个 `/PageLabels` 范围：真实页 `[startPage, nextStart)` 共用该编号规则。
class PageLabelRange {
  const PageLabelRange({
    required this.startPage,
    required this.style,
    required this.startNumber,
    required this.prefix,
  });

  /// 真实 0 基页序号（不是逻辑页码）。
  final int startPage;
  final PageLabelStyle style;
  final int startNumber;
  final String prefix;
}

/// 文档的逻辑页码规则；与真实页序号分开。
///
/// [ranges] 的 `startPage` 和 [PageInfo.index] 都是真实 0 基页序号；
/// [labelFor] 才返回界面使用的逻辑标签。没有 `/PageLabels`（或位于首个范围
/// 之前）时按 PDF 默认十进制 1 基编号（`1`、`2`…）。
class PageLabels {
  const PageLabels(this.ranges);

  final List<PageLabelRange> ranges;

  bool get isEmpty => ranges.isEmpty;

  /// 真实 0 基页序号 [pageIndex] 的逻辑标签。
  ///
  /// 取 `startPage <= pageIndex` 中 `startPage` 最大的范围；重复时后出现的
  /// 范围生效。首个范围之前或没有范围时返回默认十进制编号（1 基）。
  String labelFor(int pageIndex) {
    if (pageIndex < 0) {
      throw RangeError.value(pageIndex, 'pageIndex', '页序号不能为负');
    }
    PageLabelRange? best;
    for (final range in ranges) {
      if (range.startPage <= pageIndex &&
          (best == null || range.startPage >= best.startPage)) {
        best = range;
      }
    }
    if (best == null) return '${pageIndex + 1}';
    final number = best.startNumber + (pageIndex - best.startPage);
    return '${best.prefix}${_formatLabelNumber(best.style, number)}';
  }
}

String _formatLabelNumber(PageLabelStyle style, int number) {
  if (number <= 0) return '$number';
  switch (style) {
    case PageLabelStyle.decimal:
      return '$number';
    case PageLabelStyle.upperRoman:
      return _roman(number, upper: true);
    case PageLabelStyle.lowerRoman:
      return _roman(number, upper: false);
    case PageLabelStyle.upperAlpha:
      return _alpha(number, upper: true);
    case PageLabelStyle.lowerAlpha:
      return _alpha(number, upper: false);
  }
}

String _roman(int number, {required bool upper}) {
  if (number > 3999) return '$number';
  const table = <(int, String)>[
    (1000, 'M'),
    (900, 'CM'),
    (500, 'D'),
    (400, 'CD'),
    (100, 'C'),
    (90, 'XC'),
    (50, 'L'),
    (40, 'XL'),
    (10, 'X'),
    (9, 'IX'),
    (5, 'V'),
    (4, 'IV'),
    (1, 'I'),
  ];
  final out = StringBuffer();
  var rest = number;
  for (final (value, token) in table) {
    while (rest >= value) {
      out.write(token);
      rest -= value;
    }
  }
  final text = out.toString();
  return upper ? text : text.toLowerCase();
}

String _alpha(int number, {required bool upper}) {
  final codePoints = <int>[];
  var rest = number;
  while (rest > 0) {
    rest -= 1;
    codePoints.add((upper ? 0x41 : 0x61) + rest % 26);
    rest ~/= 26;
  }
  return String.fromCharCodes(codePoints.reversed);
}

/// Catalog `/ViewerPreferences` 子集。
///
/// 这是查看器偏好，不是打印授权：有效打印权限来自
/// `DocumentSecurity.printPermission`，二者互不推导、互不覆盖。
class ViewerPreferences {
  const ViewerPreferences({
    this.hideToolbar = false,
    this.hideMenubar = false,
    this.hideWindowUi = false,
    this.fitWindow = false,
    this.displayDocTitle = false,
    this.direction = 0,
    this.printScalingNone = false,
  });

  final bool hideToolbar;
  final bool hideMenubar;
  final bool hideWindowUi;
  final bool fitWindow;
  final bool displayDocTitle;

  /// 0 = L2R，1 = R2L。
  final int direction;

  /// 文档是否要求打印不缩放（`/PrintScaling /None`）。
  ///
  /// false 表示未要求 None（键缺失或为其它值，按查看器默认处理），是有来源的
  /// 已知值而非未知；旧版动态库整体返回 null。
  final bool printScalingNone;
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
  /// `Raster.opsSkipped`，包括没有可用字体程序/字形表的文本 op（未内嵌字体等）。
  /// 不包含逐字形轮廓提取失败、空字形（空格/.notdef）、内存分配失败或 render
  /// 层在生成显示列表前的省略。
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
  /// 没有可用字体程序/字形表的文本 op（未内嵌字体等），或文本/字体表索引越界/
  /// 片元越界（含软遮罩组内）。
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

  /// 读取单页信息。默认 `detectContent: false` 走快速几何路径，内容字段
  /// 保持 `null`；`detectContent: true` 才执行内容标志扫描（不提取全文、
  /// 不整页光栅化）。旧动态库缺 `qwv_page_content_flags` 时仍返回 `null`。
  Future<PageInfo> pageInfo(int page, {bool detectContent = false});

  /// 查看器偏好（`/ViewerPreferences` 子集）。
  ///
  /// 旧版动态库缺 `qwv_view_preferences` 符号时返回 null（未知），不得用
  /// 默认值冒充。锁定文档抛 [EngineErrorCode.locked]。
  Future<ViewerPreferences?> viewerPreferences();

  /// 逻辑页码规则（`/PageLabels`）。旧版动态库缺符号时返回 null（未知）。
  /// 空范围表示文档没有显式 `/PageLabels`（按默认十进制编号）。
  /// 锁定文档抛 [EngineErrorCode.locked]。
  Future<PageLabels?> pageLabels();

  /// 渲染一页。
  ///
  /// 统一库经 `qwv_raster_page_ex` 在**同一次调用**内完成区域、输出用途
  /// （[RasterRequest.purpose]）、像素预算/截断、诊断与取消（[operation] 映射
  /// 为 `operation_id`）；结果带 `opsSkipped`/`truncated`/`missingAppearances`/
  /// `missingWidgets`/`needsAppearances`。旧库的整页请求回退到 U02 报告入口
  /// 或旧 `qwv_raster_page`；区域或非 legacy 用途请求抛
  /// [EngineErrorCode.unsupported]，绝不把整页当局部或把 legacy 输出冒充指定
  /// 用途。
  ///
  /// 传入 [operation] 时任务被取消抛 `EngineException(EngineErrorCode.canceled)`，
  /// 不返回部分位图；旧动态库不支持可取消入口时抛
  /// [EngineErrorCode.unsupported]，不会静默退化为不可取消的渲染。原生调用前
  /// 的预检失败（锁定文档、非法区域/缩放/预算参数、不可用操作）尚未提交操作，
  /// 新分配的操作保持 QUEUED，调用方应 `release()`；提交后的取消/失败由原生
  /// 操作表记为 CANCELLED(-12)/FAILED。不传 [operation] 时行为与旧调用兼容。
  Future<Raster> rasterize(RasterRequest request, {RasterOperation? operation});

  /// 书签目录（深度优先，压平）。空文档或没有目录时返回空列表。
  Future<List<OutlineEntry>> outline();

  /// 一页的文本快照；用于搜索与文本选择。
  Future<PageText> pageText(int page);

  /// 幂等；未打开时调用应直接返回。
  Future<void> close();

  bool get isOpen;
}
