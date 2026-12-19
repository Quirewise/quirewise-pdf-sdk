// Value types decoded from shared-library ABI 3 structures and array queries.
import 'dart:math' as math;

import 'constants.dart';

/// A rectangle in PDF user space or display space, depending on context.
///
/// User-space rectangles use PDF points with the origin at the lower-left of
/// the unrotated MediaBox and `y` pointing up. Display-space rectangles use
/// display points with the origin at the top-left of the rotated, cropped
/// page and `y` pointing down.
class PdfRect {
  const PdfRect(this.x0, this.y0, this.x1, this.y1);

  final double x0;
  final double y0;
  final double x1;
  final double y1;

  double get width => x1 - x0;
  double get height => y1 - y0;
  double get centerX => (x0 + x1) / 2;
  double get centerY => (y0 + y1) / 2;

  bool contains(double x, double y) => x >= x0 && x <= x1 && y >= y0 && y <= y1;

  PdfRect inflate(double dx, double dy) =>
      PdfRect(x0 - dx, y0 - dy, x1 + dx, y1 + dy);

  @override
  String toString() => 'PdfRect($x0, $y0, $x1, $y1)';

  @override
  bool operator ==(Object other) =>
      other is PdfRect &&
      other.x0 == x0 &&
      other.y0 == y0 &&
      other.x1 == x1 &&
      other.y1 == y1;

  @override
  int get hashCode => Object.hash(x0, y0, x1, y1);

  Map<String, Object?> toJson() => <String, Object?>{
    'x0': x0,
    'y0': y0,
    'x1': x1,
    'y1': y1,
  };
}

/// Four corners of a glyph or selection quad in page user space.
///
/// Corner order: [origin], `origin + advance`, `origin + advance + up`,
/// `origin + up`, each as an `(x, y)` pair in points with `y` up.
class PdfQuad {
  const PdfQuad(
    this.originX,
    this.originY,
    this.advanceX,
    this.advanceY,
    this.advanceUpX,
    this.advanceUpY,
    this.upX,
    this.upY,
  );

  final double originX;
  final double originY;
  final double advanceX;
  final double advanceY;
  final double advanceUpX;
  final double advanceUpY;
  final double upX;
  final double upY;

  List<(double, double)> get corners => <(double, double)>[
    (originX, originY),
    (advanceX, advanceY),
    (advanceUpX, advanceUpY),
    (upX, upY),
  ];

  double get minX =>
      math.min(math.min(originX, advanceX), math.min(advanceUpX, upX));
  double get maxX =>
      math.max(math.max(originX, advanceX), math.max(advanceUpX, upX));
  double get minY =>
      math.min(math.min(originY, advanceY), math.min(advanceUpY, upY));
  double get maxY =>
      math.max(math.max(originY, advanceY), math.max(advanceUpY, upY));

  /// Axis-aligned bounding box of the four corners.
  PdfRect get bounds => PdfRect(minX, minY, maxX, maxY);

  @override
  String toString() =>
      'PdfQuad([$originX, $originY], [$advanceX, $advanceY], '
      '[$advanceUpX, $advanceUpY], [$upX, $upY])';

  Map<String, Object?> toJson() => <String, Object?>{
    'x': <double>[originX, advanceX, advanceUpX, upX],
    'y': <double>[originY, advanceY, advanceUpY, upY],
  };
}

/// Page geometry from `qwv_page_geometry()`.
///
/// Raw boxes stay in unrotated PDF user space before `/UserUnit`. [width] and
/// [height] are display points: the rotated effective CropBox multiplied by
/// `/UserUnit` exactly once. [rotation] is normalised clockwise to
/// 0, 90, 180 or 270.
class PageGeometry {
  const PageGeometry({
    required this.index,
    required this.mediaBox,
    required this.cropBox,
    required this.hasCropBox,
    required this.rotation,
    required this.width,
    required this.height,
    required this.userUnit,
  });

  final int index;
  final PdfRect mediaBox;
  final PdfRect cropBox;
  final bool hasCropBox;
  final int rotation;
  final double width;
  final double height;
  final double userUnit;

  /// The box that defines display space: `/CropBox` when present, else MediaBox.
  PdfRect get effectiveCropBox => hasCropBox ? cropBox : mediaBox;

  /// Maps a rectangle from PDF user space to display space.
  ///
  /// `/Rotate` and `/UserUnit` are each applied exactly once; a non-zero crop
  /// origin is subtracted. The result is normalised to positive extent.
  PdfRect userRectToDisplay(PdfRect rect) {
    final a = userPointToDisplay(rect.x0, rect.y0);
    final b = userPointToDisplay(rect.x1, rect.y1);
    return PdfRect(
      math.min(a.$1, b.$1),
      math.min(a.$2, b.$2),
      math.max(a.$1, b.$1),
      math.max(a.$2, b.$2),
    );
  }

  /// Maps a rectangle from display space back to PDF user space.
  PdfRect displayRectToUser(PdfRect rect) {
    final a = displayPointToUser(rect.x0, rect.y0);
    final b = displayPointToUser(rect.x1, rect.y1);
    return PdfRect(
      math.min(a.$1, b.$1),
      math.min(a.$2, b.$2),
      math.max(a.$1, b.$1),
      math.max(a.$2, b.$2),
    );
  }

  /// Maps one point from PDF user space to display space.
  (double, double) userPointToDisplay(double x, double y) {
    final crop = effectiveCropBox;
    final uu = userUnit;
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
        throw StateError('unsupported normalised rotation $rotation');
    }
  }

  /// Maps one point from display space back to PDF user space.
  (double, double) displayPointToUser(double x, double y) {
    final crop = effectiveCropBox;
    final dx = x / userUnit;
    final dy = y / userUnit;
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
        throw StateError('unsupported normalised rotation $rotation');
    }
  }

  @override
  String toString() =>
      'PageGeometry($index, ${width}x$height pt, rotate=$rotation, '
      'crop=${hasCropBox ? cropBox : 'media'}, userUnit=$userUnit)';

  Map<String, Object?> toJson() => <String, Object?>{
    'index': index,
    'mediaBox': mediaBox.toJson(),
    'cropBox': cropBox.toJson(),
    'hasCropBox': hasCropBox,
    'rotation': rotation,
    'width': width,
    'height': height,
    'userUnit': userUnit,
  };
}

/// Encryption facts and effective print permission of the current session.
class SecurityInfo {
  const SecurityInfo({
    required this.encryption,
    required this.lockState,
    required this.printPermission,
    required this.session,
  });

  final DocumentEncryption encryption;
  final DocumentLockState lockState;
  final PrintPermission printPermission;
  final DocumentSession session;

  bool get isLocked => lockState != DocumentLockState.unlocked;

  /// `true` for an encrypted document, `false` for a plain one, and `null`
  /// when encryption is unknown. Unknown must not be treated as unencrypted.
  bool? get encrypted => switch (encryption) {
    DocumentEncryption.encrypted => true,
    DocumentEncryption.none => false,
    DocumentEncryption.unknown => null,
  };

  @override
  String toString() =>
      'SecurityInfo(encryption=$encryption, lock=$lockState, '
      'print=$printPermission, session=$session)';
}

/// One `/Info` field with its state.
class MetadataField {
  const MetadataField(this.state, this.value);

  final MetadataFieldState state;

  /// Decoded UTF-8 value for [MetadataFieldState.present] and
  /// [MetadataFieldState.empty]; `null` otherwise.
  final String? value;

  bool get isPresent => state == MetadataFieldState.present;

  @override
  String toString() => 'MetadataField($state, $value)';
}

/// Decoded `/Info` snapshot. Strings are independent copies and stay valid
/// after the document is closed.
class DocumentMetadata {
  const DocumentMetadata({
    required this.infoState,
    required this.title,
    required this.author,
    required this.subject,
    required this.keywords,
    required this.creator,
    required this.producer,
    required this.created,
    required this.modified,
  });

  final MetadataInfoState infoState;
  final MetadataField title;
  final MetadataField author;
  final MetadataField subject;
  final MetadataField keywords;
  final MetadataField creator;
  final MetadataField producer;
  final MetadataField created;
  final MetadataField modified;

  static const DocumentMetadata unavailable = DocumentMetadata(
    infoState: MetadataInfoState.unavailable,
    title: MetadataField(MetadataFieldState.unavailable, null),
    author: MetadataField(MetadataFieldState.unavailable, null),
    subject: MetadataField(MetadataFieldState.unavailable, null),
    keywords: MetadataField(MetadataFieldState.unavailable, null),
    creator: MetadataField(MetadataFieldState.unavailable, null),
    producer: MetadataField(MetadataFieldState.unavailable, null),
    created: MetadataField(MetadataFieldState.unavailable, null),
    modified: MetadataField(MetadataFieldState.unavailable, null),
  );

  @override
  String toString() => 'DocumentMetadata($infoState, title=$title)';
}

/// Catalog `/ViewerPreferences` subset.
///
/// These are viewer preferences, not print permissions: effective print
/// permission comes from [SecurityInfo.printPermission]. `/PrintScaling
/// /None` does not grant the right to print.
class ViewerPreferences {
  const ViewerPreferences({
    required this.hideToolbar,
    required this.hideMenubar,
    required this.hideWindowUi,
    required this.fitWindow,
    required this.displayDocTitle,
    required this.direction,
    required this.printScalingNone,
  });

  final bool hideToolbar;
  final bool hideMenubar;
  final bool hideWindowUi;
  final bool fitWindow;
  final bool displayDocTitle;

  /// 0 = left to right, 1 = right to left.
  final int direction;

  /// `/PrintScaling /None` preference; independent of print permission.
  final bool printScalingNone;

  @override
  String toString() =>
      'ViewerPreferences(direction=$direction, '
      'printScalingNone=$printScalingNone)';
}

/// `/PageLabels` numbering style.
enum PageLabelStyle {
  decimal(0),
  upperRoman(1),
  lowerRoman(2),
  upperAlpha(3),
  lowerAlpha(4);

  const PageLabelStyle(this.value);
  final int value;

  static PageLabelStyle fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => decimal);
}

/// One `/PageLabels` range. [startPage] is a real 0-based page index.
class PageLabelRange {
  const PageLabelRange({
    required this.startPage,
    required this.style,
    required this.startNumber,
    required this.prefix,
  });

  final int startPage;
  final PageLabelStyle style;
  final int startNumber;
  final String prefix;

  @override
  String toString() =>
      'PageLabelRange(start=$startPage, style=$style, '
      'number=$startNumber, prefix=$prefix)';
}

/// Logical page labels. Real 0-based page indices stay separate from the
/// label shown to a reader; when no range covers a page, the PDF default
/// decimal numbering (`1`, `2`, ...) is used.
class PageLabels {
  const PageLabels(this.ranges);

  final List<PageLabelRange> ranges;

  bool get isEmpty => ranges.isEmpty;

  /// Logical label for the real 0-based page [pageIndex].
  ///
  /// The range with the greatest `startPage <= pageIndex` wins; later
  /// duplicates win over earlier ones. Throws [RangeError] for negative
  /// indices.
  String labelFor(int pageIndex) {
    if (pageIndex < 0) {
      throw RangeError.value(pageIndex, 'pageIndex', 'must not be negative');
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

/// One flattened outline entry. A null [title] stays null; an empty title is
/// reported as `''`.
class OutlineEntry {
  const OutlineEntry({
    required this.title,
    required this.pageIndex,
    required this.depth,
    required this.hasDestination,
    required this.hasXy,
    required this.x,
    required this.y,
  });

  final String? title;
  final int pageIndex;
  final int depth;
  final bool hasDestination;
  final bool hasXy;
  final double x;
  final double y;

  @override
  String toString() => 'OutlineEntry($title -> page $pageIndex, depth=$depth)';
}

/// Page content flags. Each value is tri-state: `true` present, `false`
/// absent, `null` not determined. Unknown must never be treated as absent.
class PageContentFlags {
  const PageContentFlags({
    required this.hasText,
    required this.hasVisibleText,
    required this.hasSearchableText,
    required this.hasTransparency,
    required this.unknownReason,
  });

  final bool? hasText;
  final bool? hasVisibleText;
  final bool? hasSearchableText;
  final bool? hasTransparency;

  /// Reason bits for unknown fields; 0 when nothing is unknown.
  final int unknownReason;

  @override
  String toString() =>
      'PageContentFlags(text=$hasText, visible=$hasVisibleText, '
      'searchable=$hasSearchableText, transparency=$hasTransparency, '
      'unknown=$unknownReason)';
}

/// Opt-in page classification from `qwv_page_analysis()`.
///
/// The analysis never changes page geometry or content flags and never
/// rasterizes. A page with an unreadable content stream can still succeed as
/// [PageClass.unrecognized] with [PageConfidence.low].
class PageAnalysis {
  const PageAnalysis({
    required this.pageIndex,
    required this.pageCount,
    required this.pageClass,
    required this.confidence,
    required this.flags,
    required this.flags2,
    required this.clusterCount,
    required this.visibleClusterCount,
    required this.hiddenClusterCount,
    required this.unknownClusterCount,
    required this.blankClusterCount,
    required this.unmappedClusterCount,
    required this.glyphlessClusterCount,
    required this.type3ClusterCount,
    required this.trHiddenClusterCount,
    required this.colorHiddenClusterCount,
    required this.alphaHiddenClusterCount,
    required this.geometryHiddenClusterCount,
    required this.layerHiddenClusterCount,
    required this.coveredHiddenClusterCount,
    required this.tinyOrZeroClusterCount,
    required this.visibleOverlapClusterCount,
    required this.hiddenDuplicateClusterCount,
    required this.duplicateGroupCount,
    required this.actualTextSpanCount,
    required this.markedContentCount,
    required this.mcidCount,
    required this.structElementCount,
    required this.conflictCount,
    required this.imageCount,
    required this.pageCoveringImageCount,
    required this.visibleTextBytes,
    required this.hiddenTextBytes,
    required this.ocrTextBytes,
    required this.unknownTextBytes,
    required this.searchableTextBytes,
    required this.allTextBytes,
    required this.pageImageCoverage,
    required this.diagnosticCount,
  });

  final int pageIndex;
  final int pageCount;
  final PageClass pageClass;
  final PageConfidence confidence;
  final int flags;
  final int flags2;

  final int clusterCount;
  final int visibleClusterCount;
  final int hiddenClusterCount;
  final int unknownClusterCount;
  final int blankClusterCount;
  final int unmappedClusterCount;
  final int glyphlessClusterCount;
  final int type3ClusterCount;
  final int trHiddenClusterCount;
  final int colorHiddenClusterCount;
  final int alphaHiddenClusterCount;
  final int geometryHiddenClusterCount;
  final int layerHiddenClusterCount;
  final int coveredHiddenClusterCount;
  final int tinyOrZeroClusterCount;
  final int visibleOverlapClusterCount;
  final int hiddenDuplicateClusterCount;
  final int duplicateGroupCount;
  final int actualTextSpanCount;
  final int markedContentCount;
  final int mcidCount;
  final int structElementCount;
  final int conflictCount;
  final int imageCount;
  final int pageCoveringImageCount;
  final int visibleTextBytes;
  final int hiddenTextBytes;
  final int ocrTextBytes;
  final int unknownTextBytes;
  final int searchableTextBytes;
  final int allTextBytes;
  final double pageImageCoverage;
  final int diagnosticCount;

  bool hasFlag(int flag) => (flags & flag) != 0;
  bool hasFlag2(int flag) => (flags2 & flag) != 0;
}

/// Document-level font policy supplied when opening or updating a handle.
///
/// The default policy allows user directories but configures none and keeps
/// system discovery off, so it behaves offline and deterministically. The
/// library copies the directories into the handle, so the lists may be
/// temporary.
class FontPolicy {
  const FontPolicy({
    this.flags = FontFlags.defaultFlags,
    this.userDirs = const <String>[],
    this.systemDirs = const <String>[],
  });

  /// Default offline policy ([FontFlags.defaultFlags], no directories).
  static const FontPolicy defaultPolicy = FontPolicy();

  /// Ignore configured user/system directories; use embedded document programs
  /// and built-in assets only.
  static const FontPolicy deterministic = FontPolicy(
    flags: FontFlags.deterministic,
  );

  /// Probe the configured [userDirs] in order.
  factory FontPolicy.userDirectories(List<String> userDirs) => FontPolicy(
    flags: FontFlags.allowUserDirs,
    userDirs: List<String>.unmodifiable(userDirs),
  );

  /// Probe the configured [systemDirs], or the platform default directories
  /// when [systemDirs] is empty. Host fonts are read-only.
  factory FontPolicy.systemDirectories({List<String> systemDirs = const []}) =>
      FontPolicy(
        flags: FontFlags.allowUserDirs | FontFlags.allowSystem,
        systemDirs: List<String>.unmodifiable(systemDirs),
      );

  final int flags;
  final List<String> userDirs;
  final List<String> systemDirs;

  bool get allowsUserDirs => (flags & FontFlags.allowUserDirs) != 0;
  bool get allowsSystem => (flags & FontFlags.allowSystem) != 0;
  bool get isDeterministic => (flags & FontFlags.deterministic) != 0;

  @override
  String toString() =>
      'FontPolicy(flags=$flags, userDirs=$userDirs, systemDirs=$systemDirs)';
}

/// Effective font policy copied out of a document handle.
///
/// The strings are Dart copies; they do not depend on the native lifetime of
/// the borrowed pointers returned by `qwv_font_options()`.
class FontPolicyState {
  const FontPolicyState({
    required this.flags,
    required this.userDirs,
    required this.systemDirs,
  });

  final int flags;
  final List<String> userDirs;
  final List<String> systemDirs;

  bool get allowsUserDirs => (flags & FontFlags.allowUserDirs) != 0;
  bool get allowsSystem => (flags & FontFlags.allowSystem) != 0;
  bool get isDeterministic => (flags & FontFlags.deterministic) != 0;

  FontPolicy toPolicy() => FontPolicy(
    flags: flags,
    userDirs: List<String>.unmodifiable(userDirs),
    systemDirs: List<String>.unmodifiable(systemDirs),
  );

  @override
  String toString() =>
      'FontPolicyState(flags=$flags, userDirs=$userDirs, '
      'systemDirs=$systemDirs)';
}

/// Font source or selection diagnostic returned for one page.
///
/// [code] is a stable token such as `pdf/select/identified`,
/// `pdf/select/mapped_builtin`, `pdf/select/mapped_user`, `pdf/font/missing`
/// or `pdf/font/deterministic`; [message] is human-readable and may change.
/// [path] is informational and may name a host font that was read.
class FontDiagnostic {
  const FontDiagnostic({
    required this.severity,
    required this.stage,
    required this.codepoint,
    required this.code,
    required this.message,
    required this.path,
  });

  final int severity;
  final int stage;
  final int codepoint;
  final String code;
  final String message;
  final String? path;

  bool get isSelection => stage == FontDiagnosticStage.selection;

  @override
  String toString() => 'FontDiagnostic($code, $message)';
}

/// Kind of a real source image in paint order. Synthetic glyph images are
/// never reported.
enum ImageKind {
  xobject(1),
  inline(2);

  const ImageKind(this.value);
  final int value;

  static ImageKind fromValue(int value) => value == 2 ? inline : xobject;
}

/// Metadata of a real source image in a text snapshot.
class RealImageInfo {
  const RealImageInfo({
    required this.kind,
    required this.flags,
    required this.paintIndex,
    required this.occurrence,
    required this.inlineIndex,
    required this.objectNumber,
    required this.generation,
    required this.resourceName,
    required this.scopeName,
    required this.blendMode,
    required this.bbox,
    required this.quad,
    required this.pixelWidth,
    required this.pixelHeight,
    required this.bitsPerComponent,
    required this.colorComponents,
    required this.isImageMask,
    required this.hasSmask,
    required this.hasOc,
    required this.ocVisible,
    required this.smaskObjectNumber,
    required this.fillAlpha,
    required this.strokeAlpha,
  });

  final ImageKind kind;
  final int flags;
  final int paintIndex;
  final int occurrence;
  final int inlineIndex;
  final int objectNumber;
  final int generation;
  final String? resourceName;
  final String? scopeName;
  final String? blendMode;
  final PdfRect bbox;
  final PdfQuad quad;
  final int pixelWidth;
  final int pixelHeight;
  final int bitsPerComponent;
  final int colorComponents;
  final bool isImageMask;
  final bool hasSmask;
  final bool hasOc;
  final bool ocVisible;
  final int smaskObjectNumber;
  final double fillAlpha;
  final double strokeAlpha;

  @override
  String toString() =>
      'RealImageInfo($kind, ${pixelWidth}x$pixelHeight, '
      'paint=$paintIndex, name=$resourceName)';
}

/// One warning or info item carried by a text snapshot.
class TextDiagnostic {
  const TextDiagnostic({
    required this.severity,
    required this.code,
    required this.message,
    required this.location,
  });

  final int severity;
  final String code;
  final String message;
  final String? location;

  @override
  String toString() => 'TextDiagnostic($code, $message)';
}
