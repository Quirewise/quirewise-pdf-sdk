import 'dart:ffi';
import 'dart:math' as math;
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'bindings.dart';
import 'document_metadata.dart';
import 'document_source.dart';
import 'outline.dart';
import 'raster_operation.dart';

// Must match QW_PDF_RASTER_DIAG_* in raster/include/quirewise/pdf_raster/pdf_raster.h.
const _diagOperations = 1;
const _diagImageDecode = 2;
const _diagTruncation = 4;
const _diagCompleteAccounting = 8;

/// `DocumentSource` 的真实实现：经 `qwv_*` 薄封装调用 Quirewise。
///
/// 句柄非线程安全：一个实例只在一个 isolate 内使用。
class QuirewiseDocumentSource implements DocumentSource {
  QuirewiseDocumentSource({
    QuirewiseBindings? bindings,
    this.repairLevel = QuirewiseRepairLevel.none,
  }) : _bindings = bindings;

  final QuirewiseRepairLevel repairLevel;

  QuirewiseBindings? _bindings;
  Pointer<Void> _doc = nullptr;
  var _open = false;
  final _pageInfoCache = <int, PageInfo>{};
  PageLabels? _pageLabelsCache;
  var _pageLabelsLoaded = false;

  @override
  bool get isOpen => _open;

  /// Current SDK document arena size, excluding page bitmaps and UI caches.
  /// Unavailable before open, after close, or with older native libraries.
  int? get documentBytes => _open ? _b.documentBytes(_doc) : null;

  QuirewiseBindings get _b {
    final existing = _bindings;
    if (existing != null) return existing;
    final loaded = QuirewiseBindings.tryLoad();
    if (loaded == null) throw QuirewiseLibraryMissing();
    _bindings = loaded;
    return loaded;
  }

  @override
  Future<DocumentInfo> open(String path, {String? password}) async {
    if (_open) await close();

    final b = _b;
    final pathPtr = path.toNativeUtf8();
    final passwordPtr = (password != null && password.isNotEmpty)
        ? password.toNativeUtf8()
        : nullptr;
    final outDoc = calloc<Pointer<Void>>();

    try {
      final status = b.open(
        pathPtr,
        passwordPtr,
        outDoc,
        repairLevel: repairLevel,
      );
      if (status != 0) {
        throw EngineException(
          mapStatus(status),
          'open $path failed (status $status)',
        );
      }
      final doc = outDoc.value;
      if (doc == nullptr) {
        throw EngineException(EngineErrorCode.internal, 'open 返回空句柄');
      }
      final lockState = b.lockState(doc);
      if (password != null && lockState == 2) {
        throw EngineException(EngineErrorCode.wrongPassword, '密码错误');
      }

      final count = calloc<UintPtr>();
      try {
        final countStatus = b.pageCount(doc, count);
        if (countStatus != 0) {
          throw EngineException(mapStatus(countStatus), 'page_count 失败');
        }
        final nativeSecurity = b.securityInfo(doc);
        final security = nativeSecurity == null
            ? DocumentSecurity(
                encryption: DocumentEncryption.unknown,
                lockState: _mapLockState(lockState),
                printPermission: DocumentPrintPermission.unknown,
                session: DocumentSession.unknown,
              )
            : DocumentSecurity(
                encryption: _mapEncryption(nativeSecurity.encryption),
                lockState: _mapLockState(nativeSecurity.lockState),
                printPermission: _mapPrintPermission(
                  nativeSecurity.printPermission,
                ),
                session: _mapSession(nativeSecurity.session),
              );
        final metadata = b.supportsMetadata
            ? _metadataFromNative(b.metadataInfo(doc))
            : const DocumentMetadata();
        final info = DocumentInfo(
          path: path,
          pageCount: count.value,
          title: metadata.title.value,
          author: metadata.author.value,
          security: security,
          repairCount: b.repairCount(doc),
          metadata: metadata,
        );
        // Transfer ownership only after all opening checks have succeeded.
        _doc = doc;
        outDoc.value = nullptr;
        _open = true;
        _pageInfoCache.clear();
        _pageLabelsCache = null;
        _pageLabelsLoaded = false;
        return info;
      } finally {
        calloc.free(count);
      }
    } finally {
      if (outDoc.value != nullptr) b.close(outDoc.value);
      if (passwordPtr != nullptr) malloc.free(passwordPtr);
      calloc.free(outDoc);
      malloc.free(pathPtr);
    }
  }

  @override
  Future<PageInfo> pageInfo(int page, {bool detectContent = false}) async {
    _ensureOpen();
    final cached = _pageInfoCache[page];
    // The fast path returns a cached entry unless known content flags are
    // explicitly requested; a cache that already holds detected flags may be
    // returned to either caller without scanning again.
    if (cached != null && (!detectContent || cached.hasTextKnown)) {
      return cached;
    }
    if (cached != null) {
      // Content flags requested on a cached geometry entry: merge the detected
      // flags into the cached geometry instead of losing mediaBox/cropBox/label.
      final detected = _detectPageContent(page);
      final value = PageInfo(
        index: cached.index,
        width: cached.width,
        height: cached.height,
        rotation: cached.rotation,
        mediaBox: cached.mediaBox,
        cropBox: cached.cropBox,
        hasCropBox: cached.hasCropBox,
        userUnit: cached.userUnit,
        label: cached.label,
        hasText: detected.hasText,
        hasTransparency: detected.hasTransparency,
        hasVisibleText: detected.hasVisibleText,
        hasSearchableText: detected.hasSearchableText,
        contentUnknownReason: detected.unknownReason,
      );
      _pageInfoCache[page] = value;
      return value;
    }

    final b = _b;
    final detected = detectContent
        ? _detectPageContent(page)
        : const _DetectedContent.unknown();
    if (b.supportsPageInfoEx) {
      final ex = b.pageInfoEx(_doc, page);
      if (ex != null) {
        if (ex.status != 0) {
          throw EngineException(
            mapStatus(ex.status),
            'page_info $page failed (status ${ex.status})',
          );
        }
        final value = PageInfo(
          index: page,
          width: ex.width,
          height: ex.height,
          rotation: ex.rotation,
          mediaBox: PdfRect(ex.mediaX0, ex.mediaY0, ex.mediaX1, ex.mediaY1),
          cropBox: PdfRect(ex.cropX0, ex.cropY0, ex.cropX1, ex.cropY1),
          hasCropBox: ex.hasCropBox != 0,
          userUnit: ex.userUnit,
          label: await _labelFor(page),
          hasText: detected.hasText,
          hasTransparency: detected.hasTransparency,
          hasVisibleText: detected.hasVisibleText,
          hasSearchableText: detected.hasSearchableText,
          contentUnknownReason: detected.unknownReason,
        );
        _pageInfoCache[page] = value;
        return value;
      }
    }

    // Older ABI 2 libraries only expose the display size and rotation. The raw
    // boxes, /UserUnit and the logical label stay unknown (null).
    final width = calloc<Double>();
    final height = calloc<Double>();
    final rotation = calloc<Int32>();
    try {
      final status = b.pageInfo(_doc, page, width, height, rotation);
      if (status != 0) {
        throw EngineException(mapStatus(status), 'page_info $page failed');
      }
      final label = await _labelFor(page);
      final value = PageInfo(
        index: page,
        width: width.value,
        height: height.value,
        rotation: rotation.value,
        label: label,
        hasText: detected.hasText,
        hasTransparency: detected.hasTransparency,
        hasVisibleText: detected.hasVisibleText,
        hasSearchableText: detected.hasSearchableText,
        contentUnknownReason: detected.unknownReason,
      );
      _pageInfoCache[page] = value;
      return value;
    } finally {
      calloc.free(width);
      calloc.free(height);
      calloc.free(rotation);
    }
  }

  /// 内容标志探测；不提取全文、不整页光栅化。旧库缺符号或调用失败时返回
  /// 全未知，并带上 [pageContentUnknownUnavailable] 原因位。
  _DetectedContent _detectPageContent(int page) {
    final b = _b;
    if (!b.supportsPageContentFlags) {
      return const _DetectedContent.unknown(
        unknownReason: pageContentUnknownUnavailable,
      );
    }
    final flags = b.pageContentFlags(_doc, page);
    if (flags == null) {
      return const _DetectedContent.unknown(
        unknownReason: pageContentUnknownUnavailable,
      );
    }
    return _DetectedContent(
      hasText: _triState(flags.hasText),
      hasVisibleText: _triState(flags.hasVisibleText),
      hasSearchableText: _triState(flags.hasSearchableText),
      hasTransparency: _triState(flags.hasTransparency),
      unknownReason: flags.unknownReason,
    );
  }

  @override
  Future<ViewerPreferences?> viewerPreferences() async {
    _ensureOpen();
    final b = _b;
    if (!b.supportsViewerPreferences) return null;
    final native = b.viewerPreferences(_doc);
    // The probe said the symbol exists; null here would be an internal mismatch.
    if (native == null) return null;
    if (native.status != 0) {
      throw EngineException(
        mapStatus(native.status),
        'viewer_preferences failed (status ${native.status})',
      );
    }
    return ViewerPreferences(
      hideToolbar: native.hideToolbar,
      hideMenubar: native.hideMenubar,
      hideWindowUi: native.hideWindowUi,
      fitWindow: native.fitWindow,
      displayDocTitle: native.displayDocTitle,
      direction: native.direction == 1 ? 1 : 0,
      printScalingNone: native.printScalingNone,
    );
  }

  @override
  Future<PageLabels?> pageLabels() async {
    _ensureOpen();
    if (_pageLabelsLoaded) return _pageLabelsCache;
    final b = _b;
    final native = b.supportsPageLabels ? b.pageLabels(_doc) : null;
    if (native == null) {
      // Capability absent (old library): unknown, never an implicit default.
      _pageLabelsCache = null;
      _pageLabelsLoaded = true;
      return null;
    }
    if (native.status != 0) {
      throw EngineException(
        mapStatus(native.status),
        'page_labels failed (status ${native.status})',
      );
    }
    final ranges = <PageLabelRange>[
      for (final range in native.ranges)
        PageLabelRange(
          startPage: range.startPage,
          style: _mapPageLabelStyle(range.style),
          startNumber: range.startNumber,
          prefix: range.prefix,
        ),
    ];
    final labels = PageLabels(List.unmodifiable(ranges));
    _pageLabelsCache = labels;
    _pageLabelsLoaded = true;
    return labels;
  }

  /// Logical label of a real page; null when the library lacks the labels query.
  Future<String?> _labelFor(int page) async {
    final labels = await pageLabels();
    return labels?.labelFor(page);
  }

  /// Renders one page.
  ///
  /// With the unified `qwv_raster_page_ex` entry (region, purpose, budget,
  /// diagnostics and cancellation) one native call returns pixels plus
  /// skipped/truncated/missing-appearance state. On an older library a
  /// whole-page request falls back to the U02 report entry or the legacy
  /// `qwv_raster_page`; region/purpose requests never degrade to a whole-page
  /// or legacy-purpose output.
  ///
  /// Preflight failures that happen before the native call (locked document,
  /// invalid region/scale/budget arguments, or an unusable operation state)
  /// leave a fresh `operation` QUEUED instead of submitting it; the operation
  /// was never entered, so its state records nothing. Release it after such a
  /// failure. Once submitted, cancellation/failure is recorded by the native
  /// operation table (CANCELLED/-12, FAILED/status).
  @override
  Future<Raster> rasterize(
    RasterRequest request, {
    RasterOperation? operation,
  }) async {
    _ensureOpen();
    final b = _b;
    if (operation != null) {
      if (!b.supportsCancel) {
        throw EngineException(
          EngineErrorCode.unsupported,
          '当前动态库不支持可取消渲染（缺少 qwv_operation_* 符号）',
        );
      }
      // Match the native priority: the operation state is checked before any
      // page work, so a pre-cancelled or unusable operation never touches the
      // document or the pixel budget.
      final state = operation.state;
      if (state == RasterOperationState.cancelled) {
        throw EngineException(
          EngineErrorCode.canceled,
          'raster ${request.page} cancelled',
          page: request.page,
        );
      }
      if (state != RasterOperationState.queued) {
        throw EngineException(
          EngineErrorCode.argument,
          '操作不可用（state: ${state.name}）；每个操作只能提交一次',
          page: request.page,
        );
      }
    }
    final geometry = await pageInfo(request.page);
    final region = _resolveRegion(request, geometry);
    final scale = _resolveScale(request, region);
    final maxPixels = _resolveBudget(request);
    // supportsRasterRegion is the unified ex + 80B report capability; see
    // QuirewiseBindings.supportsRasterRegion.
    final usesEx = b.supportsRasterRegion;
    final wantsPurpose = request.purpose != RasterPurpose.legacy;
    if (usesEx) {
      return _rasterizeEx(b, request, region, scale, maxPixels, operation);
    }
    // Older ABI 2 libraries: never pass legacy output off as a region or a
    // purpose-aware render.
    if (region.isRegion) {
      throw EngineException(
        EngineErrorCode.unsupported,
        '当前 quirewise 动态库不支持区域光栅（缺少 qwv_raster_page_ex）；'
        '不会把整页当作局部输出',
      );
    }
    if (wantsPurpose) {
      throw EngineException(
        EngineErrorCode.unsupported,
        '当前 quirewise 动态库不支持用途感知光栅（缺少 qwv_raster_page_ex）',
      );
    }
    if (operation != null) {
      if (request.allowTruncated) {
        // qwv_raster_page_cancellable has no truncated output; claiming
        // truncated=false after a possibly clipped render would mislead callers.
        throw EngineException(
          EngineErrorCode.unsupported,
          '当前 quirewise 动态库缺少统一 qwv_raster_page_ex；可取消回退入口不输出'
          '截断诊断，不能同时请求 allowTruncated',
        );
      }
      // U07-only libraries (cancel symbols, no unified ex): a whole-page,
      // legacy-purpose request can still use qwv_raster_page_cancellable.
      return _rasterizeCancellable(b, request, scale, maxPixels, operation);
    }
    if (b.supportsRasterReport) {
      return _rasterizeReported(b, request, scale, maxPixels);
    }
    if (request.allowTruncated) {
      throw EngineException(
        EngineErrorCode.unsupported,
        '当前 quirewise 动态库不支持可截断光栅（缺少 qwv_raster_page_ex）',
      );
    }
    return _rasterizeLegacy(b, request, scale, maxPixels);
  }

  /// Unified U02/U03/U04/U07 entry: region, output purpose, pixel budget,
  /// truncation, diagnostics and optional cancellation in one native call.
  Raster _rasterizeEx(
    QuirewiseBindings b,
    RasterRequest request,
    _RasterRegion region,
    double scale,
    int maxPixels,
    RasterOperation? operation,
  ) {
    final req = calloc<QwvRasterRequest>();
    final report = calloc<QwvRasterReport>();
    try {
      req.ref.structSize = sizeOf<QwvRasterRequest>();
      req.ref.scale = scale;
      req.ref.maxPixels = maxPixels;
      req.ref.allowTruncated = request.allowTruncated ? 1 : 0;
      req.ref.purpose = switch (request.purpose) {
        RasterPurpose.legacy => 0,
        RasterPurpose.view => 1,
        RasterPurpose.print => 2,
      };
      req.ref.hasRegion = region.isRegion ? 1 : 0;
      req.ref.regionX = region.isRegion ? region.x : 0;
      req.ref.regionY = region.isRegion ? region.y : 0;
      req.ref.regionWidth = region.isRegion ? region.width : 0;
      req.ref.regionHeight = region.isRegion ? region.height : 0;
      req.ref.operationId = operation?.id ?? 0;
      report.ref.structSize = sizeOf<QwvRasterReport>();

      final status = b.rasterPageEx(_doc, request.page, req, report);
      if (status != 0) {
        final failed = report.ref.pixels;
        if (failed != nullptr) b.freePixels(failed);
        throw EngineException(
          mapStatus(status),
          operation != null && status == -12
              ? 'raster ${request.page} cancelled'
              : 'raster ${request.page} failed (status $status)',
          page: request.page,
        );
      }
      final ptr = report.ref.pixels;
      final w = report.ref.width;
      final h = report.ref.height;
      final bytes = report.ref.bytes;
      if (ptr == nullptr || w <= 0 || h <= 0 || bytes != w * h * 4) {
        if (ptr != nullptr) b.freePixels(ptr);
        throw EngineException(
          EngineErrorCode.internal,
          'raster 返回了不完整的像素缓冲 ($w×$h, $bytes bytes)',
        );
      }
      if ((request.outWidth > 0 && w > request.outWidth) ||
          (request.outHeight > 0 && h > request.outHeight)) {
        b.freePixels(ptr);
        throw EngineException(
          EngineErrorCode.internal,
          'raster 输出 $w×$h 超出请求框 '
          '${request.outWidth}×${request.outHeight}',
        );
      }
      try {
        final skipped = report.ref.opsSkipped;
        final truncated = report.ref.truncated != 0;
        var coverageBits = report.ref.coverage;
        if (coverageBits == 0) {
          coverageBits = b.rasterDiagnosticCoverage ?? 0;
        }
        final coverage = RasterCoverage(
          operations: (coverageBits & _diagOperations) != 0,
          imageDecode: (coverageBits & _diagImageDecode) != 0,
          truncation: (coverageBits & _diagTruncation) != 0,
          completeAccounting: (coverageBits & _diagCompleteAccounting) != 0,
        );
        return Raster(
          width: w,
          height: h,
          rgba: Uint8List.fromList(ptr.asTypedList(bytes)),
          diagnostics: RasterDiagnostics(
            opsSkipped: skipped,
            truncated: truncated,
            coverage: coverage,
            missingAppearances: report.ref.annotationsMissingAppearance,
            missingWidgets: report.ref.widgetsMissingAppearance,
            needsAppearances: report.ref.needsAppearances != 0,
          ),
        );
      } finally {
        b.freePixels(ptr);
      }
    } finally {
      calloc.free(req);
      calloc.free(report);
    }
  }

  Raster _rasterizeLegacy(
    QuirewiseBindings b,
    RasterRequest request,
    double scale,
    int maxPixels,
  ) {
    final pixels = calloc<Pointer<Uint8>>();
    final outWidth = calloc<Int32>();
    final outHeight = calloc<Int32>();
    final outBytes = calloc<UintPtr>();
    final outSkipped = calloc<UintPtr>();
    try {
      final status = b.rasterPage(
        _doc,
        request.page,
        scale,
        maxPixels,
        pixels,
        outWidth,
        outHeight,
        outBytes,
        outSkipped,
      );
      if (status != 0) {
        final failed = pixels.value;
        if (failed != nullptr) b.freePixels(failed);
        throw EngineException(
          mapStatus(status),
          'raster ${request.page} failed',
          page: request.page,
        );
      }
      final ptr = pixels.value;
      final w = outWidth.value;
      final h = outHeight.value;
      final bytes = outBytes.value;
      if (ptr == nullptr || bytes != w * h * 4) {
        if (ptr != nullptr) b.freePixels(ptr);
        throw EngineException(
          EngineErrorCode.internal,
          'raster 返回了不完整的像素缓冲 ($w×$h, $bytes bytes)',
        );
      }
      final skipped = outSkipped.value;
      try {
        return Raster(
          width: w,
          height: h,
          rgba: Uint8List.fromList(ptr.asTypedList(bytes)),
          diagnostics: RasterDiagnostics(
            opsSkipped: skipped,
            truncated: false,
            coverage: RasterCoverage.legacy,
          ),
        );
      } finally {
        b.freePixels(ptr);
      }
    } finally {
      calloc.free(pixels);
      calloc.free(outWidth);
      calloc.free(outHeight);
      calloc.free(outBytes);
      calloc.free(outSkipped);
    }
  }

  /// U07-only fallback: whole-page, legacy-purpose render through
  /// `qwv_raster_page_cancellable` when the library has the cancellation
  /// symbols but no unified `qwv_raster_page_ex`. Region, purpose and
  /// `allowTruncated` requests are rejected before this helper is reached:
  /// this ABI 2 entry has no `truncated` output, so it must not imply that a
  /// possibly clipped render was complete. Casting to `Raster` is always
  /// without a known truncation flag (coverage remains `legacy` → `unknown`).
  Raster _rasterizeCancellable(
    QuirewiseBindings b,
    RasterRequest request,
    double scale,
    int maxPixels,
    RasterOperation operation,
  ) {
    final pixels = calloc<Pointer<Uint8>>();
    final outWidth = calloc<Int32>();
    final outHeight = calloc<Int32>();
    final outBytes = calloc<UintPtr>();
    final outSkipped = calloc<UintPtr>();
    try {
      final status = b.rasterPageCancellable(
        _doc,
        request.page,
        scale,
        maxPixels,
        0, // allowTruncated is rejected before this fallback
        operation.id,
        pixels,
        outWidth,
        outHeight,
        outBytes,
        outSkipped,
      );
      if (status != 0) {
        final failed = pixels.value;
        if (failed != nullptr) b.freePixels(failed);
        throw EngineException(
          mapStatus(status),
          status == -12
              ? 'raster ${request.page} cancelled'
              : 'raster ${request.page} failed (status $status)',
          page: request.page,
        );
      }
      final ptr = pixels.value;
      final w = outWidth.value;
      final h = outHeight.value;
      final bytes = outBytes.value;
      if (ptr == nullptr || bytes != w * h * 4) {
        if (ptr != nullptr) b.freePixels(ptr);
        throw EngineException(
          EngineErrorCode.internal,
          'raster 返回了不完整的像素缓冲 ($w×$h, $bytes bytes)',
        );
      }
      final skipped = outSkipped.value;
      try {
        return Raster(
          width: w,
          height: h,
          rgba: Uint8List.fromList(ptr.asTypedList(bytes)),
          diagnostics: RasterDiagnostics(
            opsSkipped: skipped,
            truncated: false,
            coverage: RasterCoverage.legacy,
          ),
        );
      } finally {
        b.freePixels(ptr);
      }
    } finally {
      calloc.free(pixels);
      calloc.free(outWidth);
      calloc.free(outHeight);
      calloc.free(outBytes);
      calloc.free(outSkipped);
    }
  }

  Raster _rasterizeReported(
    QuirewiseBindings b,
    RasterRequest request,
    double scale,
    int maxPixels,
  ) {
    final report = calloc<QwvRasterReport>();
    try {
      report.ref.structSize = sizeOf<QwvRasterReport>();
      final status = b.rasterPageReport(
        _doc,
        request.page,
        scale,
        maxPixels,
        request.allowTruncated,
        report,
      );
      if (status != 0) {
        throw EngineException(
          mapStatus(status),
          'raster ${request.page} failed (status $status)',
        );
      }
      final ptr = report.ref.pixels;
      final w = report.ref.width;
      final h = report.ref.height;
      final bytes = report.ref.bytes;
      if (ptr == nullptr || bytes != w * h * 4) {
        throw EngineException(
          EngineErrorCode.internal,
          'raster 返回了不完整的像素缓冲 ($w×$h, $bytes bytes)',
        );
      }
      final skipped = report.ref.opsSkipped;
      final truncated = report.ref.truncated != 0;
      var coverageBits = report.ref.coverage;
      if (coverageBits == 0) {
        coverageBits = b.rasterDiagnosticCoverage ?? 0;
      }
      final coverage = RasterCoverage(
        operations: (coverageBits & _diagOperations) != 0,
        imageDecode: (coverageBits & _diagImageDecode) != 0,
        truncation: (coverageBits & _diagTruncation) != 0,
        completeAccounting: (coverageBits & _diagCompleteAccounting) != 0,
      );
      return Raster(
        width: w,
        height: h,
        rgba: Uint8List.fromList(ptr.asTypedList(bytes)),
        diagnostics: RasterDiagnostics(
          opsSkipped: skipped,
          truncated: truncated,
          coverage: coverage,
        ),
      );
    } finally {
      // The report owns the native pixel buffer until we copy it above.
      b.rasterReportFree(report);
      calloc.free(report);
    }
  }

  /// Validates the display-space region (top-left origin, y down, points).
  ///
  /// Both width and height must be positive for a region, or both zero for the
  /// whole page. A zero/negative side must never silently become a full page.
  _RasterRegion _resolveRegion(RasterRequest request, PageInfo geometry) {
    final x = request.x;
    final y = request.y;
    final w = request.width;
    final h = request.height;
    if (!x.isFinite || !y.isFinite || !w.isFinite || !h.isFinite) {
      throw EngineException(EngineErrorCode.argument, '区域坐标必须是有限数');
    }
    if (w < 0 || h < 0) {
      throw EngineException(EngineErrorCode.argument, '区域宽高不能为负');
    }
    if (w > 0 && h > 0) {
      // Clip in display space first: the output box is fitted to the visible
      // part, and a request that misses the page entirely is an argument error.
      final x0 = math.max(0.0, x);
      final y0 = math.max(0.0, y);
      final x1 = math.min(geometry.width, x + w);
      final y1 = math.min(geometry.height, y + h);
      if (!(x1 > x0) || !(y1 > y0)) {
        throw EngineException(EngineErrorCode.argument, '区域完全越界或裁剪后面积为零');
      }
      return _RasterRegion(x0, y0, x1 - x0, y1 - y0, isRegion: true);
    }
    if (w == 0 && h == 0) {
      if (x != 0 || y != 0) {
        throw EngineException(
          EngineErrorCode.argument,
          '整页请求不能带非零区域原点；宽高都为 0 表示整页',
        );
      }
      return _RasterRegion(
        0,
        0,
        geometry.width,
        geometry.height,
        isRegion: false,
      );
    }
    throw EngineException(
      EngineErrorCode.argument,
      '区域宽高必须同时为正；单边为 0 或负值是非法请求',
    );
  }

  /// Scale priority: output box (outWidth/outHeight) wins over scale.
  double _resolveScale(RasterRequest request, _RasterRegion region) {
    final outW = request.outWidth;
    final outH = request.outHeight;
    if (outW < 0 || outH < 0) {
      throw EngineException(EngineErrorCode.argument, '输出宽高不能为负');
    }
    double scale;
    if (outW > 0 && outH > 0) {
      scale = math.min(outW / region.width, outH / region.height);
    } else if (outW > 0) {
      scale = outW / region.width;
    } else if (outH > 0) {
      scale = outH / region.height;
    } else {
      scale = request.scale;
    }
    if (!scale.isFinite || !(scale > 0)) {
      throw EngineException(EngineErrorCode.argument, '缩放必须为正的有限数');
    }
    if (outW > 0 || outH > 0) {
      // ceil(extent * scale) must not exceed the requested box because of a
      // one-ulp floating point overshoot.
      scale *= 1.0 - 1e-12;
    }
    return scale;
  }

  int _resolveBudget(RasterRequest request) {
    final explicit = request.maxPixels;
    if (explicit != null) {
      if (explicit <= 0) {
        throw EngineException(EngineErrorCode.argument, '像素预算必须为正');
      }
      return explicit;
    }
    final outW = request.outWidth;
    final outH = request.outHeight;
    if (outW > 0 && outH > 0) {
      // Same default as the historical Dart path: enough for the requested
      // box with one extra row of rounding headroom, capped at 64 Mi pixels.
      return (outW * outH * 2).clamp(1 << 20, 1 << 26);
    }
    return 1 << 26;
  }

  @override
  Future<List<OutlineEntry>> outline() async {
    _ensureOpen();
    final out = calloc<Pointer<QwvOutlineEntry>>();
    final count = calloc<UintPtr>();
    try {
      final status = _b.outline(_doc, out, count);
      if (status != 0) {
        throw EngineException(mapStatus(status), 'outline failed ($status)');
      }
      final n = count.value;
      final base = out.value;
      if (base == nullptr || n == 0) return const [];
      final entries = <OutlineEntry>[];
      for (var i = 0; i < n; i++) {
        final entry = base[i];
        final titlePtr = entry.title;
        entries.add(
          OutlineEntry(
            title: titlePtr == nullptr ? '' : titlePtr.toDartString(),
            pageIndex: entry.pageIndex,
            depth: entry.depth,
            hasDestination: entry.hasDestination != 0,
          ),
        );
      }
      _b.outlineFree(base, n);
      return entries;
    } finally {
      calloc.free(out);
      calloc.free(count);
    }
  }

  @override
  Future<PageText> pageText(int page) async {
    _ensureOpen();
    final out = calloc<Pointer<QwvTextRun>>();
    final count = calloc<UintPtr>();
    try {
      final status = _b.pageText(_doc, page, out, count);
      if (status != 0) {
        throw EngineException(
          mapStatus(status),
          'page_text $page failed ($status)',
        );
      }
      final n = count.value;
      final base = out.value;
      if (base == nullptr || n == 0) {
        return PageText(page: page, runs: const []);
      }
      final runs = <TextRun>[];
      for (var i = 0; i < n; i++) {
        final run = base[i];
        final textPtr = run.text;
        final fontPtr = run.fontName;
        runs.add(
          TextRun(
            rect: PdfRect(run.x0, run.y0, run.x1, run.y1),
            text: textPtr == nullptr ? '' : textPtr.toDartString(),
            fontName: fontPtr == nullptr ? null : fontPtr.toDartString(),
            fontSize: run.fontSize,
            color: run.color,
            lineId: run.lineId,
            isImage: run.isImage != 0,
          ),
        );
      }
      _b.pageTextFree(base, n);
      return PageText(page: page, runs: runs);
    } finally {
      calloc.free(out);
      calloc.free(count);
    }
  }

  @override
  Future<void> close() async {
    if (_doc != nullptr) {
      _b.close(_doc);
      _doc = nullptr;
    }
    _open = false;
    _pageInfoCache.clear();
    _pageLabelsCache = null;
    _pageLabelsLoaded = false;
  }

  void _ensureOpen() {
    if (!_open || _doc == nullptr) {
      throw EngineException(EngineErrorCode.argument, '文档尚未打开');
    }
  }
}

/// `QwPdfViewEncryption` → [DocumentEncryption].  Unknown is sticky.
DocumentEncryption _mapEncryption(int value) {
  switch (value) {
    case 1:
      return DocumentEncryption.none;
    case 2:
      return DocumentEncryption.encrypted;
    default:
      return DocumentEncryption.unknown;
  }
}

/// `QwPdfViewLockState` → [DocumentLockState].
DocumentLockState _mapLockState(int value) {
  switch (value) {
    case 0:
      return DocumentLockState.unlocked;
    case 1:
      return DocumentLockState.locked;
    case 2:
      return DocumentLockState.wrongPassword;
    default:
      return DocumentLockState.unknown;
  }
}

/// `QwPdfViewPrintPermission` → [DocumentPrintPermission].
DocumentPrintPermission _mapPrintPermission(int value) {
  switch (value) {
    case 1:
      return DocumentPrintPermission.allowed;
    case 2:
      return DocumentPrintPermission.reducedQuality;
    case 3:
      return DocumentPrintPermission.denied;
    default:
      return DocumentPrintPermission.unknown;
  }
}

/// `QwPdfViewSession` → [DocumentSession].
DocumentSession _mapSession(int value) {
  switch (value) {
    case 1:
      return DocumentSession.none;
    case 2:
      return DocumentSession.user;
    case 3:
      return DocumentSession.owner;
    default:
      return DocumentSession.unknown;
  }
}

class _RasterRegion {
  const _RasterRegion(
    this.x,
    this.y,
    this.width,
    this.height, {
    required this.isRegion,
  });

  final double x;
  final double y;
  final double width;
  final double height;
  final bool isRegion;
}

/// `QwPdfViewPageLabel.style` → [PageLabelStyle]. Unknown values fall back to
/// decimal numbering, matching the C view mapping.
PageLabelStyle _mapPageLabelStyle(int value) {
  switch (value) {
    case 1:
      return PageLabelStyle.upperRoman;
    case 2:
      return PageLabelStyle.lowerRoman;
    case 3:
      return PageLabelStyle.upperAlpha;
    case 4:
      return PageLabelStyle.lowerAlpha;
    default:
      return PageLabelStyle.decimal;
  }
}

/// 内部三态结果；`null` 表示未检测或无法可靠判断。
class _DetectedContent {
  const _DetectedContent({
    this.hasText,
    this.hasVisibleText,
    this.hasSearchableText,
    this.hasTransparency,
    this.unknownReason = 0,
  });

  const _DetectedContent.unknown({this.unknownReason = 0})
    : hasText = null,
      hasVisibleText = null,
      hasSearchableText = null,
      hasTransparency = null;

  final bool? hasText;
  final bool? hasVisibleText;
  final bool? hasSearchableText;
  final bool? hasTransparency;
  final int unknownReason;
}

bool? _triState(int value) => value < 0 ? null : value != 0;

/// `QwStatus` → [EngineErrorCode]。映射固定，不可重排。
EngineErrorCode mapStatus(int status) {
  switch (status) {
    case -1:
      return EngineErrorCode.argument;
    case -2:
      return EngineErrorCode.limit;
    case -3:
      return EngineErrorCode.io;
    case -4:
    case -6:
    case -8:
      return EngineErrorCode.format;
    case -5:
    case -9:
      return EngineErrorCode.unsupported;
    case -11:
      return EngineErrorCode.limit;
    case -12:
      return EngineErrorCode.canceled;
    case -13:
      return EngineErrorCode.locked;
    case -14:
      return EngineErrorCode.internal;
    default:
      return EngineErrorCode.internal;
  }
}

/// Raw native metadata states -> typed Dart snapshot.
///
/// The integer values are the ABI 2 wire values:
///   info: 0 absent, 1 present, 2 invalid, 3 unavailable
///   field: 0 absent, 1 empty, 2 present, 3 invalid, 4 unavailable
/// Unknown values (for example from a future library) stay `unknown`.
DocumentMetadata _metadataFromNative(RawMetadataInfo? raw) {
  if (raw == null) return const DocumentMetadata();
  return DocumentMetadata(
    infoState: _mapMetadataInfoState(raw.infoState),
    title: _metadataField(raw.titleState, raw.title),
    author: _metadataField(raw.authorState, raw.author),
    subject: _metadataField(raw.subjectState, raw.subject),
    keywords: _metadataField(raw.keywordsState, raw.keywords),
    creator: _metadataField(raw.creatorState, raw.creator),
    producer: _metadataField(raw.producerState, raw.producer),
    created: _metadataField(raw.createdState, raw.created),
    modified: _metadataField(raw.modifiedState, raw.modified),
  );
}

MetadataInfoState _mapMetadataInfoState(int state) {
  switch (state) {
    case 0:
      return MetadataInfoState.absent;
    case 1:
      return MetadataInfoState.present;
    case 2:
      return MetadataInfoState.invalid;
    case 3:
      return MetadataInfoState.unavailable;
    default:
      return MetadataInfoState.unknown;
  }
}

MetadataField _metadataField(int state, String? value) {
  switch (state) {
    case 0:
      return const MetadataField.absent();
    case 1:
      return const MetadataField.empty();
    case 2:
      return value == null
          ? const MetadataField.invalid()
          : MetadataField.present(value);
    case 3:
      return const MetadataField.invalid();
    case 4:
      return const MetadataField.unavailable();
    default:
      return const MetadataField.unknown();
  }
}
