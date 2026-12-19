// Library loading, ABI 3 version/layout gates and the direct FFI surface.
//
// The loader performs the version gate before resolving any structure-taking
// entry point: it loads the file, calls only `qwv_abi_version()`, and rejects
// any library whose reported ABI is not 3. There is no optional-symbol
// probing and no ABI 2 fallback path. Once the gate passes, every public
// `qwv_*` symbol is bound eagerly; a missing symbol is an explicit error.
import 'dart:ffi';
import 'dart:io';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'constants.dart';
import 'ffi_signatures.dart';
import 'ffi_types.dart';
import 'sha256.dart';

/// Base type for binding and native errors.
abstract class QuirewiseException implements Exception {
  String get message;

  @override
  String toString() => '$runtimeType: $message';
}

/// A native call returned a non-zero status.
class QuirewiseStatusException extends QuirewiseException {
  QuirewiseStatusException({
    required this.operation,
    required this.status,
    required this.statusName,
    this.detail,
  });

  final String operation;
  final int status;

  /// Stable lower-case token from `qwv_status_name()`.
  final String statusName;
  final String? detail;

  @override
  String get message => detail == null
      ? '$operation failed: $statusName ($status)'
      : '$operation failed: $statusName ($status): $detail';
}

/// No native library could be located.
class QuirewiseLibraryMissingException extends QuirewiseException {
  QuirewiseLibraryMissingException({
    this.path,
    this.searched = const <String>[],
  });

  final String? path;
  final List<String> searched;

  @override
  String get message => path != null
      ? 'Quirewise native library not found at $path '
            '(set QUIREWISE_DLL or pass the library path)'
      : 'Quirewise native library not found; set QUIREWISE_DLL to '
            'quirewise.dll (Windows x64) or libquirewise.so (Linux x64)'
            '${searched.isEmpty ? '' : '; searched: ${searched.join(', ')}'}';
}

/// The library file exists but could not be read or opened.
class QuirewiseLibraryLoadException extends QuirewiseException {
  QuirewiseLibraryLoadException({required this.path, required this.cause});

  final String path;
  final Object cause;

  @override
  String get message => 'cannot load Quirewise native library $path: $cause';
}

/// The library loaded but reports an ABI other than the required version.
///
/// The loader stops at `qwv_abi_version()` in this case: no other symbol is
/// resolved and no structure is read or written.
class QuirewiseIncompatibleLibraryException extends QuirewiseException {
  QuirewiseIncompatibleLibraryException({
    required this.path,
    required this.reportedAbi,
    required this.expectedAbi,
  });

  final String path;
  final int reportedAbi;
  final int expectedAbi;

  @override
  String get message =>
      'incompatible native library $path: qwv_abi_version() reported '
      'ABI $reportedAbi, this binding requires ABI $expectedAbi; '
      'install the matching native release, older libraries are not used '
      'as a fallback';
}

/// The library passed the version gate but lacks a required ABI 3 symbol.
class QuirewiseSymbolMissingException extends QuirewiseException {
  QuirewiseSymbolMissingException({required this.path, required this.symbol});

  final String path;
  final String symbol;

  @override
  String get message =>
      'native library $path reports ABI $qwvAbiVersion but does not export '
      '$symbol';
}

/// Dart-side structure layout does not match the frozen 64-bit ABI 3 layout.
class QuirewiseLayoutMismatchException extends QuirewiseException {
  QuirewiseLayoutMismatchException(this.details);

  final String details;

  @override
  String get message => 'Dart structure layout does not match ABI 3: $details';
}

/// A `PRINT` raster request exceeded the 150 dpi limit that applies when the
/// document's effective print permission is `reducedQuality`.
///
/// The request is refused before the native call; no pixels are allocated and
/// the document handle remains usable. `VIEW` requests and documents whose
/// effective permission is `allowed` (including an owner session) are not
/// limited.
class QuirewiseReducedQualityPrintException extends QuirewiseException {
  QuirewiseReducedQualityPrintException({
    required this.scale,
    required this.requestedDpi,
    required this.maxDpi,
  });

  /// Requested device pixels per display point.
  final double scale;

  /// Requested resolution (`scale * 72`).
  final double requestedDpi;

  /// Maximum permitted resolution (150 dpi).
  final double maxDpi;

  @override
  String get message =>
      'PRINT raster at ${requestedDpi.toStringAsFixed(1)} dpi '
      '(scale $scale) exceeds the reduced-quality limit of '
      '${maxDpi.toStringAsFixed(0)} dpi; use scale <= '
      '${(maxDpi / PrintPolicy.pointsPerInch).toStringAsFixed(6)} '
      '(150 dpi), or render with purpose VIEW';
}

/// Direct FFI bindings for one loaded shared library.
///
/// Construction performs the version gate, verifies the Dart structure layout
/// and binds all 86 public symbols. Application code normally uses
/// `QuirewiseDocument`; this class is public for low-level ABI checks and for
/// tests that deliberately pass malformed gates.
class QuirewiseNative {
  QuirewiseNative._(
    this.libraryPath,
    this.librarySha256,
    DynamicLibrary library,
  ) : _library = library {
    final sizes = _verifyLayout();
    structSizes = Map<String, int>.unmodifiable(sizes);
    // Step 1: resolve and call only the independent version entry.
    _fnAbiVersion = _bind(
      'qwv_abi_version',
      (lib) => lib.lookupFunction<AbiVersionN, AbiVersionD>('qwv_abi_version'),
    );
    final reported = _fnAbiVersion();
    if (reported != qwvAbiVersion) {
      throw QuirewiseIncompatibleLibraryException(
        path: libraryPath,
        reportedAbi: reported,
        expectedAbi: qwvAbiVersion,
      );
    }
    abiVersion = reported;
    // Step 2: scalar-only check, then the rest of the surface.
    _fnAbiCheck = _bind(
      'qwv_abi_check',
      (lib) => lib.lookupFunction<AbiCheckN, AbiCheckD>('qwv_abi_check'),
    );
    final check = _fnAbiCheck(qwvAbiVersion);
    if (check != QwvStatus.ok) {
      throw QuirewiseIncompatibleLibraryException(
        path: libraryPath,
        reportedAbi: reported,
        expectedAbi: qwvAbiVersion,
      );
    }
    _fnVersionString = _bind(
      'qwv_version_string',
      (lib) => lib.lookupFunction<VersionStringN, VersionStringD>(
        'qwv_version_string',
      ),
    );
    version = _fnVersionString().toDartString();
    _fnStatusName = _bind(
      'qwv_status_name',
      (lib) => lib.lookupFunction<StatusNameN, StatusNameD>('qwv_status_name'),
    );
    _fnCapabilities = _bind(
      'qwv_capabilities',
      (lib) =>
          lib.lookupFunction<CapabilitiesN, CapabilitiesD>('qwv_capabilities'),
    );
    capabilities = _fnCapabilities();
    _bindRemaining(library);
  }

  /// Loads and validates the native library.
  ///
  /// Resolution order: [libraryPath] when non-empty, then the `QUIREWISE_DLL`
  /// environment variable, then the platform file name next to the running
  /// executable, then the platform file name in the current directory. An
  /// explicitly supplied path is never replaced by another candidate; a
  /// library that fails the version gate is rejected immediately.
  static QuirewiseNative load({String? libraryPath}) {
    final explicit = libraryPath;
    final env = Platform.environment['QUIREWISE_DLL'];
    String? resolved;
    if (explicit != null && explicit.isNotEmpty) {
      resolved = File(explicit).absolute.path;
      if (!File(resolved).existsSync()) {
        throw QuirewiseLibraryMissingException(path: resolved);
      }
    } else if (env != null && env.isNotEmpty) {
      resolved = File(env).absolute.path;
      if (!File(resolved).existsSync()) {
        throw QuirewiseLibraryMissingException(path: resolved);
      }
    } else {
      final names = Platform.isWindows
          ? const <String>['quirewise.dll']
          : Platform.isMacOS
          ? const <String>['libquirewise.dylib']
          : const <String>['libquirewise.so'];
      final exeDir = File(Platform.resolvedExecutable).parent.path;
      final searched = <String>[];
      for (final name in names) {
        for (final candidate in <String>[
          '$exeDir${Platform.pathSeparator}$name',
          File(name).absolute.path,
        ]) {
          searched.add(candidate);
          if (File(candidate).existsSync()) {
            resolved = candidate;
            break;
          }
        }
        if (resolved != null) break;
      }
      if (resolved == null) {
        throw QuirewiseLibraryMissingException(searched: searched);
      }
    }

    final file = File(resolved);
    final Uint8List bytes;
    try {
      bytes = file.readAsBytesSync();
    } on FileSystemException catch (error) {
      throw QuirewiseLibraryLoadException(path: resolved, cause: error);
    }
    final DynamicLibrary library;
    try {
      library = DynamicLibrary.open(resolved);
    } on ArgumentError catch (error) {
      throw QuirewiseLibraryLoadException(path: resolved, cause: error);
    }
    return QuirewiseNative._(resolved, sha256Hex(bytes), library);
  }

  /// Absolute path of the loaded library file.
  final String libraryPath;

  /// Lower-case SHA-256 of the library file bytes read at load time.
  final String librarySha256;

  /// Reported `qwv_abi_version()`; always [qwvAbiVersion] after construction.
  late final int abiVersion;

  /// `qwv_version_string()`, for example `0.65.0`.
  late final String version;

  /// `qwv_capabilities()` bit mask.
  late final int capabilities;

  /// Verified Dart structure sizes (`name -> sizeof`), matching ABI 3 x64.
  late final Map<String, int> structSizes;

  final DynamicLibrary _library;

  /// Public symbols bound eagerly after the version gate (86 for ABI 3).
  static const List<String> publicSymbols = <String>[
    'qwv_abi_version',
    'qwv_version_string',
    'qwv_abi_check',
    'qwv_status_name',
    'qwv_capabilities',
    'qwv_font_options_init',
    'qwv_open_options_init',
    'qwv_open_document',
    'qwv_close',
    'qwv_document_bytes',
    'qwv_repair_count',
    'qwv_unlock',
    'qwv_lock_state',
    'qwv_set_font_options',
    'qwv_font_options',
    'qwv_refresh_fonts',
    'qwv_font_diagnostics',
    'qwv_font_diagnostics_free',
    'qwv_security_info',
    'qwv_metadata_info',
    'qwv_metadata_free',
    'qwv_page_count',
    'qwv_page_geometry',
    'qwv_view_preferences',
    'qwv_page_labels',
    'qwv_page_labels_free',
    'qwv_page_content_flags',
    'qwv_outline',
    'qwv_outline_free',
    'qwv_page_analysis',
    'qwv_text_snapshot_open',
    'qwv_text_snapshot_close',
    'qwv_text_info',
    'qwv_text_line_count',
    'qwv_text_line',
    'qwv_text_cluster_count',
    'qwv_text_cluster',
    'qwv_text_cluster_line',
    'qwv_text_line_cluster',
    'qwv_text_image_count',
    'qwv_text_image',
    'qwv_text_diagnostic_count',
    'qwv_text_diagnostic',
    'qwv_text_source_text',
    'qwv_text_source_utf16_units',
    'qwv_text_source_u16_to_byte',
    'qwv_text_source_byte_to_u16',
    'qwv_text_cluster_u16_range',
    'qwv_text_cluster_byte_range',
    'qwv_text_cluster_quad',
    'qwv_text_normalized_text',
    'qwv_text_normalized_utf16_units',
    'qwv_text_normalized_u16_to_byte',
    'qwv_text_normalized_byte_to_u16',
    'qwv_text_normalized_unit_span',
    'qwv_text_normalized_range_to_logical',
    'qwv_text_logical_range_to_normalized',
    'qwv_text_search',
    'qwv_text_hit_test',
    'qwv_text_select_logical',
    'qwv_text_select_normalized',
    'qwv_text_select_points',
    'qwv_text_selection_close',
    'qwv_text_selection_cluster_count',
    'qwv_text_selection_cluster',
    'qwv_text_selection_quad_count',
    'qwv_text_selection_quad',
    'qwv_text_selection_text',
    'qwv_text_selection_utf16_units',
    'qwv_text_selection_anchor_u16',
    'qwv_text_selection_focus_u16',
    'qwv_text_selection_start_u16',
    'qwv_text_selection_end_u16',
    'qwv_text_selection_reversed',
    'qwv_text_mapping_init',
    'qwv_text_mapping_point',
    'qwv_text_mapping_quad',
    'qwv_text_mapping_device_center_to_user',
    'qwv_text_hit_test_space',
    'qwv_text_select_points_space',
    'qwv_raster',
    'qwv_raster_free',
    'qwv_operation_open',
    'qwv_operation_cancel',
    'qwv_operation_state',
    'qwv_operation_release',
  ];

  /// Number of public symbols bound after the version gate.
  int get boundSymbolCount => publicSymbols.length;

  /// Public symbols bound eagerly after the version gate (86 for ABI 3).
  List<String> get boundSymbols => publicSymbols;

  /// True when [capabilities] contains every bit of [mask].
  bool hasCapability(int mask) => (capabilities & mask) == mask;

  /// Stable lower-case name of [status] from `qwv_status_name()`.
  String statusName(int status) => _fnStatusName(status).toDartString();

  /// Throws [QuirewiseStatusException] when [status] is not `ok`.
  void check(int status, String operation, {String? detail}) {
    if (status == QwvStatus.ok) return;
    throw QuirewiseStatusException(
      operation: operation,
      status: status,
      statusName: statusName(status),
      detail: detail,
    );
  }

  // -------------------------------------------------------------------------
  // Raw ABI surface. Pointers belong to the caller; the high-level API in
  // `document.dart` and `text.dart` owns allocation and lifetime.

  int abiCheck(int expectedAbi) => _fnAbiCheck(expectedAbi);

  void fontOptionsInit(Pointer<QwvFontOptions> options) =>
      _fnFontOptionsInit(options);

  void openOptionsInit(Pointer<QwvOpenOptions> options) =>
      _fnOpenOptionsInit(options);

  int openDocument(
    Pointer<Utf8> path,
    Pointer<QwvOpenOptions> options,
    Pointer<Pointer<Void>> outDoc,
  ) => _fnOpenDocument(path, options, outDoc);

  void close(Pointer<Void> doc) => _fnClose(doc);

  int documentBytes(Pointer<Void> doc) => _fnDocumentBytes(doc);

  int repairCount(Pointer<Void> doc) => _fnRepairCount(doc);

  int unlock(Pointer<Void> doc, Pointer<Utf8> password) =>
      _fnUnlock(doc, password);

  int lockState(Pointer<Void> doc) => _fnLockState(doc);

  int setFontOptions(Pointer<Void> doc, Pointer<QwvFontOptions> options) =>
      _fnSetFontOptions(doc, options);

  int fontOptions(Pointer<Void> doc, Pointer<QwvFontOptions> outOptions) =>
      _fnFontOptions(doc, outOptions);

  int refreshFonts(Pointer<Void> doc) => _fnRefreshFonts(doc);

  int fontDiagnostics(
    Pointer<Void> doc,
    int page,
    Pointer<Pointer<QwvFontDiagnostic>> outItems,
    Pointer<UintPtr> outCount,
  ) => _fnFontDiagnostics(doc, page, outItems, outCount);

  void fontDiagnosticsFree(Pointer<QwvFontDiagnostic> items, int count) =>
      _fnFontDiagnosticsFree(items, count);

  int securityInfo(Pointer<Void> doc, Pointer<QwvSecurityInfo> outInfo) =>
      _fnSecurityInfo(doc, outInfo);

  int metadataInfo(Pointer<Void> doc, Pointer<QwvMetadataInfo> outInfo) =>
      _fnMetadataInfo(doc, outInfo);

  void metadataFree(Pointer<QwvMetadataInfo> info) => _fnMetadataFree(info);

  int pageCount(Pointer<Void> doc, Pointer<UintPtr> outCount) =>
      _fnPageCount(doc, outCount);

  int pageGeometry(
    Pointer<Void> doc,
    int index,
    Pointer<QwvPageInfo> outInfo,
  ) => _fnPageGeometry(doc, index, outInfo);

  int viewPreferences(
    Pointer<Void> doc,
    Pointer<QwvViewPreferences> outPrefs,
  ) => _fnViewPreferences(doc, outPrefs);

  int pageLabels(
    Pointer<Void> doc,
    Pointer<Pointer<QwvPageLabelRange>> outRanges,
    Pointer<UintPtr> outCount,
  ) => _fnPageLabels(doc, outRanges, outCount);

  void pageLabelsFree(Pointer<QwvPageLabelRange> ranges, int count) =>
      _fnPageLabelsFree(ranges, count);

  int pageContentFlags(
    Pointer<Void> doc,
    int index,
    Pointer<QwvPageContentFlags> outFlags,
  ) => _fnPageContentFlags(doc, index, outFlags);

  int outline(
    Pointer<Void> doc,
    Pointer<Pointer<QwvOutlineEntry>> outEntries,
    Pointer<UintPtr> outCount,
  ) => _fnOutline(doc, outEntries, outCount);

  void outlineFree(Pointer<QwvOutlineEntry> entries, int count) =>
      _fnOutlineFree(entries, count);

  int pageAnalysis(
    Pointer<Void> doc,
    int index,
    Pointer<QwvPageAnalysis> outAnalysis,
  ) => _fnPageAnalysis(doc, index, outAnalysis);

  int textSnapshotOpen(
    Pointer<Void> doc,
    int page,
    int flags,
    Pointer<Pointer<Void>> outSnapshot,
  ) => _fnTextSnapshotOpen(doc, page, flags, outSnapshot);

  void textSnapshotClose(Pointer<Void> snapshot) =>
      _fnTextSnapshotClose(snapshot);

  int textInfo(Pointer<Void> snapshot, Pointer<QwvTextInfo> outInfo) =>
      _fnTextInfo(snapshot, outInfo);

  int textLineCount(Pointer<Void> snapshot) => _fnTextLineCount(snapshot);

  int textLine(
    Pointer<Void> snapshot,
    int index,
    Pointer<QwvTextLine> outLine,
  ) => _fnTextLine(snapshot, index, outLine);

  int textClusterCount(Pointer<Void> snapshot) => _fnTextClusterCount(snapshot);

  int textCluster(
    Pointer<Void> snapshot,
    int index,
    Pointer<QwvTextCluster> outCluster,
  ) => _fnTextCluster(snapshot, index, outCluster);

  int textClusterLine(Pointer<Void> snapshot, int cluster) =>
      _fnTextClusterLine(snapshot, cluster);

  int textLineCluster(Pointer<Void> snapshot, int line, int ordinal) =>
      _fnTextLineCluster(snapshot, line, ordinal);

  int textImageCount(Pointer<Void> snapshot) => _fnTextImageCount(snapshot);

  int textImage(
    Pointer<Void> snapshot,
    int index,
    Pointer<QwvImageInfo> outImage,
  ) => _fnTextImage(snapshot, index, outImage);

  int textDiagnosticCount(Pointer<Void> snapshot) =>
      _fnTextDiagnosticCount(snapshot);

  int textDiagnostic(
    Pointer<Void> snapshot,
    int index,
    Pointer<QwvDiagnostic> outDiagnostic,
  ) => _fnTextDiagnostic(snapshot, index, outDiagnostic);

  Pointer<Utf8> textSourceText(
    Pointer<Void> snapshot,
    Pointer<UintPtr> outBytes,
  ) => _fnTextSourceText(snapshot, outBytes);

  int textSourceUtf16Units(Pointer<Void> snapshot) =>
      _fnTextSourceUtf16Units(snapshot);

  int textSourceU16ToByte(
    Pointer<Void> snapshot,
    int u16,
    Pointer<UintPtr> outByte,
  ) => _fnTextSourceU16ToByte(snapshot, u16, outByte);

  int textSourceByteToU16(
    Pointer<Void> snapshot,
    int byte,
    Pointer<UintPtr> outU16,
  ) => _fnTextSourceByteToU16(snapshot, byte, outU16);

  int textClusterU16Range(
    Pointer<Void> snapshot,
    int cluster,
    Pointer<UintPtr> outStart,
    Pointer<UintPtr> outEnd,
  ) => _fnTextClusterU16Range(snapshot, cluster, outStart, outEnd);

  int textClusterByteRange(
    Pointer<Void> snapshot,
    int cluster,
    Pointer<UintPtr> outStart,
    Pointer<UintPtr> outEnd,
  ) => _fnTextClusterByteRange(snapshot, cluster, outStart, outEnd);

  int textClusterQuad(
    Pointer<Void> snapshot,
    int cluster,
    Pointer<QwvQuad> outQuad,
  ) => _fnTextClusterQuad(snapshot, cluster, outQuad);

  Pointer<Utf8> textNormalizedText(
    Pointer<Void> snapshot,
    Pointer<UintPtr> outBytes,
  ) => _fnTextNormalizedText(snapshot, outBytes);

  int textNormalizedUtf16Units(Pointer<Void> snapshot) =>
      _fnTextNormalizedUtf16Units(snapshot);

  int textNormalizedU16ToByte(
    Pointer<Void> snapshot,
    int u16,
    Pointer<UintPtr> outByte,
  ) => _fnTextNormalizedU16ToByte(snapshot, u16, outByte);

  int textNormalizedByteToU16(
    Pointer<Void> snapshot,
    int byte,
    Pointer<UintPtr> outU16,
  ) => _fnTextNormalizedByteToU16(snapshot, byte, outU16);

  int textNormalizedUnitSpan(
    Pointer<Void> snapshot,
    int unit,
    Pointer<UintPtr> outLogicalStart,
    Pointer<UintPtr> outLogicalEnd,
  ) =>
      _fnTextNormalizedUnitSpan(snapshot, unit, outLogicalStart, outLogicalEnd);

  int textNormalizedRangeToLogical(
    Pointer<Void> snapshot,
    int normStart,
    int normEnd,
    Pointer<UintPtr> outLogicalStart,
    Pointer<UintPtr> outLogicalEnd,
  ) => _fnTextNormalizedRangeToLogical(
    snapshot,
    normStart,
    normEnd,
    outLogicalStart,
    outLogicalEnd,
  );

  int textLogicalRangeToNormalized(
    Pointer<Void> snapshot,
    int logicalStart,
    int logicalEnd,
    Pointer<UintPtr> outNormStart,
    Pointer<UintPtr> outNormEnd,
  ) => _fnTextLogicalRangeToNormalized(
    snapshot,
    logicalStart,
    logicalEnd,
    outNormStart,
    outNormEnd,
  );

  int textSearch(
    Pointer<Void> snapshot,
    Pointer<Utf8> query,
    int fromNormU16,
    Pointer<QwvTextSearchResult> outResult,
  ) => _fnTextSearch(snapshot, query, fromNormU16, outResult);

  int textHitTest(
    Pointer<Void> snapshot,
    double userX,
    double userY,
    Pointer<QwvTextHit> outHit,
  ) => _fnTextHitTest(snapshot, userX, userY, outHit);

  int textSelectLogical(
    Pointer<Void> snapshot,
    int anchorU16,
    int focusU16,
    Pointer<Pointer<Void>> outSelection,
  ) => _fnTextSelectLogical(snapshot, anchorU16, focusU16, outSelection);

  int textSelectNormalized(
    Pointer<Void> snapshot,
    int normAnchorU16,
    int normFocusU16,
    Pointer<Pointer<Void>> outSelection,
  ) => _fnTextSelectNormalized(
    snapshot,
    normAnchorU16,
    normFocusU16,
    outSelection,
  );

  int textSelectPoints(
    Pointer<Void> snapshot,
    double anchorX,
    double anchorY,
    double focusX,
    double focusY,
    Pointer<Pointer<Void>> outSelection,
  ) => _fnTextSelectPoints(
    snapshot,
    anchorX,
    anchorY,
    focusX,
    focusY,
    outSelection,
  );

  void textSelectionClose(Pointer<Void> selection) =>
      _fnTextSelectionClose(selection);

  int textSelectionClusterCount(Pointer<Void> selection) =>
      _fnTextSelectionClusterCount(selection);

  int textSelectionCluster(
    Pointer<Void> selection,
    int index,
    Pointer<Uint32> outCluster,
  ) => _fnTextSelectionCluster(selection, index, outCluster);

  int textSelectionQuadCount(Pointer<Void> selection) =>
      _fnTextSelectionQuadCount(selection);

  int textSelectionQuad(
    Pointer<Void> selection,
    int index,
    Pointer<QwvQuad> outQuad,
  ) => _fnTextSelectionQuad(selection, index, outQuad);

  Pointer<Utf8> textSelectionText(
    Pointer<Void> selection,
    Pointer<UintPtr> outBytes,
  ) => _fnTextSelectionText(selection, outBytes);

  int textSelectionUtf16Units(Pointer<Void> selection) =>
      _fnTextSelectionUtf16Units(selection);

  int textSelectionAnchorU16(Pointer<Void> selection) =>
      _fnTextSelectionAnchorU16(selection);

  int textSelectionFocusU16(Pointer<Void> selection) =>
      _fnTextSelectionFocusU16(selection);

  int textSelectionStartU16(Pointer<Void> selection) =>
      _fnTextSelectionStartU16(selection);

  int textSelectionEndU16(Pointer<Void> selection) =>
      _fnTextSelectionEndU16(selection);

  int textSelectionReversed(Pointer<Void> selection) =>
      _fnTextSelectionReversed(selection);

  int textMappingInit(
    Pointer<QwvPageInfo> pageInfo,
    Pointer<QwvRect> viewport,
    double scale,
    int mirrorX,
    int mirrorY,
    Pointer<QwvTextMapping> outMapping,
  ) => _fnTextMappingInit(
    pageInfo,
    viewport,
    scale,
    mirrorX,
    mirrorY,
    outMapping,
  );

  int textMappingPoint(
    Pointer<QwvTextMapping> mapping,
    int fromSpace,
    double x,
    double y,
    int toSpace,
    Pointer<Double> outX,
    Pointer<Double> outY,
  ) => _fnTextMappingPoint(mapping, fromSpace, x, y, toSpace, outX, outY);

  int textMappingQuad(
    Pointer<QwvTextMapping> mapping,
    int fromSpace,
    Pointer<QwvQuad> quad,
    int toSpace,
    Pointer<QwvQuad> outQuad,
  ) => _fnTextMappingQuad(mapping, fromSpace, quad, toSpace, outQuad);

  int textMappingDeviceCenterToUser(
    Pointer<QwvTextMapping> mapping,
    int px,
    int py,
    Pointer<Double> outX,
    Pointer<Double> outY,
  ) => _fnTextMappingDeviceCenterToUser(mapping, px, py, outX, outY);

  int textHitTestSpace(
    Pointer<Void> snapshot,
    Pointer<QwvTextMapping> mapping,
    int space,
    double x,
    double y,
    Pointer<QwvTextHit> outHit,
  ) => _fnTextHitTestSpace(snapshot, mapping, space, x, y, outHit);

  int textSelectPointsSpace(
    Pointer<Void> snapshot,
    Pointer<QwvTextMapping> mapping,
    int space,
    double anchorX,
    double anchorY,
    double focusX,
    double focusY,
    Pointer<Pointer<Void>> outSelection,
  ) => _fnTextSelectPointsSpace(
    snapshot,
    mapping,
    space,
    anchorX,
    anchorY,
    focusX,
    focusY,
    outSelection,
  );

  int raster(
    Pointer<Void> doc,
    int page,
    Pointer<QwvRasterRequest> request,
    Pointer<QwvRasterReport> outReport,
  ) => _fnRaster(doc, page, request, outReport);

  void rasterFree(Pointer<QwvRasterReport> report) => _fnRasterFree(report);

  int operationOpen(Pointer<Uint64> outOperationId) =>
      _fnOperationOpen(outOperationId);

  int operationCancel(int operationId) => _fnOperationCancel(operationId);

  int operationState(
    int operationId,
    Pointer<Int32> outState,
    Pointer<Int32> outStatus,
  ) => _fnOperationState(operationId, outState, outStatus);

  int operationRelease(int operationId) => _fnOperationRelease(operationId);

  // -------------------------------------------------------------------------
  // Eager binding.

  static Map<String, int> _verifyLayout() {
    try {
      return verifyAbi3Layout();
    } on QwvLayoutMismatch catch (error) {
      throw QuirewiseLayoutMismatchException(error.details);
    }
  }

  void _bindRemaining(DynamicLibrary library) {
    _fnFontOptionsInit = _bind(
      'qwv_font_options_init',
      (lib) => lib.lookupFunction<FontOptionsInitN, FontOptionsInitD>(
        'qwv_font_options_init',
      ),
    );
    _fnOpenOptionsInit = _bind(
      'qwv_open_options_init',
      (lib) => lib.lookupFunction<OpenOptionsInitN, OpenOptionsInitD>(
        'qwv_open_options_init',
      ),
    );
    _fnOpenDocument = _bind(
      'qwv_open_document',
      (lib) => lib.lookupFunction<OpenN, OpenD>('qwv_open_document'),
    );
    _fnClose = _bind(
      'qwv_close',
      (lib) => lib.lookupFunction<CloseN, CloseD>('qwv_close'),
    );
    _fnDocumentBytes = _bind(
      'qwv_document_bytes',
      (lib) =>
          lib.lookupFunction<VoidToSizeN, VoidToSizeD>('qwv_document_bytes'),
    );
    _fnRepairCount = _bind(
      'qwv_repair_count',
      (lib) => lib.lookupFunction<VoidToSizeN, VoidToSizeD>('qwv_repair_count'),
    );
    _fnUnlock = _bind(
      'qwv_unlock',
      (lib) => lib.lookupFunction<UnlockN, UnlockD>('qwv_unlock'),
    );
    _fnLockState = _bind(
      'qwv_lock_state',
      (lib) => lib.lookupFunction<LockStateN, LockStateD>('qwv_lock_state'),
    );
    _fnSetFontOptions = _bind(
      'qwv_set_font_options',
      (lib) => lib.lookupFunction<SetFontOptionsN, SetFontOptionsD>(
        'qwv_set_font_options',
      ),
    );
    _fnFontOptions = _bind(
      'qwv_font_options',
      (lib) =>
          lib.lookupFunction<FontOptionsN, FontOptionsD>('qwv_font_options'),
    );
    _fnRefreshFonts = _bind(
      'qwv_refresh_fonts',
      (lib) =>
          lib.lookupFunction<RefreshFontsN, RefreshFontsD>('qwv_refresh_fonts'),
    );
    _fnFontDiagnostics = _bind(
      'qwv_font_diagnostics',
      (lib) => lib.lookupFunction<FontDiagnosticsN, FontDiagnosticsD>(
        'qwv_font_diagnostics',
      ),
    );
    _fnFontDiagnosticsFree = _bind(
      'qwv_font_diagnostics_free',
      (lib) => lib.lookupFunction<FontDiagnosticsFreeN, FontDiagnosticsFreeD>(
        'qwv_font_diagnostics_free',
      ),
    );
    _fnSecurityInfo = _bind(
      'qwv_security_info',
      (lib) =>
          lib.lookupFunction<SecurityInfoN, SecurityInfoD>('qwv_security_info'),
    );
    _fnMetadataInfo = _bind(
      'qwv_metadata_info',
      (lib) =>
          lib.lookupFunction<MetadataInfoN, MetadataInfoD>('qwv_metadata_info'),
    );
    _fnMetadataFree = _bind(
      'qwv_metadata_free',
      (lib) =>
          lib.lookupFunction<MetadataFreeN, MetadataFreeD>('qwv_metadata_free'),
    );
    _fnPageCount = _bind(
      'qwv_page_count',
      (lib) => lib.lookupFunction<PageCountN, PageCountD>('qwv_page_count'),
    );
    _fnPageGeometry = _bind(
      'qwv_page_geometry',
      (lib) =>
          lib.lookupFunction<PageGeometryN, PageGeometryD>('qwv_page_geometry'),
    );
    _fnViewPreferences = _bind(
      'qwv_view_preferences',
      (lib) => lib.lookupFunction<ViewPreferencesN, ViewPreferencesD>(
        'qwv_view_preferences',
      ),
    );
    _fnPageLabels = _bind(
      'qwv_page_labels',
      (lib) => lib.lookupFunction<PageLabelsN, PageLabelsD>('qwv_page_labels'),
    );
    _fnPageLabelsFree = _bind(
      'qwv_page_labels_free',
      (lib) => lib.lookupFunction<FreeLabelRangeN, FreeLabelRangeD>(
        'qwv_page_labels_free',
      ),
    );
    _fnPageContentFlags = _bind(
      'qwv_page_content_flags',
      (lib) => lib.lookupFunction<ContentFlagsN, ContentFlagsD>(
        'qwv_page_content_flags',
      ),
    );
    _fnOutline = _bind(
      'qwv_outline',
      (lib) => lib.lookupFunction<OutlineN, OutlineD>('qwv_outline'),
    );
    _fnOutlineFree = _bind(
      'qwv_outline_free',
      (lib) =>
          lib.lookupFunction<FreeOutlineN, FreeOutlineD>('qwv_outline_free'),
    );
    _fnPageAnalysis = _bind(
      'qwv_page_analysis',
      (lib) =>
          lib.lookupFunction<PageAnalysisN, PageAnalysisD>('qwv_page_analysis'),
    );
    _fnTextSnapshotOpen = _bind(
      'qwv_text_snapshot_open',
      (lib) => lib.lookupFunction<SnapshotOpenN, SnapshotOpenD>(
        'qwv_text_snapshot_open',
      ),
    );
    _fnTextSnapshotClose = _bind(
      'qwv_text_snapshot_close',
      (lib) => lib.lookupFunction<CloseN, CloseD>('qwv_text_snapshot_close'),
    );
    _fnTextInfo = _bind(
      'qwv_text_info',
      (lib) => lib.lookupFunction<TextInfoN, TextInfoD>('qwv_text_info'),
    );
    _fnTextLineCount = _bind(
      'qwv_text_line_count',
      (lib) => lib.lookupFunction<CountFromSnapN, CountFromSnapD>(
        'qwv_text_line_count',
      ),
    );
    _fnTextLine = _bind(
      'qwv_text_line',
      (lib) => lib.lookupFunction<TextLineN, TextLineD>('qwv_text_line'),
    );
    _fnTextClusterCount = _bind(
      'qwv_text_cluster_count',
      (lib) => lib.lookupFunction<CountFromSnapN, CountFromSnapD>(
        'qwv_text_cluster_count',
      ),
    );
    _fnTextCluster = _bind(
      'qwv_text_cluster',
      (lib) =>
          lib.lookupFunction<TextClusterN, TextClusterD>('qwv_text_cluster'),
    );
    _fnTextClusterLine = _bind(
      'qwv_text_cluster_line',
      (lib) => lib.lookupFunction<ClusterLineN, ClusterLineD>(
        'qwv_text_cluster_line',
      ),
    );
    _fnTextLineCluster = _bind(
      'qwv_text_line_cluster',
      (lib) => lib.lookupFunction<LineClusterN, LineClusterD>(
        'qwv_text_line_cluster',
      ),
    );
    _fnTextImageCount = _bind(
      'qwv_text_image_count',
      (lib) => lib.lookupFunction<CountFromSnapN, CountFromSnapD>(
        'qwv_text_image_count',
      ),
    );
    _fnTextImage = _bind(
      'qwv_text_image',
      (lib) => lib.lookupFunction<TextImageN, TextImageD>('qwv_text_image'),
    );
    _fnTextDiagnosticCount = _bind(
      'qwv_text_diagnostic_count',
      (lib) => lib.lookupFunction<CountFromSnapN, CountFromSnapD>(
        'qwv_text_diagnostic_count',
      ),
    );
    _fnTextDiagnostic = _bind(
      'qwv_text_diagnostic',
      (lib) => lib.lookupFunction<TextDiagnosticN, TextDiagnosticD>(
        'qwv_text_diagnostic',
      ),
    );
    _fnTextSourceText = _bind(
      'qwv_text_source_text',
      (lib) => lib.lookupFunction<TextPtrN, TextPtrD>('qwv_text_source_text'),
    );
    _fnTextSourceUtf16Units = _bind(
      'qwv_text_source_utf16_units',
      (lib) => lib.lookupFunction<SizeFromSnapN, SizeFromSnapD>(
        'qwv_text_source_utf16_units',
      ),
    );
    _fnTextSourceU16ToByte = _bind(
      'qwv_text_source_u16_to_byte',
      (lib) => lib.lookupFunction<SnapSizeToSizeN, SnapSizeToSizeD>(
        'qwv_text_source_u16_to_byte',
      ),
    );
    _fnTextSourceByteToU16 = _bind(
      'qwv_text_source_byte_to_u16',
      (lib) => lib.lookupFunction<SnapSizeToSizeN, SnapSizeToSizeD>(
        'qwv_text_source_byte_to_u16',
      ),
    );
    _fnTextClusterU16Range = _bind(
      'qwv_text_cluster_u16_range',
      (lib) => lib.lookupFunction<ClusterRangeN, ClusterRangeD>(
        'qwv_text_cluster_u16_range',
      ),
    );
    _fnTextClusterByteRange = _bind(
      'qwv_text_cluster_byte_range',
      (lib) => lib.lookupFunction<ClusterRangeN, ClusterRangeD>(
        'qwv_text_cluster_byte_range',
      ),
    );
    _fnTextClusterQuad = _bind(
      'qwv_text_cluster_quad',
      (lib) => lib.lookupFunction<ClusterQuadN, ClusterQuadD>(
        'qwv_text_cluster_quad',
      ),
    );
    _fnTextNormalizedText = _bind(
      'qwv_text_normalized_text',
      (lib) =>
          lib.lookupFunction<TextPtrN, TextPtrD>('qwv_text_normalized_text'),
    );
    _fnTextNormalizedUtf16Units = _bind(
      'qwv_text_normalized_utf16_units',
      (lib) => lib.lookupFunction<SizeFromSnapN, SizeFromSnapD>(
        'qwv_text_normalized_utf16_units',
      ),
    );
    _fnTextNormalizedU16ToByte = _bind(
      'qwv_text_normalized_u16_to_byte',
      (lib) => lib.lookupFunction<SnapSizeToSizeN, SnapSizeToSizeD>(
        'qwv_text_normalized_u16_to_byte',
      ),
    );
    _fnTextNormalizedByteToU16 = _bind(
      'qwv_text_normalized_byte_to_u16',
      (lib) => lib.lookupFunction<SnapSizeToSizeN, SnapSizeToSizeD>(
        'qwv_text_normalized_byte_to_u16',
      ),
    );
    _fnTextNormalizedUnitSpan = _bind(
      'qwv_text_normalized_unit_span',
      (lib) => lib.lookupFunction<UnitSpanN, UnitSpanD>(
        'qwv_text_normalized_unit_span',
      ),
    );
    _fnTextNormalizedRangeToLogical = _bind(
      'qwv_text_normalized_range_to_logical',
      (lib) => lib.lookupFunction<RangeToRangeN, RangeToRangeD>(
        'qwv_text_normalized_range_to_logical',
      ),
    );
    _fnTextLogicalRangeToNormalized = _bind(
      'qwv_text_logical_range_to_normalized',
      (lib) => lib.lookupFunction<RangeToRangeN, RangeToRangeD>(
        'qwv_text_logical_range_to_normalized',
      ),
    );
    _fnTextSearch = _bind(
      'qwv_text_search',
      (lib) => lib.lookupFunction<SearchN, SearchD>('qwv_text_search'),
    );
    _fnTextHitTest = _bind(
      'qwv_text_hit_test',
      (lib) => lib.lookupFunction<HitTestN, HitTestD>('qwv_text_hit_test'),
    );
    _fnTextSelectLogical = _bind(
      'qwv_text_select_logical',
      (lib) =>
          lib.lookupFunction<Select2N, Select2D>('qwv_text_select_logical'),
    );
    _fnTextSelectNormalized = _bind(
      'qwv_text_select_normalized',
      (lib) =>
          lib.lookupFunction<Select2N, Select2D>('qwv_text_select_normalized'),
    );
    _fnTextSelectPoints = _bind(
      'qwv_text_select_points',
      (lib) => lib.lookupFunction<SelectPointsN, SelectPointsD>(
        'qwv_text_select_points',
      ),
    );
    _fnTextSelectionClose = _bind(
      'qwv_text_selection_close',
      (lib) => lib.lookupFunction<CloseN, CloseD>('qwv_text_selection_close'),
    );
    _fnTextSelectionClusterCount = _bind(
      'qwv_text_selection_cluster_count',
      (lib) => lib.lookupFunction<CountFromSnapN, CountFromSnapD>(
        'qwv_text_selection_cluster_count',
      ),
    );
    _fnTextSelectionCluster = _bind(
      'qwv_text_selection_cluster',
      (lib) => lib.lookupFunction<SelectionClusterN, SelectionClusterD>(
        'qwv_text_selection_cluster',
      ),
    );
    _fnTextSelectionQuadCount = _bind(
      'qwv_text_selection_quad_count',
      (lib) => lib.lookupFunction<CountFromSnapN, CountFromSnapD>(
        'qwv_text_selection_quad_count',
      ),
    );
    _fnTextSelectionQuad = _bind(
      'qwv_text_selection_quad',
      (lib) => lib.lookupFunction<SelectionQuadN, SelectionQuadD>(
        'qwv_text_selection_quad',
      ),
    );
    _fnTextSelectionText = _bind(
      'qwv_text_selection_text',
      (lib) =>
          lib.lookupFunction<TextPtrN, TextPtrD>('qwv_text_selection_text'),
    );
    _fnTextSelectionUtf16Units = _bind(
      'qwv_text_selection_utf16_units',
      (lib) => lib.lookupFunction<SizeFromSnapN, SizeFromSnapD>(
        'qwv_text_selection_utf16_units',
      ),
    );
    _fnTextSelectionAnchorU16 = _bind(
      'qwv_text_selection_anchor_u16',
      (lib) => lib.lookupFunction<SizeFromSnapN, SizeFromSnapD>(
        'qwv_text_selection_anchor_u16',
      ),
    );
    _fnTextSelectionFocusU16 = _bind(
      'qwv_text_selection_focus_u16',
      (lib) => lib.lookupFunction<SizeFromSnapN, SizeFromSnapD>(
        'qwv_text_selection_focus_u16',
      ),
    );
    _fnTextSelectionStartU16 = _bind(
      'qwv_text_selection_start_u16',
      (lib) => lib.lookupFunction<SizeFromSnapN, SizeFromSnapD>(
        'qwv_text_selection_start_u16',
      ),
    );
    _fnTextSelectionEndU16 = _bind(
      'qwv_text_selection_end_u16',
      (lib) => lib.lookupFunction<SizeFromSnapN, SizeFromSnapD>(
        'qwv_text_selection_end_u16',
      ),
    );
    _fnTextSelectionReversed = _bind(
      'qwv_text_selection_reversed',
      (lib) => lib.lookupFunction<ReversedN, ReversedD>(
        'qwv_text_selection_reversed',
      ),
    );
    _fnTextMappingInit = _bind(
      'qwv_text_mapping_init',
      (lib) => lib.lookupFunction<MappingInitN, MappingInitD>(
        'qwv_text_mapping_init',
      ),
    );
    _fnTextMappingPoint = _bind(
      'qwv_text_mapping_point',
      (lib) => lib.lookupFunction<MappingPointN, MappingPointD>(
        'qwv_text_mapping_point',
      ),
    );
    _fnTextMappingQuad = _bind(
      'qwv_text_mapping_quad',
      (lib) => lib.lookupFunction<MappingQuadN, MappingQuadD>(
        'qwv_text_mapping_quad',
      ),
    );
    _fnTextMappingDeviceCenterToUser = _bind(
      'qwv_text_mapping_device_center_to_user',
      (lib) => lib.lookupFunction<DeviceCenterN, DeviceCenterD>(
        'qwv_text_mapping_device_center_to_user',
      ),
    );
    _fnTextHitTestSpace = _bind(
      'qwv_text_hit_test_space',
      (lib) =>
          lib.lookupFunction<HitSpaceN, HitSpaceD>('qwv_text_hit_test_space'),
    );
    _fnTextSelectPointsSpace = _bind(
      'qwv_text_select_points_space',
      (lib) => lib.lookupFunction<SelectSpaceN, SelectSpaceD>(
        'qwv_text_select_points_space',
      ),
    );
    _fnRaster = _bind(
      'qwv_raster',
      (lib) => lib.lookupFunction<RasterN, RasterD>('qwv_raster'),
    );
    _fnRasterFree = _bind(
      'qwv_raster_free',
      (lib) => lib.lookupFunction<RasterFreeN, RasterFreeD>('qwv_raster_free'),
    );
    _fnOperationOpen = _bind(
      'qwv_operation_open',
      (lib) => lib.lookupFunction<OpOpenN, OpOpenD>('qwv_operation_open'),
    );
    _fnOperationCancel = _bind(
      'qwv_operation_cancel',
      (lib) => lib.lookupFunction<OpCancelN, OpCancelD>('qwv_operation_cancel'),
    );
    _fnOperationState = _bind(
      'qwv_operation_state',
      (lib) => lib.lookupFunction<OpStateN, OpStateD>('qwv_operation_state'),
    );
    _fnOperationRelease = _bind(
      'qwv_operation_release',
      (lib) =>
          lib.lookupFunction<OpReleaseN, OpReleaseD>('qwv_operation_release'),
    );
  }

  T _bind<T>(String name, T Function(DynamicLibrary library) lookup) {
    try {
      return lookup(_library);
    } on ArgumentError {
      throw QuirewiseSymbolMissingException(path: libraryPath, symbol: name);
    }
  }

  // Bound function pointers.
  late final AbiVersionD _fnAbiVersion;
  late final AbiCheckD _fnAbiCheck;
  late final VersionStringD _fnVersionString;
  late final StatusNameD _fnStatusName;
  late final CapabilitiesD _fnCapabilities;
  late final FontOptionsInitD _fnFontOptionsInit;
  late final OpenOptionsInitD _fnOpenOptionsInit;
  late final OpenD _fnOpenDocument;
  late final CloseD _fnClose;
  late final VoidToSizeD _fnDocumentBytes;
  late final VoidToSizeD _fnRepairCount;
  late final UnlockD _fnUnlock;
  late final LockStateD _fnLockState;
  late final SetFontOptionsD _fnSetFontOptions;
  late final FontOptionsD _fnFontOptions;
  late final RefreshFontsD _fnRefreshFonts;
  late final FontDiagnosticsD _fnFontDiagnostics;
  late final FontDiagnosticsFreeD _fnFontDiagnosticsFree;
  late final SecurityInfoD _fnSecurityInfo;
  late final MetadataInfoD _fnMetadataInfo;
  late final MetadataFreeD _fnMetadataFree;
  late final PageCountD _fnPageCount;
  late final PageGeometryD _fnPageGeometry;
  late final ViewPreferencesD _fnViewPreferences;
  late final PageLabelsD _fnPageLabels;
  late final FreeLabelRangeD _fnPageLabelsFree;
  late final ContentFlagsD _fnPageContentFlags;
  late final OutlineD _fnOutline;
  late final FreeOutlineD _fnOutlineFree;
  late final PageAnalysisD _fnPageAnalysis;
  late final SnapshotOpenD _fnTextSnapshotOpen;
  late final CloseD _fnTextSnapshotClose;
  late final TextInfoD _fnTextInfo;
  late final CountFromSnapD _fnTextLineCount;
  late final TextLineD _fnTextLine;
  late final CountFromSnapD _fnTextClusterCount;
  late final TextClusterD _fnTextCluster;
  late final ClusterLineD _fnTextClusterLine;
  late final LineClusterD _fnTextLineCluster;
  late final CountFromSnapD _fnTextImageCount;
  late final TextImageD _fnTextImage;
  late final CountFromSnapD _fnTextDiagnosticCount;
  late final TextDiagnosticD _fnTextDiagnostic;
  late final TextPtrD _fnTextSourceText;
  late final SizeFromSnapD _fnTextSourceUtf16Units;
  late final SnapSizeToSizeD _fnTextSourceU16ToByte;
  late final SnapSizeToSizeD _fnTextSourceByteToU16;
  late final ClusterRangeD _fnTextClusterU16Range;
  late final ClusterRangeD _fnTextClusterByteRange;
  late final ClusterQuadD _fnTextClusterQuad;
  late final TextPtrD _fnTextNormalizedText;
  late final SizeFromSnapD _fnTextNormalizedUtf16Units;
  late final SnapSizeToSizeD _fnTextNormalizedU16ToByte;
  late final SnapSizeToSizeD _fnTextNormalizedByteToU16;
  late final UnitSpanD _fnTextNormalizedUnitSpan;
  late final RangeToRangeD _fnTextNormalizedRangeToLogical;
  late final RangeToRangeD _fnTextLogicalRangeToNormalized;
  late final SearchD _fnTextSearch;
  late final HitTestD _fnTextHitTest;
  late final Select2D _fnTextSelectLogical;
  late final Select2D _fnTextSelectNormalized;
  late final SelectPointsD _fnTextSelectPoints;
  late final CloseD _fnTextSelectionClose;
  late final CountFromSnapD _fnTextSelectionClusterCount;
  late final SelectionClusterD _fnTextSelectionCluster;
  late final CountFromSnapD _fnTextSelectionQuadCount;
  late final SelectionQuadD _fnTextSelectionQuad;
  late final TextPtrD _fnTextSelectionText;
  late final SizeFromSnapD _fnTextSelectionUtf16Units;
  late final SizeFromSnapD _fnTextSelectionAnchorU16;
  late final SizeFromSnapD _fnTextSelectionFocusU16;
  late final SizeFromSnapD _fnTextSelectionStartU16;
  late final SizeFromSnapD _fnTextSelectionEndU16;
  late final ReversedD _fnTextSelectionReversed;
  late final MappingInitD _fnTextMappingInit;
  late final MappingPointD _fnTextMappingPoint;
  late final MappingQuadD _fnTextMappingQuad;
  late final DeviceCenterD _fnTextMappingDeviceCenterToUser;
  late final HitSpaceD _fnTextHitTestSpace;
  late final SelectSpaceD _fnTextSelectPointsSpace;
  late final RasterD _fnRaster;
  late final RasterFreeD _fnRasterFree;
  late final OpOpenD _fnOperationOpen;
  late final OpCancelD _fnOperationCancel;
  late final OpStateD _fnOperationState;
  late final OpReleaseD _fnOperationRelease;
}
