// Text snapshot, cluster model, selection, search, hit testing and coordinate
// mapping over shared-library ABI 3.
//
// Offsets are UTF-16 code units (`*U16`); byte offsets are UTF-8 bytes. Cluster
// ranges are half-open `[start, end)` and may be empty. Conversions never split
// a surrogate pair. A selection owns copied text and clusters and survives
// closing the snapshot; release it with [TextSelection.close].
import 'dart:ffi';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'c_strings.dart';
import 'constants.dart';
import 'ffi_types.dart';
import 'gates.dart';
import 'models.dart';
import 'native.dart';
import 'offsets.dart';

/// Snapshot-level facts from `qwv_text_info()`.
class TextInfo {
  const TextInfo({
    required this.pageIndex,
    required this.pageCount,
    required this.lineCount,
    required this.clusterCount,
    required this.charCount,
    required this.glyphCount,
    required this.sourceCount,
    required this.blankClusterCount,
    required this.invisibleClusterCount,
    required this.unknownVisibilityCount,
    required this.glyphlessClusterCount,
    required this.unmappedClusterCount,
    required this.type3ClusterCount,
    required this.realImageCount,
    required this.xobjectImageCount,
    required this.inlineImageCount,
    required this.formImageCount,
    required this.smaskImageCount,
    required this.syntheticGlyphImageCount,
    required this.diagnosticCount,
    required this.flags,
    required this.refinement,
    required this.readingOrderFlags,
    required this.readingOrderMode,
  });

  final int pageIndex;
  final int pageCount;
  final int lineCount;
  final int clusterCount;
  final int charCount;
  final int glyphCount;
  final int sourceCount;
  final int blankClusterCount;
  final int invisibleClusterCount;
  final int unknownVisibilityCount;
  final int glyphlessClusterCount;
  final int unmappedClusterCount;
  final int type3ClusterCount;
  final int realImageCount;
  final int xobjectImageCount;
  final int inlineImageCount;
  final int formImageCount;
  final int smaskImageCount;

  /// Synthetic glyph images are never produced under ABI 3; always 0.
  final int syntheticGlyphImageCount;
  final int diagnosticCount;
  final int flags;
  final int refinement;
  final int readingOrderFlags;

  /// 0 for the visual-line view, 1 for the reading-order view.
  final int readingOrderMode;

  bool hasFlag(int flag) => (flags & flag) != 0;
  bool hasOrderFlag(int flag) => (readingOrderFlags & flag) != 0;
}

/// One line of a text snapshot in visual or reading order.
class TextLine {
  const TextLine({
    required this.lineId,
    required this.text,
    required this.textBytes,
    required this.charCount,
    required this.bbox,
    required this.inkBbox,
    required this.originX,
    required this.originY,
    required this.directionX,
    required this.directionY,
    required this.clusterCount,
    required this.charQuadCount,
    required this.visibleCount,
    required this.invisibleCount,
    required this.blankCount,
    required this.unknownVisibilityCount,
    required this.glyphlessCount,
    required this.unmappedCount,
    required this.type3Count,
    required this.paintFirst,
    required this.paintLast,
  });

  final int lineId;
  final String text;
  final int textBytes;
  final int charCount;
  final PdfRect bbox;
  final PdfRect inkBbox;
  final double originX;
  final double originY;
  final double directionX;
  final double directionY;
  final int clusterCount;
  final int charQuadCount;
  final int visibleCount;
  final int invisibleCount;
  final int blankCount;
  final int unknownVisibilityCount;
  final int glyphlessCount;
  final int unmappedCount;
  final int type3Count;
  final int paintFirst;
  final int paintLast;
}

/// One cluster (a glyph, ligature, combining sequence or ActualText span).
class TextCluster {
  const TextCluster({
    required this.cluster,
    required this.line,
    required this.visibility,
    required this.writingMode,
    required this.direction,
    required this.flags,
    required this.glyphCount,
    required this.sourceCount,
    required this.u16Start,
    required this.u16End,
    required this.byteStart,
    required this.byteEnd,
    required this.originX,
    required this.originY,
    required this.baselineX,
    required this.baselineY,
    required this.advanceX,
    required this.advanceY,
    required this.quad,
  });

  final int cluster;
  final int line;
  final TextVisibility visibility;
  final TextWritingMode writingMode;
  final TextDirection direction;
  final int flags;
  final int glyphCount;
  final int sourceCount;
  final int u16Start;
  final int u16End;
  final int byteStart;
  final int byteEnd;
  final double originX;
  final double originY;
  final double baselineX;
  final double baselineY;
  final double advanceX;
  final double advanceY;
  final PdfQuad quad;

  bool hasFlag(int flag) => (flags & flag) != 0;
  bool get isGlyphless => hasFlag(TextClusterFlags.glyphless);
  bool get isUnmapped => hasFlag(TextClusterFlags.unmapped);
  bool get isType3 => hasFlag(TextClusterFlags.type3);
  bool get isSemanticOnly => hasFlag(TextClusterFlags.semanticOnly);
  bool get isEmptyRange => u16Start == u16End;
}

/// Result of [TextSnapshot.search]. Offsets are normalized UTF-16 units.
class TextSearchResult {
  const TextSearchResult({
    required this.found,
    required this.normStartU16,
    required this.normEndU16,
  });

  final bool found;
  final int normStartU16;
  final int normEndU16;

  @override
  String toString() => found
      ? 'TextSearchResult($normStartU16..$normEndU16)'
      : 'TextSearchResult(none)';
}

/// Result of [TextSnapshot.hitTest] and space-aware hit tests.
class TextHit {
  const TextHit({
    required this.kind,
    required this.cluster,
    required this.line,
    required this.caretAfter,
    required this.reversedDirection,
    required this.caretU16,
  });

  /// [TextHitKind.none] or [TextHitKind.cluster].
  final int kind;

  /// `0xFFFFFFFF` when [kind] is none.
  final int cluster;

  /// `0xFFFFFFFF` when [kind] is none.
  final int line;

  /// Whether the caret sits after the hit cluster (trailing half).
  final bool caretAfter;

  /// RTL mirrors the caret halves.
  final bool reversedDirection;

  /// Logical UTF-16 caret offset.
  final int caretU16;

  static const int noIndex = 0xFFFFFFFF;

  bool get isHit => kind == TextHitKind.cluster;
  bool get isMiss => kind == TextHitKind.none;

  @override
  String toString() => isMiss
      ? 'TextHit(none)'
      : 'TextHit(cluster=$cluster, line=$line, caret=$caretU16, '
            'after=$caretAfter)';
}

/// Owned selection copy returned by the `select*` calls.
///
/// A selection owns its clusters, quads and copied UTF-8 text; it remains
/// valid after the snapshot is closed and must be released with [close].
class TextSelection {
  TextSelection._(this._native, this._pointer);

  final QuirewiseNative _native;
  Pointer<Void> _pointer;
  bool _closed = false;
  String? _text;
  int? _utf16Units;

  /// Number of clusters in the selection.
  int get clusterCount {
    _ensureOpen();
    return _native.textSelectionClusterCount(_pointer);
  }

  /// Cluster ids in logical order (expanded to cluster boundaries).
  List<int> get clusterIds {
    _ensureOpen();
    final count = clusterCount;
    final out = calloc<Uint32>();
    try {
      final ids = <int>[];
      for (var i = 0; i < count; i++) {
        final status = _native.textSelectionCluster(_pointer, i, out);
        if (status != QwvStatus.ok) {
          _native.check(status, 'qwv_text_selection_cluster');
        }
        ids.add(out.value);
      }
      return List<int>.unmodifiable(ids);
    } finally {
      calloc.free(out);
    }
  }

  /// Number of selection quads (one per selected cluster).
  int get quadCount {
    _ensureOpen();
    return _native.textSelectionQuadCount(_pointer);
  }

  /// Selection quads in page user space, in cluster order.
  List<PdfQuad> get quads {
    _ensureOpen();
    final count = quadCount;
    final out = calloc<QwvQuad>();
    try {
      final result = <PdfQuad>[];
      for (var i = 0; i < count; i++) {
        final status = _native.textSelectionQuad(_pointer, i, out);
        if (status != QwvStatus.ok) {
          _native.check(status, 'qwv_text_selection_quad');
        }
        result.add(_quadFromNative(out.ref));
      }
      return List<PdfQuad>.unmodifiable(result);
    } finally {
      calloc.free(out);
    }
  }

  /// Copied UTF-8 selection text as a Dart string.
  String get text {
    _ensureOpen();
    final cached = _text;
    if (cached != null) return cached;
    final outBytes = calloc<UintPtr>();
    try {
      final pointer = _native.textSelectionText(_pointer, outBytes);
      final value = readUtf8Length(pointer, outBytes.value);
      _text = value;
      return value;
    } finally {
      calloc.free(outBytes);
    }
  }

  /// Convenience alias for [text], matching the copy action of a reader.
  String copyText() => text;

  /// UTF-8 byte length of the copied selection text.
  int get textBytes => utf8Length(text);

  /// Selection length in UTF-16 code units.
  int get utf16Units {
    _ensureOpen();
    return _utf16Units ??= _native.textSelectionUtf16Units(_pointer);
  }

  /// Logical UTF-16 anchor (where the selection began).
  int get anchorU16 {
    _ensureOpen();
    return _native.textSelectionAnchorU16(_pointer);
  }

  /// Logical UTF-16 focus (where the selection ended).
  int get focusU16 {
    _ensureOpen();
    return _native.textSelectionFocusU16(_pointer);
  }

  /// Logical UTC-16 start of the selected cluster range.
  int get startU16 {
    _ensureOpen();
    return _native.textSelectionStartU16(_pointer);
  }

  /// Logical UTF-16 end of the selected cluster range.
  int get endU16 {
    _ensureOpen();
    return _native.textSelectionEndU16(_pointer);
  }

  /// True when the selection was made backwards (anchor after focus).
  bool get reversed {
    _ensureOpen();
    return _native.textSelectionReversed(_pointer) != 0;
  }

  bool get isClosed => _closed;

  /// Releases the native selection. Calling it twice is a no-op.
  void close() {
    if (_closed) return;
    _native.textSelectionClose(_pointer);
    _pointer = nullptr;
    _closed = true;
  }

  void _ensureOpen() {
    if (_closed) throw StateError('TextSelection is closed');
  }
}

/// Mapping between page user space, display space and device space.
///
/// Display space is the rotated effective CropBox with a top-left origin and
/// `y` down, in display points. Device space is a viewport of display space
/// with scale and optional mirroring; the device pixel centre is
/// `(px + 0.5, py + 0.5)`. Create with [TextMapping.init] and release with
/// [dispose].
class TextMapping {
  TextMapping._(
    this._native,
    this._pointer, {
    required this.cropBox,
    required this.rotation,
    required this.userUnit,
    required this.displayWidth,
    required this.displayHeight,
    required this.viewport,
    required this.scale,
    required this.mirrorX,
    required this.mirrorY,
    required this.width,
    required this.height,
  });

  /// Initialises a mapping from [page] geometry.
  ///
  /// [viewport] is a display-space rectangle; when null the full display page
  /// is mapped. [scale] is device pixels per display point and must be
  /// positive. [width]/[height] use the `ceil()` viewport extent contract.
  static TextMapping init(
    QuirewiseNative native,
    PageGeometry page, {
    PdfRect? viewport,
    double scale = 1.0,
    bool mirrorX = false,
    bool mirrorY = false,
  }) {
    final pageInfo = calloc<QwvPageInfo>();
    final mapping = calloc<QwvTextMapping>();
    final viewportPtr = viewport == null ? nullptr : calloc<QwvRect>();
    try {
      gatePageInfo(pageInfo);
      final p = pageInfo.ref;
      p.index = page.index;
      p.mediaX0 = page.mediaBox.x0;
      p.mediaY0 = page.mediaBox.y0;
      p.mediaX1 = page.mediaBox.x1;
      p.mediaY1 = page.mediaBox.y1;
      p.cropX0 = page.cropBox.x0;
      p.cropY0 = page.cropBox.y0;
      p.cropX1 = page.cropBox.x1;
      p.cropY1 = page.cropBox.y1;
      p.hasCropBox = page.hasCropBox ? 1 : 0;
      p.rotation = page.rotation;
      p.width = page.width;
      p.height = page.height;
      p.userUnit = page.userUnit;
      if (viewport != null) {
        final vp = viewportPtr.ref;
        vp.x0 = viewport.x0;
        vp.y0 = viewport.y0;
        vp.x1 = viewport.x1;
        vp.y1 = viewport.y1;
      }
      gateTextMapping(mapping);
      native.check(
        native.textMappingInit(
          pageInfo,
          viewportPtr,
          scale,
          mirrorX ? 1 : 0,
          mirrorY ? 1 : 0,
          mapping,
        ),
        'qwv_text_mapping_init',
      );
      final m = mapping.ref;
      return TextMapping._(
        native,
        mapping,
        cropBox: PdfRect(
          m.cropBox.x0,
          m.cropBox.y0,
          m.cropBox.x1,
          m.cropBox.y1,
        ),
        rotation: m.rotation,
        userUnit: m.userUnit,
        displayWidth: m.displayWidth,
        displayHeight: m.displayHeight,
        viewport: PdfRect(
          m.viewport.x0,
          m.viewport.y0,
          m.viewport.x1,
          m.viewport.y1,
        ),
        scale: m.scale,
        mirrorX: m.mirrorX != 0,
        mirrorY: m.mirrorY != 0,
        width: m.width,
        height: m.height,
      );
    } catch (_) {
      calloc.free(mapping);
      rethrow;
    } finally {
      if (viewportPtr != nullptr) calloc.free(viewportPtr);
      calloc.free(pageInfo);
    }
  }

  final QuirewiseNative _native;
  Pointer<QwvTextMapping> _pointer;
  bool _disposed = false;

  final PdfRect cropBox;
  final int rotation;
  final double userUnit;
  final double displayWidth;
  final double displayHeight;
  final PdfRect viewport;
  final double scale;
  final bool mirrorX;
  final bool mirrorY;

  /// Device width in pixels (`ceil` contract).
  final int width;

  /// Device height in pixels (`ceil` contract).
  final int height;

  bool get isDisposed => _disposed;

  /// Maps a point between user, display and device space.
  (double, double) point(TextSpace from, double x, double y, TextSpace to) {
    _ensureOpen();
    final outX = calloc<Double>();
    final outY = calloc<Double>();
    try {
      _native.check(
        _native.textMappingPoint(
          _pointer,
          from.value,
          x,
          y,
          to.value,
          outX,
          outY,
        ),
        'qwv_text_mapping_point',
      );
      return (outX.value, outY.value);
    } finally {
      calloc.free(outX);
      calloc.free(outY);
    }
  }

  /// Maps a quad between user, display and device space.
  PdfQuad quad(TextSpace from, PdfQuad quad, TextSpace to) {
    _ensureOpen();
    final input = calloc<QwvQuad>();
    final output = calloc<QwvQuad>();
    try {
      _copyQuadToNative(quad, input.ref);
      _native.check(
        _native.textMappingQuad(_pointer, from.value, input, to.value, output),
        'qwv_text_mapping_quad',
      );
      return _quadFromNative(output.ref);
    } finally {
      calloc.free(input);
      calloc.free(output);
    }
  }

  /// Maps an integer device pixel centre to user space.
  (double, double) deviceCenterToUser(int px, int py) {
    _ensureOpen();
    final outX = calloc<Double>();
    final outY = calloc<Double>();
    try {
      _native.check(
        _native.textMappingDeviceCenterToUser(_pointer, px, py, outX, outY),
        'qwv_text_mapping_device_center_to_user',
      );
      return (outX.value, outY.value);
    } finally {
      calloc.free(outX);
      calloc.free(outY);
    }
  }

  /// Releases the native mapping. Calling it twice is a no-op.
  void dispose() {
    if (_disposed) return;
    calloc.free(_pointer);
    _pointer = nullptr;
    _disposed = true;
  }

  void _ensureOpen() {
    if (_disposed) throw StateError('TextMapping is disposed');
  }
}

/// A text snapshot of one page, opened through `qwv_text_snapshot_open()`.
///
/// All rows, clusters, text, diagnostics and image metadata are borrowed from
/// the snapshot and expire when it is closed. Copy what must outlive it, or
/// create a [TextSelection] (a self-contained copy).
class TextSnapshot {
  TextSnapshot._(this._native, this._pointer, this.pageIndex, this.flags);

  /// Opens a snapshot. The document handle must stay open while the snapshot
  /// and its borrowed data are in use.
  static TextSnapshot open(
    QuirewiseNative native,
    Pointer<Void> document,
    int page,
    int flags,
  ) {
    final out = calloc<Pointer<Void>>();
    try {
      final status = native.textSnapshotOpen(document, page, flags, out);
      if (status != QwvStatus.ok) {
        native.check(status, 'qwv_text_snapshot_open', detail: 'page $page');
      }
      final snapshot = out.value;
      if (snapshot == nullptr) {
        native.check(QwvStatus.internal, 'qwv_text_snapshot_open');
      }
      return TextSnapshot._(native, snapshot, page, flags);
    } finally {
      calloc.free(out);
    }
  }

  final QuirewiseNative _native;
  final int pageIndex;
  final int flags;
  Pointer<Void> _pointer;
  bool _closed = false;
  String? _sourceText;
  int? _sourceByteLength;
  Uint8List? _sourceBytes;
  String? _normalizedText;

  bool get isClosed => _closed;

  /// Snapshot counts, classification flags and reading-order metadata.
  TextInfo get info {
    _ensureOpen();
    final out = calloc<QwvTextInfo>();
    try {
      gateTextInfo(out);
      _check(_native.textInfo(_pointer, out), 'qwv_text_info');
      final r = out.ref;
      return TextInfo(
        pageIndex: r.pageIndex,
        pageCount: r.pageCount,
        lineCount: r.lineCount,
        clusterCount: r.clusterCount,
        charCount: r.charCount,
        glyphCount: r.glyphCount,
        sourceCount: r.sourceCount,
        blankClusterCount: r.blankClusterCount,
        invisibleClusterCount: r.invisibleClusterCount,
        unknownVisibilityCount: r.unknownVisibilityCount,
        glyphlessClusterCount: r.glyphlessClusterCount,
        unmappedClusterCount: r.unmappedClusterCount,
        type3ClusterCount: r.type3ClusterCount,
        realImageCount: r.realImageCount,
        xobjectImageCount: r.xobjectImageCount,
        inlineImageCount: r.inlineImageCount,
        formImageCount: r.formImageCount,
        smaskImageCount: r.smaskImageCount,
        syntheticGlyphImageCount: r.syntheticGlyphImageCount,
        diagnosticCount: r.diagnosticCount,
        flags: r.flags,
        refinement: r.refinement,
        readingOrderFlags: r.readingOrderFlags,
        readingOrderMode: r.readingOrderMode,
      );
    } finally {
      calloc.free(out);
    }
  }

  int get lineCount {
    _ensureOpen();
    return _native.textLineCount(_pointer);
  }

  int get clusterCount {
    _ensureOpen();
    return _native.textClusterCount(_pointer);
  }

  int get imageCount {
    _ensureOpen();
    return _native.textImageCount(_pointer);
  }

  int get diagnosticCount {
    _ensureOpen();
    return _native.textDiagnosticCount(_pointer);
  }

  /// Logical page text: lines in line order, clusters in logical order, one
  /// U+000A between lines. UTF-8; offsets are UTF-16 code units.
  String get sourceText {
    _ensureOpen();
    final cached = _sourceText;
    if (cached != null) return cached;
    final outBytes = calloc<UintPtr>();
    try {
      final pointer = _native.textSourceText(_pointer, outBytes);
      final bytes = outBytes.value;
      _sourceByteLength = bytes;
      _sourceText = readUtf8Length(pointer, bytes);
      return _sourceText!;
    } finally {
      calloc.free(outBytes);
    }
  }

  /// UTF-8 byte length of [sourceText].
  int get sourceByteLength {
    _ensureOpen();
    if (_sourceByteLength == null) sourceText;
    return _sourceByteLength!;
  }

  /// Source text bytes as a copied buffer (UTF-8, valid for snapshot data).
  Uint8List get sourceBytes {
    _ensureOpen();
    final cached = _sourceBytes;
    if (cached != null) return cached;
    final outBytes = calloc<UintPtr>();
    try {
      final pointer = _native.textSourceText(_pointer, outBytes);
      final bytes = outBytes.value;
      _sourceByteLength = bytes;
      final copy = Uint8List(bytes);
      if (pointer != nullptr && bytes > 0) {
        copy.setRange(0, bytes, pointer.cast<Uint8>().asTypedList(bytes));
      }
      _sourceBytes = copy;
      _sourceText ??= readUtf8Length(pointer, bytes);
      return copy;
    } finally {
      calloc.free(outBytes);
    }
  }

  /// Length of [sourceText] in UTF-16 code units.
  int get sourceUtf16Units {
    _ensureOpen();
    return _native.textSourceUtf16Units(_pointer);
  }

  /// Search-normalized page text (ligature expansion, optional diacritic
  /// folding, case folding, whitespace folding, zero-width removal,
  /// line-break hyphen joining).
  String get normalizedText {
    _ensureOpen();
    final cached = _normalizedText;
    if (cached != null) return cached;
    final outBytes = calloc<UintPtr>();
    try {
      final pointer = _native.textNormalizedText(_pointer, outBytes);
      final value = readUtf8Length(pointer, outBytes.value);
      _normalizedText = value;
      return value;
    } finally {
      calloc.free(outBytes);
    }
  }

  /// Length of [normalizedText] in UTF-16 code units.
  int get normalizedUtf16Units {
    _ensureOpen();
    return _native.textNormalizedUtf16Units(_pointer);
  }

  /// Reads line [index] with its geometry and counts.
  TextLine line(int index) {
    _ensureOpen();
    if (index < 0) {
      throw RangeError.value(index, 'index', 'must not be negative');
    }
    final out = calloc<QwvTextLine>();
    try {
      gateTextLine(out);
      _check(_native.textLine(_pointer, index, out), 'qwv_text_line');
      final r = out.ref;
      return TextLine(
        lineId: r.lineId,
        text: readUtf8Length(r.text, r.textBytes),
        textBytes: r.textBytes,
        charCount: r.charCount,
        bbox: _rectFromNative(r.bbox),
        inkBbox: _rectFromNative(r.inkBbox),
        originX: r.originX,
        originY: r.originY,
        directionX: r.directionX,
        directionY: r.directionY,
        clusterCount: r.clusterCount,
        charQuadCount: r.charQuadCount,
        visibleCount: r.visibleCount,
        invisibleCount: r.invisibleCount,
        blankCount: r.blankCount,
        unknownVisibilityCount: r.unknownVisibilityCount,
        glyphlessCount: r.glyphlessCount,
        unmappedCount: r.unmappedCount,
        type3Count: r.type3Count,
        paintFirst: r.paintFirst,
        paintLast: r.paintLast,
      );
    } finally {
      calloc.free(out);
    }
  }

  /// Reads cluster [index] with its ranges, geometry and flags.
  TextCluster cluster(int index) {
    _ensureOpen();
    if (index < 0) {
      throw RangeError.value(index, 'index', 'must not be negative');
    }
    final out = calloc<QwvTextCluster>();
    try {
      gateTextCluster(out);
      _check(_native.textCluster(_pointer, index, out), 'qwv_text_cluster');
      final r = out.ref;
      return TextCluster(
        cluster: r.cluster,
        line: r.line,
        visibility: TextVisibility.fromValue(r.visibility),
        writingMode: TextWritingMode.fromValue(r.writingMode),
        direction: TextDirection.fromValue(r.direction),
        flags: r.flags,
        glyphCount: r.glyphCount,
        sourceCount: r.sourceCount,
        u16Start: r.u16Start,
        u16End: r.u16End,
        byteStart: r.byteStart,
        byteEnd: r.byteEnd,
        originX: r.originX,
        originY: r.originY,
        baselineX: r.baselineX,
        baselineY: r.baselineY,
        advanceX: r.advanceX,
        advanceY: r.advanceY,
        quad: _quadFromNative(r.quad),
      );
    } finally {
      calloc.free(out);
    }
  }

  /// Reads the [index]-th real source image in paint order.
  RealImageInfo image(int index) {
    _ensureOpen();
    if (index < 0) {
      throw RangeError.value(index, 'index', 'must not be negative');
    }
    final out = calloc<QwvImageInfo>();
    try {
      gateImageInfo(out);
      _check(_native.textImage(_pointer, index, out), 'qwv_text_image');
      final r = out.ref;
      return RealImageInfo(
        kind: ImageKind.fromValue(r.kind),
        flags: r.flags,
        paintIndex: r.paintIndex,
        occurrence: r.occurrence,
        inlineIndex: r.inlineIndex,
        objectNumber: r.objectNumber,
        generation: r.generation,
        resourceName: copyOwnedUtf8(r.resourceName),
        scopeName: copyOwnedUtf8(r.scopeName),
        blendMode: copyOwnedUtf8(r.blendMode),
        bbox: _rectFromNative(r.bbox),
        quad: _quadFromNative(r.quad),
        pixelWidth: r.pixelWidth,
        pixelHeight: r.pixelHeight,
        bitsPerComponent: r.bitsPerComponent,
        colorComponents: r.colorComponents,
        isImageMask: r.isImageMask != 0,
        hasSmask: r.hasSmask != 0,
        hasOc: r.hasOc != 0,
        ocVisible: r.ocVisible != 0,
        smaskObjectNumber: r.smaskObjectNumber,
        fillAlpha: r.fillAlpha,
        strokeAlpha: r.strokeAlpha,
      );
    } finally {
      calloc.free(out);
    }
  }

  /// Reads snapshot warning [index].
  TextDiagnostic diagnostic(int index) {
    _ensureOpen();
    if (index < 0) {
      throw RangeError.value(index, 'index', 'must not be negative');
    }
    final out = calloc<QwvDiagnostic>();
    try {
      _check(
        _native.textDiagnostic(_pointer, index, out),
        'qwv_text_diagnostic',
      );
      final r = out.ref;
      return TextDiagnostic(
        severity: r.severity,
        code: readUtf8(r.code) ?? '',
        message: readUtf8(r.message) ?? '',
        location: copyOwnedUtf8(r.location),
      );
    } finally {
      calloc.free(out);
    }
  }

  /// Maps a source UTF-16 offset to a UTF-8 byte offset. An interior offset
  /// maps to the start of its scalar; never splits a surrogate pair.
  int sourceByteForU16(int u16) {
    _ensureOpen();
    _requireNonNegative(u16, 'u16');
    final out = calloc<UintPtr>();
    try {
      _check(
        _native.textSourceU16ToByte(_pointer, u16, out),
        'qwv_text_source_u16_to_byte',
      );
      return out.value;
    } finally {
      calloc.free(out);
    }
  }

  /// Maps a source UTF-8 byte offset to a UTF-16 offset. An interior byte of a
  /// scalar maps to its start.
  int sourceU16ForByte(int byte) {
    _ensureOpen();
    _requireNonNegative(byte, 'byte');
    final out = calloc<UintPtr>();
    try {
      _check(
        _native.textSourceByteToU16(_pointer, byte, out),
        'qwv_text_source_byte_to_u16',
      );
      return out.value;
    } finally {
      calloc.free(out);
    }
  }

  /// Maps a normalized UTF-16 offset to a UTF-8 byte offset.
  int normalizedByteForU16(int u16) {
    _ensureOpen();
    _requireNonNegative(u16, 'u16');
    final out = calloc<UintPtr>();
    try {
      _check(
        _native.textNormalizedU16ToByte(_pointer, u16, out),
        'qwv_text_normalized_u16_to_byte',
      );
      return out.value;
    } finally {
      calloc.free(out);
    }
  }

  /// Maps a normalized UTF-8 byte offset to a UTF-16 offset.
  int normalizedU16ForByte(int byte) {
    _ensureOpen();
    _requireNonNegative(byte, 'byte');
    final out = calloc<UintPtr>();
    try {
      _check(
        _native.textNormalizedByteToU16(_pointer, byte, out),
        'qwv_text_normalized_byte_to_u16',
      );
      return out.value;
    } finally {
      calloc.free(out);
    }
  }

  /// Logical UTF-16 range `[start, end)` covered by normalized unit [unit].
  (int, int) normalizedUnitSpan(int unit) {
    _ensureOpen();
    _requireNonNegative(unit, 'unit');
    final start = calloc<UintPtr>();
    final end = calloc<UintPtr>();
    try {
      _check(
        _native.textNormalizedUnitSpan(_pointer, unit, start, end),
        'qwv_text_normalized_unit_span',
      );
      return (start.value, end.value);
    } finally {
      calloc.free(start);
      calloc.free(end);
    }
  }

  /// Maps a normalized UTF-16 range to the logical UTF-16 range.
  (int, int) normalizedRangeToLogical(int normStart, int normEnd) {
    _ensureOpen();
    _requireRange(normStart, normEnd, 'norm');
    final start = calloc<UintPtr>();
    final end = calloc<UintPtr>();
    try {
      _check(
        _native.textNormalizedRangeToLogical(
          _pointer,
          normStart,
          normEnd,
          start,
          end,
        ),
        'qwv_text_normalized_range_to_logical',
      );
      return (start.value, end.value);
    } finally {
      calloc.free(start);
      calloc.free(end);
    }
  }

  /// Maps a logical UTF-16 range to the normalized UTF-16 range.
  (int, int) logicalRangeToNormalized(int logicalStart, int logicalEnd) {
    _ensureOpen();
    _requireRange(logicalStart, logicalEnd, 'logical');
    final start = calloc<UintPtr>();
    final end = calloc<UintPtr>();
    try {
      _check(
        _native.textLogicalRangeToNormalized(
          _pointer,
          logicalStart,
          logicalEnd,
          start,
          end,
        ),
        'qwv_text_logical_range_to_normalized',
      );
      return (start.value, end.value);
    } finally {
      calloc.free(start);
      calloc.free(end);
    }
  }

  /// Cluster id of the first cluster on [line].
  int lineCluster(int line, int ordinal) {
    _ensureOpen();
    _requireNonNegative(line, 'line');
    _requireNonNegative(ordinal, 'ordinal');
    return _native.textLineCluster(_pointer, line, ordinal);
  }

  /// Line id of [cluster], or `0xFFFFFFFF` when the cluster is out of range.
  int clusterLine(int cluster) {
    _ensureOpen();
    _requireNonNegative(cluster, 'cluster');
    return _native.textClusterLine(_pointer, cluster);
  }

  /// UTF-16 range of [cluster] in the source text.
  (int, int) clusterU16Range(int cluster) {
    _ensureOpen();
    _requireNonNegative(cluster, 'cluster');
    final start = calloc<UintPtr>();
    final end = calloc<UintPtr>();
    try {
      _check(
        _native.textClusterU16Range(_pointer, cluster, start, end),
        'qwv_text_cluster_u16_range',
      );
      return (start.value, end.value);
    } finally {
      calloc.free(start);
      calloc.free(end);
    }
  }

  /// UTF-8 byte range of [cluster] in the source text.
  (int, int) clusterByteRange(int cluster) {
    _ensureOpen();
    _requireNonNegative(cluster, 'cluster');
    final start = calloc<UintPtr>();
    final end = calloc<UintPtr>();
    try {
      _check(
        _native.textClusterByteRange(_pointer, cluster, start, end),
        'qwv_text_cluster_byte_range',
      );
      return (start.value, end.value);
    } finally {
      calloc.free(start);
      calloc.free(end);
    }
  }

  /// Selection quad of [cluster] in page user space.
  PdfQuad clusterQuad(int cluster) {
    _ensureOpen();
    _requireNonNegative(cluster, 'cluster');
    final out = calloc<QwvQuad>();
    try {
      _check(
        _native.textClusterQuad(_pointer, cluster, out),
        'qwv_text_cluster_quad',
      );
      return _quadFromNative(out.ref);
    } finally {
      calloc.free(out);
    }
  }

  /// Text of [cluster] decoded from its source UTF-16 range. Empty for
  /// glyphless or unmapped clusters.
  String clusterText(int cluster) {
    final (start, end) = clusterU16Range(cluster);
    return sliceUtf16(sourceText, start, end);
  }

  /// Decodes the source text for a logical UTF-16 range. Endpoints must not
  /// split a surrogate pair; throws [RangeError] for negative, reversed or
  /// out-of-range values and [ArgumentError] for a split pair.
  String sourceTextForU16Range(int startU16, int endU16) {
    _ensureOpen();
    final total = sourceUtf16Units;
    _requireRangeWithin(startU16, endU16, total, 'source U16');
    final text = sourceText;
    return sliceUtf16(text, startU16, endU16);
  }

  /// Decodes the source text for a UTF-8 byte range. Endpoints must lie on
  /// UTF-8 scalar boundaries; malformed sequences are rejected.
  String sourceTextForByteRange(int byteStart, int byteEnd) {
    _ensureOpen();
    final bytes = sourceBytes;
    checkUtf8Range(bytes, byteStart, byteEnd, name: 'source byte');
    return sliceUtf8(bytes, byteStart, byteEnd);
  }

  /// Searches the normalized text for [query] at or after normalized UTF-16
  /// offset [fromNormU16]. An empty query or a query past the text reports
  /// `found == false` with success.
  TextSearchResult search(String query, {int fromNormU16 = 0}) {
    _ensureOpen();
    _requireNonNegative(fromNormU16, 'fromNormU16');
    final queryPtr = allocUtf8(query, label: 'query');
    final out = calloc<QwvTextSearchResult>();
    try {
      gateSearchResult(out);
      final status = _native.textSearch(_pointer, queryPtr, fromNormU16, out);
      if (status != QwvStatus.ok) {
        _native.check(status, 'qwv_text_search', detail: 'query "$query"');
      }
      return TextSearchResult(
        found: out.ref.found != 0,
        normStartU16: out.ref.normStartU16,
        normEndU16: out.ref.normEndU16,
      );
    } finally {
      freeUtf8(queryPtr);
      calloc.free(out);
    }
  }

  /// Hit-tests page user space (points, `y` up). A miss reports
  /// [TextHitKind.none] with cluster and line `0xFFFFFFFF`.
  TextHit hitTest(double userX, double userY) {
    _ensureOpen();
    final out = calloc<QwvTextHit>();
    try {
      gateTextHit(out);
      _check(
        _native.textHitTest(_pointer, userX, userY, out),
        'qwv_text_hit_test',
      );
      return _hitFromNative(out.ref);
    } finally {
      calloc.free(out);
    }
  }

  /// Space-aware hit test through [mapping].
  TextHit hitTestSpace(
    TextMapping mapping,
    TextSpace space,
    double x,
    double y,
  ) {
    _ensureOpen();
    final out = calloc<QwvTextHit>();
    try {
      gateTextHit(out);
      _check(
        _native.textHitTestSpace(
          _pointer,
          mapping._pointer,
          space.value,
          x,
          y,
          out,
        ),
        'qwv_text_hit_test_space',
      );
      return _hitFromNative(out.ref);
    } finally {
      calloc.free(out);
    }
  }

  /// Selects the logical UTF-16 range `[anchorU16, focusU16)`, expanding to
  /// whole clusters. The selection is reversed when anchor > focus.
  TextSelection selectLogical(int anchorU16, int focusU16) {
    _ensureOpen();
    _requireNonNegative(anchorU16, 'anchorU16');
    _requireNonNegative(focusU16, 'focusU16');
    final out = calloc<Pointer<Void>>();
    try {
      final status = _native.textSelectLogical(
        _pointer,
        anchorU16,
        focusU16,
        out,
      );
      return _selectionFromStatus(status, out, 'qwv_text_select_logical');
    } finally {
      calloc.free(out);
    }
  }

  /// Selects the normalized UTF-16 range `[normAnchorU16, normFocusU16)`,
  /// mapping to logical clusters.
  TextSelection selectNormalized(int normAnchorU16, int normFocusU16) {
    _ensureOpen();
    _requireNonNegative(normAnchorU16, 'normAnchorU16');
    _requireNonNegative(normFocusU16, 'normFocusU16');
    final out = calloc<Pointer<Void>>();
    try {
      final status = _native.textSelectNormalized(
        _pointer,
        normAnchorU16,
        normFocusU16,
        out,
      );
      return _selectionFromStatus(status, out, 'qwv_text_select_normalized');
    } finally {
      calloc.free(out);
    }
  }

  /// Selects from two points in page user space. A start or end on blank space
  /// fails with [QwvStatus.unsupported] and no selection.
  TextSelection selectPoints(
    double anchorX,
    double anchorY,
    double focusX,
    double focusY,
  ) {
    _ensureOpen();
    final out = calloc<Pointer<Void>>();
    try {
      final status = _native.textSelectPoints(
        _pointer,
        anchorX,
        anchorY,
        focusX,
        focusY,
        out,
      );
      return _selectionFromStatus(status, out, 'qwv_text_select_points');
    } finally {
      calloc.free(out);
    }
  }

  /// Selects from two points expressed in [space] through [mapping].
  TextSelection selectPointsSpace(
    TextMapping mapping,
    TextSpace space,
    double anchorX,
    double anchorY,
    double focusX,
    double focusY,
  ) {
    _ensureOpen();
    final out = calloc<Pointer<Void>>();
    try {
      final status = _native.textSelectPointsSpace(
        _pointer,
        mapping._pointer,
        space.value,
        anchorX,
        anchorY,
        focusX,
        focusY,
        out,
      );
      return _selectionFromStatus(status, out, 'qwv_text_select_points_space');
    } finally {
      calloc.free(out);
    }
  }

  /// Closes the snapshot. Calling it twice is a no-op. Selections created
  /// from it remain valid.
  void close() {
    if (_closed) return;
    _native.textSnapshotClose(_pointer);
    _pointer = nullptr;
    _closed = true;
  }

  TextSelection _selectionFromStatus(
    int status,
    Pointer<Pointer<Void>> out,
    String operation,
  ) {
    final pointer = out.value;
    if (status != QwvStatus.ok) {
      if (pointer != nullptr) _native.textSelectionClose(pointer);
      _native.check(status, operation);
    }
    if (pointer == nullptr) {
      _native.check(QwvStatus.internal, operation);
    }
    return TextSelection._(_native, pointer);
  }

  void _check(int status, String operation) {
    _native.check(status, operation);
  }

  void _ensureOpen() {
    if (_closed) throw StateError('TextSnapshot is closed');
  }
}

void _requireNonNegative(int value, String name) {
  if (value < 0) {
    throw RangeError.value(value, name, 'must not be negative');
  }
}

void _requireRange(int start, int end, String name) {
  _requireNonNegative(start, '$name.start');
  _requireNonNegative(end, '$name.end');
  if (end < start) {
    throw RangeError('$name range end $end is before start $start');
  }
}

void _requireRangeWithin(int start, int end, int limit, String name) {
  _requireRange(start, end, name);
  if (end > limit) {
    throw RangeError('$name range end $end exceeds length $limit');
  }
}

void _copyQuadToNative(PdfQuad quad, QwvQuad target) {
  target
    ..x0 = quad.originX
    ..x1 = quad.advanceX
    ..x2 = quad.advanceUpX
    ..x3 = quad.upX
    ..y0 = quad.originY
    ..y1 = quad.advanceY
    ..y2 = quad.advanceUpY
    ..y3 = quad.upY;
}

PdfQuad _quadFromNative(QwvQuad quad) => PdfQuad(
  quad.x0,
  quad.y0,
  quad.x1,
  quad.y1,
  quad.x2,
  quad.y2,
  quad.x3,
  quad.y3,
);

PdfRect _rectFromNative(QwvRect rect) =>
    PdfRect(rect.x0, rect.y0, rect.x1, rect.y1);

TextHit _hitFromNative(QwvTextHit hit) => TextHit(
  kind: hit.kind,
  cluster: hit.cluster,
  line: hit.line,
  caretAfter: hit.caretAfter != 0,
  reversedDirection: hit.reversedDirection != 0,
  caretU16: hit.caretU16,
);
