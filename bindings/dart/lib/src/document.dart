// High-level document handle over ABI 3 shared-library entry points.
//
// One `QuirewiseDocument` owns one native handle. Handles are not thread-safe;
// use one document per isolate and close it when finished. Every call is
// synchronous FFI: move long work to a helper isolate when a UI must stay
// responsive. Cancellation is cooperative through `RasterOperation`.
import 'dart:ffi';

import 'package:ffi/ffi.dart';

import 'c_strings.dart';
import 'constants.dart';
import 'ffi_types.dart';
import 'gates.dart';
import 'models.dart';
import 'native.dart';
import 'raster.dart';
import 'text.dart';

/// Encrypted documents open in the locked state. Supplying a wrong password
/// still returns a handle; `lockState` is then [DocumentLockState.wrongPassword]
/// and the caller may try another password with [QuirewiseDocument.unlock].
///
/// `fonts` may be null for [FontPolicy.defaultPolicy].
typedef OpenOptions = ({
  String? password,
  RepairLevel repairLevel,
  FontPolicy? fontPolicy,
});

/// A PDF document opened through the ABI 3 shared library.
///
/// Example:
/// ```dart
/// final document = QuirewiseDocument.open('paper.pdf');
/// try {
///   final page = document.pageGeometry(0);
///   final snapshot = document.textSnapshot(0,
///       flags: TextSnapshotFlags.readingOrder);
///   try {
///     print(snapshot.sourceText);
///   } finally {
///     snapshot.close();
///   }
/// } finally {
///   document.close();
/// }
/// ```
class QuirewiseDocument {
  QuirewiseDocument._(this.native, this._handle);

  /// Initialises a `QwvOpenOptions` with the ABI 3 gate and defaults.
  ///
  /// Low-level helper for ABI tests; [open] performs this automatically.
  static Pointer<QwvOpenOptions> allocateOpenOptions(QuirewiseNative native) {
    final pointer = calloc<QwvOpenOptions>();
    native.openOptionsInit(pointer);
    return pointer;
  }

  /// Opens [path] (UTF-8 on disk) with optional password, repair level and
  /// document-level font policy.
  ///
  /// When [native] is omitted the default library is resolved and validated
  /// (see [QuirewiseNative.load]). An incompatible or missing library throws
  /// before any handle exists.
  static QuirewiseDocument open(
    String path, {
    String? password,
    RepairLevel repairLevel = RepairLevel.none,
    FontPolicy? fontPolicy,
    QuirewiseNative? native,
  }) {
    final library = native ?? QuirewiseNative.load();
    final pathPtr = allocUtf8(path, label: 'path');
    final options = calloc<QwvOpenOptions>();
    final outDoc = calloc<Pointer<Void>>();
    Pointer<Utf8> passwordPtr = nullptr;
    _FontOptionsAllocation? fonts;
    try {
      library.openOptionsInit(options);
      if (password != null) {
        passwordPtr = allocUtf8(password, label: 'password');
      }
      final ref = options.ref;
      ref.password = passwordPtr;
      ref.repairLevel = repairLevel.value;
      ref.flags = 0;
      if (fontPolicy != null) {
        fonts = _FontOptionsAllocation(library, fontPolicy);
        ref.fonts = fonts.pointer;
      }
      final status = library.openDocument(pathPtr, options, outDoc);
      if (status != QwvStatus.ok) {
        throw QuirewiseStatusException(
          operation: 'qwv_open_document',
          status: status,
          statusName: library.statusName(status),
          detail: path,
        );
      }
      final handle = outDoc.value;
      if (handle == nullptr) {
        throw QuirewiseStatusException(
          operation: 'qwv_open_document',
          status: QwvStatus.internal,
          statusName: library.statusName(QwvStatus.internal),
          detail: 'library returned OK with a null handle',
        );
      }
      return QuirewiseDocument._(library, handle);
    } finally {
      if (fonts != null) fonts.free();
      if (passwordPtr != nullptr) freeUtf8(passwordPtr);
      calloc.free(options);
      calloc.free(outDoc);
      freeUtf8(pathPtr);
    }
  }

  /// The loaded library that owns this handle.
  final QuirewiseNative native;

  Pointer<Void> _handle;
  bool _closed = false;

  /// Borrowed native document handle. Never close it directly; call [close].
  Pointer<Void> get handle {
    _ensureOpen();
    return _handle;
  }

  bool get isOpen => !_closed;

  /// Number of pages in the document.
  int get pageCount {
    final out = calloc<UintPtr>();
    try {
      _check(native.pageCount(handle, out), 'qwv_page_count');
      return out.value;
    } finally {
      calloc.free(out);
    }
  }

  /// Size of the in-memory document snapshot in bytes.
  int get documentBytes {
    _ensureOpen();
    return native.documentBytes(_handle);
  }

  /// Repair actions applied when the document was opened.
  int get repairCount {
    _ensureOpen();
    return native.repairCount(_handle);
  }

  /// Effective lock state without throwing.
  DocumentLockState get lockState {
    _ensureOpen();
    return DocumentLockState.fromValue(native.lockState(_handle));
  }

  /// Supplies a password for a locked document.
  ///
  /// A wrong password throws a [QuirewiseStatusException] with status
  /// [QwvStatus.security] (-13) and leaves the handle usable for another
  /// attempt. Pass `null` (or omit) for an idempotent no-op when unlocked.
  void unlock([String? password]) {
    Pointer<Utf8> pointer = nullptr;
    try {
      if (password != null) pointer = allocUtf8(password, label: 'password');
      _check(native.unlock(handle, pointer), 'qwv_unlock');
    } finally {
      if (pointer != nullptr) freeUtf8(pointer);
    }
  }

  /// Encryption facts and effective print permission of the current session.
  SecurityInfo get securityInfo {
    final info = calloc<QwvSecurityInfo>();
    try {
      gateSecurityInfo(info);
      _check(native.securityInfo(handle, info), 'qwv_security_info');
      final ref = info.ref;
      return SecurityInfo(
        encryption: DocumentEncryption.fromValue(ref.encryption),
        lockState: DocumentLockState.fromValue(ref.lockState),
        printPermission: PrintPermission.fromValue(ref.printPermission),
        session: DocumentSession.fromValue(ref.session),
      );
    } finally {
      calloc.free(info);
    }
  }

  /// Decoded `/Info` snapshot. Strings are independent copies.
  DocumentMetadata get metadata {
    final info = calloc<QwvMetadataInfo>();
    try {
      gateMetadataInfo(info);
      final status = native.metadataInfo(handle, info);
      if (status != QwvStatus.ok) {
        _check(status, 'qwv_metadata_info');
      }
      final ref = info.ref;
      MetadataField field(int state, Pointer<Utf8> value) =>
          MetadataField(MetadataFieldState.fromValue(state), readUtf8(value));
      return DocumentMetadata(
        infoState: MetadataInfoState.fromValue(ref.infoState),
        title: field(ref.titleState, ref.title),
        author: field(ref.authorState, ref.author),
        subject: field(ref.subjectState, ref.subject),
        keywords: field(ref.keywordsState, ref.keywords),
        creator: field(ref.creatorState, ref.creator),
        producer: field(ref.producerState, ref.producer),
        created: field(ref.createdState, ref.created),
        modified: field(ref.modifiedState, ref.modified),
      );
    } finally {
      // Frees every malloc-owned string; safe on a zeroed structure.
      native.metadataFree(info);
      calloc.free(info);
    }
  }

  /// Convenience: `metadata.title.value`.
  String? get title => metadata.title.value;

  /// Convenience: `metadata.author.value`.
  String? get author => metadata.author.value;

  /// Raw boxes, rotation, display size and `/UserUnit` for [page].
  PageGeometry pageGeometry(int page) {
    final info = calloc<QwvPageInfo>();
    try {
      gatePageInfo(info);
      _check(
        native.pageGeometry(handle, page, info),
        'qwv_page_geometry',
        detail: 'page $page',
      );
      final ref = info.ref;
      return PageGeometry(
        index: ref.index,
        mediaBox: PdfRect(ref.mediaX0, ref.mediaY0, ref.mediaX1, ref.mediaY1),
        cropBox: PdfRect(ref.cropX0, ref.cropY0, ref.cropX1, ref.cropY1),
        hasCropBox: ref.hasCropBox != 0,
        rotation: ref.rotation,
        width: ref.width,
        height: ref.height,
        userUnit: ref.userUnit,
      );
    } finally {
      calloc.free(info);
    }
  }

  /// Catalog `/ViewerPreferences` subset.
  ViewerPreferences get viewPreferences {
    final prefs = calloc<QwvViewPreferences>();
    try {
      gateViewPreferences(prefs);
      _check(native.viewPreferences(handle, prefs), 'qwv_view_preferences');
      final ref = prefs.ref;
      return ViewerPreferences(
        hideToolbar: ref.hideToolbar != 0,
        hideMenubar: ref.hideMenubar != 0,
        hideWindowUi: ref.hideWindowUi != 0,
        fitWindow: ref.fitWindow != 0,
        displayDocTitle: ref.displayDocTitle != 0,
        direction: ref.direction,
        printScalingNone: ref.printScalingNone != 0,
      );
    } finally {
      calloc.free(prefs);
    }
  }

  /// Logical page labels. An empty result means the PDF default decimal
  /// numbering applies.
  PageLabels get pageLabels {
    final outRanges = calloc<Pointer<QwvPageLabelRange>>();
    final outCount = calloc<UintPtr>();
    try {
      _check(native.pageLabels(handle, outRanges, outCount), 'qwv_page_labels');
      final base = outRanges.value;
      final count = outCount.value;
      final ranges = <PageLabelRange>[];
      if (base != nullptr && count > 0) {
        for (var i = 0; i < count; i++) {
          final entry = (base + i).ref;
          ranges.add(
            PageLabelRange(
              startPage: entry.startPage,
              style: PageLabelStyle.fromValue(entry.style),
              startNumber: entry.startNumber,
              prefix: readUtf8(entry.prefix) ?? '',
            ),
          );
        }
      }
      return PageLabels(List<PageLabelRange>.unmodifiable(ranges));
    } finally {
      final base = outRanges.value;
      if (base != nullptr) native.pageLabelsFree(base, outCount.value);
      calloc.free(outRanges);
      calloc.free(outCount);
    }
  }

  /// Flattened outline entries in document order.
  List<OutlineEntry> get outline {
    final outEntries = calloc<Pointer<QwvOutlineEntry>>();
    final outCount = calloc<UintPtr>();
    try {
      _check(native.outline(handle, outEntries, outCount), 'qwv_outline');
      final base = outEntries.value;
      final count = outCount.value;
      final entries = <OutlineEntry>[];
      if (base != nullptr && count > 0) {
        for (var i = 0; i < count; i++) {
          final entry = (base + i).ref;
          entries.add(
            OutlineEntry(
              title: copyOwnedUtf8(entry.title),
              pageIndex: entry.pageIndex,
              depth: entry.depth,
              hasDestination: entry.hasDestination != 0,
              hasXy: entry.hasXy != 0,
              x: entry.x,
              y: entry.y,
            ),
          );
        }
      }
      return List<OutlineEntry>.unmodifiable(entries);
    } finally {
      final base = outEntries.value;
      if (base != nullptr) native.outlineFree(base, outCount.value);
      calloc.free(outEntries);
      calloc.free(outCount);
    }
  }

  /// Tri-state content flags for [page]. See [PageContentFlags].
  PageContentFlags pageContentFlags(int page) {
    final flags = calloc<QwvPageContentFlags>();
    try {
      gateContentFlags(flags);
      _check(
        native.pageContentFlags(handle, page, flags),
        'qwv_page_content_flags',
        detail: 'page $page',
      );
      final ref = flags.ref;
      bool? tri(int value) => value < 0 ? null : value != 0;
      return PageContentFlags(
        hasText: tri(ref.hasText),
        hasVisibleText: tri(ref.hasVisibleText),
        hasSearchableText: tri(ref.hasSearchableText),
        hasTransparency: tri(ref.hasTransparency),
        unknownReason: ref.unknownReason,
      );
    } finally {
      calloc.free(flags);
    }
  }

  /// Opt-in classification for [page]. Locked documents throw with
  /// [QwvStatus.security].
  PageAnalysis pageAnalysis(int page) {
    final analysis = calloc<QwvPageAnalysis>();
    try {
      gatePageAnalysis(analysis);
      _check(
        native.pageAnalysis(handle, page, analysis),
        'qwv_page_analysis',
        detail: 'page $page',
      );
      final ref = analysis.ref;
      return PageAnalysis(
        pageIndex: ref.pageIndex,
        pageCount: ref.pageCount,
        pageClass: PageClass.fromValue(ref.pageClass) ?? PageClass.unrecognized,
        confidence:
            PageConfidence.fromValue(ref.confidence) ?? PageConfidence.low,
        flags: ref.flags,
        flags2: ref.flags2,
        clusterCount: ref.clusterCount,
        visibleClusterCount: ref.visibleClusterCount,
        hiddenClusterCount: ref.hiddenClusterCount,
        unknownClusterCount: ref.unknownClusterCount,
        blankClusterCount: ref.blankClusterCount,
        unmappedClusterCount: ref.unmappedClusterCount,
        glyphlessClusterCount: ref.glyphlessClusterCount,
        type3ClusterCount: ref.type3ClusterCount,
        trHiddenClusterCount: ref.trHiddenClusterCount,
        colorHiddenClusterCount: ref.colorHiddenClusterCount,
        alphaHiddenClusterCount: ref.alphaHiddenClusterCount,
        geometryHiddenClusterCount: ref.geometryHiddenClusterCount,
        layerHiddenClusterCount: ref.layerHiddenClusterCount,
        coveredHiddenClusterCount: ref.coveredHiddenClusterCount,
        tinyOrZeroClusterCount: ref.tinyOrZeroClusterCount,
        visibleOverlapClusterCount: ref.visibleOverlapClusterCount,
        hiddenDuplicateClusterCount: ref.hiddenDuplicateClusterCount,
        duplicateGroupCount: ref.duplicateGroupCount,
        actualTextSpanCount: ref.actualTextSpanCount,
        markedContentCount: ref.markedContentCount,
        mcidCount: ref.mcidCount,
        structElementCount: ref.structElementCount,
        conflictCount: ref.conflictCount,
        imageCount: ref.imageCount,
        pageCoveringImageCount: ref.pageCoveringImageCount,
        visibleTextBytes: ref.visibleTextBytes,
        hiddenTextBytes: ref.hiddenTextBytes,
        ocrTextBytes: ref.ocrTextBytes,
        unknownTextBytes: ref.unknownTextBytes,
        searchableTextBytes: ref.searchableTextBytes,
        allTextBytes: ref.allTextBytes,
        pageImageCoverage: ref.pageImageCoverage,
        diagnosticCount: ref.diagnosticCount,
      );
    } finally {
      calloc.free(analysis);
    }
  }

  /// Effective document-level font policy (Dart copies of borrowed strings).
  FontPolicyState get fontPolicy {
    final options = calloc<QwvFontOptions>();
    try {
      gateFontOptions(options);
      _check(native.fontOptions(handle, options), 'qwv_font_options');
      final ref = options.ref;
      List<String> copyDirs(Pointer<Pointer<Utf8>> pointer, int count) {
        if (pointer == nullptr || count <= 0) return const <String>[];
        final values = <String>[];
        for (var i = 0; i < count; i++) {
          final text = readUtf8((pointer + i).value);
          if (text != null) values.add(text);
        }
        return List<String>.unmodifiable(values);
      }

      return FontPolicyState(
        flags: ref.flags,
        userDirs: copyDirs(ref.userDirs, ref.userDirCount),
        systemDirs: copyDirs(ref.systemDirs, ref.systemDirCount),
      );
    } finally {
      calloc.free(options);
    }
  }

  /// Replaces the document-level font policy, or resets it to the default
  /// policy when [policy] is null. Changing the policy invalidates cached face
  /// selections and diagnostics for this handle only.
  void setFontPolicy(FontPolicy? policy) {
    if (policy == null) {
      _check(native.setFontOptions(handle, nullptr), 'qwv_set_font_options');
      return;
    }
    final allocation = _FontOptionsAllocation(native, policy);
    try {
      _check(
        native.setFontOptions(handle, allocation.pointer),
        'qwv_set_font_options',
      );
    } finally {
      allocation.free();
    }
  }

  /// Drops cached font selections for this handle without changing its policy.
  void refreshFonts() {
    _check(native.refreshFonts(handle), 'qwv_refresh_fonts');
  }

  /// Font source/selection diagnostics for [page] under the active policy.
  ///
  /// The query resolves the page layout and all glyphs, so diagnostics include
  /// substitution, missing-glyph, fallback, directory and deterministic-mode
  /// events. Token strings ([FontDiagnostic.code]) are stable identifiers;
  /// messages may change.
  List<FontDiagnostic> fontDiagnostics(int page) {
    final outItems = calloc<Pointer<QwvFontDiagnostic>>();
    final outCount = calloc<UintPtr>();
    try {
      final status = native.fontDiagnostics(handle, page, outItems, outCount);
      final base = outItems.value;
      final count = outCount.value;
      if (status != QwvStatus.ok) {
        if (base != nullptr) native.fontDiagnosticsFree(base, count);
        _check(status, 'qwv_font_diagnostics', detail: 'page $page');
      }
      final items = <FontDiagnostic>[];
      if (base != nullptr && count > 0) {
        for (var i = 0; i < count; i++) {
          final entry = (base + i).ref;
          items.add(
            FontDiagnostic(
              severity: entry.severity,
              stage: entry.stage,
              codepoint: entry.codepoint,
              code: readUtf8(entry.code) ?? '',
              message: readUtf8(entry.message) ?? '',
              path: copyOwnedUtf8(entry.path),
            ),
          );
        }
        native.fontDiagnosticsFree(base, count);
      }
      return List<FontDiagnostic>.unmodifiable(items);
    } finally {
      calloc.free(outItems);
      calloc.free(outCount);
    }
  }

  /// Opens a text snapshot for [page].
  ///
  /// [flags] is 0 for visual lines and paint order, or a combination of
  /// `TextSnapshotFlags.readingOrder` and `TextSnapshotFlags.skipGlyphImages`.
  /// The caller must close the returned snapshot.
  TextSnapshot textSnapshot(int page, {int flags = 0}) =>
      TextSnapshot.open(native, handle, page, flags);

  /// Renders [page]. A null [request] uses the library defaults (VIEW, scale
  /// 1.0, default pixel budget, full page, no cancellation).
  RasterImage raster(int page, {RasterRequest? request}) =>
      RasterImage.capture(native, handle, page, request);

  /// Releases the native handle. Calling [close] again is a no-op.
  void close() {
    if (_closed) return;
    native.close(_handle);
    _handle = nullptr;
    _closed = true;
  }

  void _ensureOpen() {
    if (_closed) {
      throw StateError('QuirewiseDocument is closed');
    }
  }

  void _check(int status, String operation, {String? detail}) {
    native.check(status, operation, detail: detail);
  }
}

/// Owns a `QwvFontOptions` copy plus the `char*` arrays it borrows for one
/// native call. The library copies the policy into the handle before the
/// allocation is released.
class _FontOptionsAllocation {
  _FontOptionsAllocation(QuirewiseNative native, FontPolicy policy) {
    pointer = calloc<QwvFontOptions>();
    native.fontOptionsInit(pointer);
    _userDirs = allocUtf8Array(policy.userDirs, label: 'userDirs');
    _systemDirs = allocUtf8Array(policy.systemDirs, label: 'systemDirs');
    final ref = pointer.ref;
    ref.flags = policy.flags;
    ref.userDirs = _userDirs ?? nullptr;
    ref.userDirCount = policy.userDirs.length;
    ref.systemDirs = _systemDirs ?? nullptr;
    ref.systemDirCount = policy.systemDirs.length;
  }

  late final Pointer<QwvFontOptions> pointer;
  Pointer<Pointer<Utf8>>? _userDirs;
  Pointer<Pointer<Utf8>>? _systemDirs;
  bool _freed = false;

  void free() {
    if (_freed) return;
    _freed = true;
    freeUtf8Array(_userDirs, _userDirs == null ? 0 : pointer.ref.userDirCount);
    freeUtf8Array(
      _systemDirs,
      _systemDirs == null ? 0 : pointer.ref.systemDirCount,
    );
    calloc.free(pointer);
  }
}
