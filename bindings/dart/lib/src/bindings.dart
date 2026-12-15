import 'dart:ffi';
import 'dart:io';

import 'package:ffi/ffi.dart';

/// Repair is opt-in. Only the reader selects index recovery by default.
enum QuirewiseRepairLevel {
  none(0),
  rebuildIndex(1),
  salvage(2),
  deep(3);

  const QuirewiseRepairLevel(this.value);
  final int value;
}

/// 我们自己的 stable ABI（见 native/include/quirewise/qwv.h 与
/// raster/bindings/quirewise_view_shim.c）。
///
/// 只导出 `qwv_*`；Quirewise 的 C 头文件变化不会穿透到这里。
final class QuirewiseBindings {
  QuirewiseBindings._(DynamicLibrary lib)
    : abiVersion = lib.lookupFunction<Int32 Function(), int Function()>(
        'qwv_abi_version',
      ),
      _open = lib.lookupFunction<_OpenNative, _OpenDart>('qwv_open_file'),
      _openWithRepair = lib.providesSymbol('qwv_open_file_with_repair')
          ? lib.lookupFunction<_OpenWithRepairNative, _OpenWithRepairDart>(
              'qwv_open_file_with_repair',
            )
          : null,
      _repairCount = lib.providesSymbol('qwv_repair_count')
          ? lib.lookupFunction<
              Size Function(Pointer<Void>),
              int Function(Pointer<Void>)
            >('qwv_repair_count')
          : null,
      _documentBytes = lib.providesSymbol('qwv_document_bytes')
          ? lib.lookupFunction<
              Size Function(Pointer<Void>),
              int Function(Pointer<Void>)
            >('qwv_document_bytes')
          : null,
      _unlock = lib.lookupFunction<_UnlockNative, _UnlockDart>('qwv_unlock'),
      _lockState = lib
          .lookupFunction<
            Int32 Function(Pointer<Void>),
            int Function(Pointer<Void>)
          >('qwv_lock_state'),
      _securityInfo = lib.providesSymbol('qwv_security_info')
          ? lib.lookupFunction<_SecurityInfoNative, _SecurityInfoDart>(
              'qwv_security_info',
            )
          : null,
      _pageCount = lib.lookupFunction<_PageCountNative, _PageCountDart>(
        'qwv_page_count',
      ),
      _pageInfo = lib.lookupFunction<_PageInfoNative, _PageInfoDart>(
        'qwv_page_info',
      ),
      _pageInfoEx = lib.providesSymbol('qwv_page_info_ex')
          ? lib.lookupFunction<_PageInfoExNative, _PageInfoExDart>(
              'qwv_page_info_ex',
            )
          : null,
      _viewPreferences = lib.providesSymbol('qwv_view_preferences')
          ? lib.lookupFunction<_ViewPreferencesNative, _ViewPreferencesDart>(
              'qwv_view_preferences',
            )
          : null,
      _pageLabels = lib.providesSymbol('qwv_page_labels')
          ? lib.lookupFunction<_PageLabelsNative, _PageLabelsDart>(
              'qwv_page_labels',
            )
          : null,
      _pageLabelsFree = lib.providesSymbol('qwv_page_labels_free')
          ? lib.lookupFunction<
              Void Function(Pointer<QwvPageLabelRange>, Size),
              void Function(Pointer<QwvPageLabelRange>, int)
            >('qwv_page_labels_free')
          : null,
      _raster = lib.lookupFunction<_RasterNative, _RasterDart>(
        'qwv_raster_page',
      ),
      _rasterReport =
          lib.providesSymbol('qwv_raster_page_report') &&
              lib.providesSymbol('qwv_raster_report_free')
          ? lib.lookupFunction<_RasterReportNative, _RasterReportDart>(
              'qwv_raster_page_report',
            )
          : null,
      _rasterReportFree =
          lib.providesSymbol('qwv_raster_page_report') &&
              lib.providesSymbol('qwv_raster_report_free')
          ? lib.lookupFunction<
              Void Function(Pointer<QwvRasterReport>),
              void Function(Pointer<QwvRasterReport>)
            >('qwv_raster_report_free')
          : null,
      _rasterCoverage = lib.providesSymbol('qwv_raster_diagnostic_coverage')
          ? lib.lookupFunction<Uint32 Function(), int Function()>(
              'qwv_raster_diagnostic_coverage',
            )
          : null,
      _rasterPageEx = lib.providesSymbol('qwv_raster_page_ex')
          ? lib.lookupFunction<_RasterPageExNative, _RasterPageExDart>(
              'qwv_raster_page_ex',
            )
          : null,
      _rasterAbiVersion = lib.providesSymbol('qwv_raster_abi_version')
          ? lib.lookupFunction<Int32 Function(), int Function()>(
              'qwv_raster_abi_version',
            )
          : null,
      _freePixels = lib
          .lookupFunction<
            Void Function(Pointer<Uint8>),
            void Function(Pointer<Uint8>)
          >('qwv_free_pixels'),
      _close = lib
          .lookupFunction<
            Void Function(Pointer<Void>),
            void Function(Pointer<Void>)
          >('qwv_close'),
      _outline = lib.lookupFunction<_OutlineNative, _OutlineDart>(
        'qwv_outline',
      ),
      _outlineFree = lib
          .lookupFunction<
            Void Function(Pointer<QwvOutlineEntry>, Size),
            void Function(Pointer<QwvOutlineEntry>, int)
          >('qwv_outline_free'),
      _pageText = lib.lookupFunction<_PageTextNative, _PageTextDart>(
        'qwv_page_text',
      ),
      _pageTextFree = lib
          .lookupFunction<
            Void Function(Pointer<QwvTextRun>, Size),
            void Function(Pointer<QwvTextRun>, int)
          >('qwv_page_text_free'),
      _metadataInfo =
          lib.providesSymbol('qwv_metadata_info') &&
              lib.providesSymbol('qwv_metadata_free')
          ? lib.lookupFunction<_MetadataInfoNative, _MetadataInfoDart>(
              'qwv_metadata_info',
            )
          : null,
      _metadataFree =
          lib.providesSymbol('qwv_metadata_info') &&
              lib.providesSymbol('qwv_metadata_free')
          ? lib.lookupFunction<_MetadataFreeNative, _MetadataFreeDart>(
              'qwv_metadata_free',
            )
          : null,
      _cancelCapabilities = lib.providesSymbol('qwv_cancel_capabilities')
          ? lib.lookupFunction<Uint32 Function(), int Function()>(
              'qwv_cancel_capabilities',
            )
          : null,
      _opOpen = lib.providesSymbol('qwv_operation_open')
          ? lib.lookupFunction<_OpOpenNative, _OpOpenDart>('qwv_operation_open')
          : null,
      _opCancel = lib.providesSymbol('qwv_operation_cancel')
          ? lib.lookupFunction<_OpCancelNative, _OpCancelDart>(
              'qwv_operation_cancel',
            )
          : null,
      _opState = lib.providesSymbol('qwv_operation_state')
          ? lib.lookupFunction<_OpStateNative, _OpStateDart>(
              'qwv_operation_state',
            )
          : null,
      _opRelease = lib.providesSymbol('qwv_operation_release')
          ? lib.lookupFunction<_OpReleaseNative, _OpReleaseDart>(
              'qwv_operation_release',
            )
          : null,
      _rasterCancellable = lib.providesSymbol('qwv_raster_page_cancellable')
          ? lib.lookupFunction<
              _RasterCancellableNative,
              _RasterCancellableDart
            >('qwv_raster_page_cancellable')
          : null,
      _pageContentFlags = lib.providesSymbol('qwv_page_content_flags')
          ? lib.lookupFunction<_PageContentFlagsNative, _PageContentFlagsDart>(
              'qwv_page_content_flags',
            )
          : null;

  final int Function() abiVersion;
  final _OpenDart _open;
  final _OpenWithRepairDart? _openWithRepair;
  final int Function(Pointer<Void>)? _repairCount;
  final int Function(Pointer<Void>)? _documentBytes;
  final _UnlockDart _unlock;
  final int Function(Pointer<Void>) _lockState;
  final _SecurityInfoDart? _securityInfo;
  final _PageCountDart _pageCount;
  final _PageInfoDart _pageInfo;
  final _PageInfoExDart? _pageInfoEx;
  final _ViewPreferencesDart? _viewPreferences;
  final _PageLabelsDart? _pageLabels;
  final void Function(Pointer<QwvPageLabelRange>, int)? _pageLabelsFree;
  final _RasterDart _raster;
  final _RasterReportDart? _rasterReport;
  final void Function(Pointer<QwvRasterReport>)? _rasterReportFree;
  final int Function()? _rasterCoverage;
  final _RasterPageExDart? _rasterPageEx;
  final int Function()? _rasterAbiVersion;
  final void Function(Pointer<Uint8>) _freePixels;
  final void Function(Pointer<Void>) _close;
  final _OutlineDart _outline;
  final void Function(Pointer<QwvOutlineEntry>, int) _outlineFree;
  final _PageTextDart _pageText;
  final void Function(Pointer<QwvTextRun>, int) _pageTextFree;
  final _MetadataInfoDart? _metadataInfo;
  final _MetadataFreeDart? _metadataFree;
  final int Function()? _cancelCapabilities;
  final _OpOpenDart? _opOpen;
  final _OpCancelDart? _opCancel;
  final _OpStateDart? _opState;
  final _OpReleaseDart? _opRelease;
  final _RasterCancellableDart? _rasterCancellable;
  final _PageContentFlagsDart? _pageContentFlags;

  static QuirewiseBindings? _cached;

  /// 依次尝试：`QUIREWISE_DLL` 环境变量 → 可执行文件目录 → 系统搜索路径。
  static QuirewiseBindings? tryLoad() {
    final cached = _cached;
    if (cached != null) return cached;

    final env = Platform.environment['QUIREWISE_DLL'];
    final exeDir = File(Platform.resolvedExecutable).parent.path;
    final names = Platform.isWindows
        ? <String>['quirewise.dll']
        : Platform.isMacOS
        ? <String>['libquirewise.dylib']
        : <String>['libquirewise.so'];

    final candidates = <String>[
      if (env != null && env.isNotEmpty) env,
      for (final n in names) '$exeDir${Platform.pathSeparator}$n',
      ...names,
    ];

    for (final path in candidates) {
      try {
        final loaded = QuirewiseBindings._(DynamicLibrary.open(path));
        _cached = loaded;
        return loaded;
      } on ArgumentError {
        continue;
      }
    }
    return null;
  }

  int open(
    Pointer<Utf8> path,
    Pointer<Utf8> password,
    Pointer<Pointer<Void>> outDoc, {
    QuirewiseRepairLevel repairLevel = QuirewiseRepairLevel.none,
  }) {
    // Older ABI 2 libraries can still open ordinary PDFs in strict mode.
    if (repairLevel != QuirewiseRepairLevel.none && supportsRepair) {
      return _openWithRepair!(path, password, repairLevel.value, outDoc);
    }
    return _open(path, password, outDoc);
  }

  bool get supportsRepair => _openWithRepair != null && _repairCount != null;

  bool get supportsDocumentBytes => _documentBytes != null;

  bool get supportsSecurityInfo => _securityInfo != null;

  /// 动态库是否提供单次操作取消（U07 增量 ABI 2 符号）。
  ///
  /// 统一库在 `usesEx` 路由中通过 `QwvRasterRequest.operation_id` 取消；
  /// 若动态库只有 U07 取消符号而没有统一 `ex`（U07-only 中间构建），
  /// `rasterize(operation:)` 会对整页请求回退到 `qwv_raster_page_cancellable`。
  /// 两种路径都要求本组符号齐全，缺符号时明确抛 unsupported。
  bool get supportsCancel =>
      _cancelCapabilities != null &&
      _opOpen != null &&
      _opCancel != null &&
      _opState != null &&
      _opRelease != null &&
      _rasterCancellable != null;

  /// 取消能力位：1 执行中、2 开始前、4 重复取消幂等、8 状态查询；旧库为 null。
  int? get cancelCapabilities => _cancelCapabilities?.call();

  /// 分配一个进程内唯一的单次操作标识；失败返回 0。
  int operationOpen() {
    final fn = _opOpen;
    if (fn == null) return 0;
    final out = calloc<Uint64>();
    try {
      final status = fn(out);
      if (status != 0) return 0;
      return out.value;
    } finally {
      calloc.free(out);
    }
  }

  /// 0 已接受、1 已请求、2 已完成（太晚）、3 未知操作、-1 参数错误。
  int operationCancel(int operationId) => _opCancel?.call(operationId) ?? -1;

  /// 返回 (state, status)；未知操作返回 null。
  ({int state, int status})? operationState(int operationId) {
    final fn = _opState;
    if (fn == null) return null;
    final state = calloc<Int32>();
    final status = calloc<Int32>();
    try {
      if (fn(operationId, state, status) != 0) return null;
      return (state: state.value, status: status.value);
    } finally {
      calloc.free(state);
      calloc.free(status);
    }
  }

  /// 0 已释放、1 未知、2 执行中不可释放。
  int operationRelease(int operationId) => _opRelease?.call(operationId) ?? -1;

  int rasterPageCancellable(
    Pointer<Void> doc,
    int page,
    double scale,
    int maxPixels,
    int allowTruncated,
    int operationId,
    Pointer<Pointer<Uint8>> pixels,
    Pointer<Int32> width,
    Pointer<Int32> height,
    Pointer<UintPtr> bytes,
    Pointer<UintPtr> skipped,
  ) => _rasterCancellable!(
    doc,
    page,
    scale,
    maxPixels,
    allowTruncated,
    operationId,
    pixels,
    width,
    height,
    bytes,
    skipped,
  );

  /// Extended page geometry (`qwv_page_info_ex`). Older ABI 2 libraries do not
  /// export it; their callers keep the raw boxes and /UserUnit unknown.
  bool get supportsPageInfoEx => _pageInfoEx != null;

  /// `/ViewerPreferences` query (`qwv_view_preferences`).
  bool get supportsViewerPreferences => _viewPreferences != null;

  /// `/PageLabels` query (`qwv_page_labels` + `qwv_page_labels_free`).
  bool get supportsPageLabels => _pageLabels != null && _pageLabelsFree != null;

  int? documentBytes(Pointer<Void> doc) => _documentBytes?.call(doc);

  int? repairCount(Pointer<Void> doc) => _repairCount?.call(doc);

  /// Whether the loaded ABI 2 library exports the additive document metadata
  /// query. Older libraries do not; callers keep metadata unknown in that case.
  bool get supportsMetadata => _metadataInfo != null && _metadataFree != null;

  /// Reads the metadata snapshot of [doc], copying every native string into a
  /// Dart value before freeing the temporary native allocation. Returns null
  /// when the library lacks the query or the native call fails.
  RawMetadataInfo? metadataInfo(Pointer<Void> doc) {
    final query = _metadataInfo;
    final release = _metadataFree;
    if (query == null || release == null) return null;
    final info = calloc<QwvMetadataInfo>();
    try {
      info.ref.structSize = sizeOf<QwvMetadataInfo>();
      if (query(doc, info) != 0) return null;
      String? text(Pointer<Utf8> pointer) =>
          pointer == nullptr ? null : pointer.toDartString();
      final raw = info.ref;
      return (
        infoState: raw.infoState,
        titleState: raw.titleState,
        title: text(raw.title),
        authorState: raw.authorState,
        author: text(raw.author),
        subjectState: raw.subjectState,
        subject: text(raw.subject),
        keywordsState: raw.keywordsState,
        keywords: text(raw.keywords),
        creatorState: raw.creatorState,
        creator: text(raw.creator),
        producerState: raw.producerState,
        producer: text(raw.producer),
        createdState: raw.createdState,
        created: text(raw.created),
        modifiedState: raw.modifiedState,
        modified: text(raw.modified),
      );
    } finally {
      release(info);
      calloc.free(info);
    }
  }

  int unlock(Pointer<Void> doc, Pointer<Utf8> password) =>
      _unlock(doc, password);

  int lockState(Pointer<Void> doc) => _lockState(doc);

  /// Optional additive symbol.  Returns null on an older ABI 2 library; the
  /// caller must then keep the encryption fact and print permission unknown.
  ({int encryption, int lockState, int printPermission, int session})?
  securityInfo(Pointer<Void> doc) {
    final function = _securityInfo;
    if (function == null) return null;
    final info = calloc<QwvSecurityInfo>();
    try {
      info.ref.structSize = sizeOf<QwvSecurityInfo>();
      if (function(doc, info) != 0) return null;
      return (
        encryption: info.ref.encryption,
        lockState: info.ref.lockState,
        printPermission: info.ref.printPermission,
        session: info.ref.session,
      );
    } finally {
      calloc.free(info);
    }
  }

  int pageCount(Pointer<Void> doc, Pointer<UintPtr> out) =>
      _pageCount(doc, out);

  int pageInfo(
    Pointer<Void> doc,
    int page,
    Pointer<Double> width,
    Pointer<Double> height,
    Pointer<Int32> rotation,
  ) => _pageInfo(doc, page, width, height, rotation);

  /// Extended geometry. Returns null when the symbol is missing (old library);
  /// otherwise `status` is the native result and the remaining fields are the
  /// raw boxes, /UserUnit, display size and normalised rotation.
  ({
    int status,
    int index,
    double mediaX0,
    double mediaY0,
    double mediaX1,
    double mediaY1,
    double cropX0,
    double cropY0,
    double cropX1,
    double cropY1,
    double width,
    double height,
    double userUnit,
    int hasCropBox,
    int rotation,
  })?
  pageInfoEx(Pointer<Void> doc, int page) {
    final function = _pageInfoEx;
    if (function == null) return null;
    final info = calloc<QwvPageInfoEx>();
    try {
      info.ref.structSize = sizeOf<QwvPageInfoEx>();
      final status = function(doc, page, info);
      return (
        status: status,
        index: info.ref.index,
        mediaX0: info.ref.mediaX0,
        mediaY0: info.ref.mediaY0,
        mediaX1: info.ref.mediaX1,
        mediaY1: info.ref.mediaY1,
        cropX0: info.ref.cropX0,
        cropY0: info.ref.cropY0,
        cropX1: info.ref.cropX1,
        cropY1: info.ref.cropY1,
        width: info.ref.width,
        height: info.ref.height,
        userUnit: info.ref.userUnit,
        hasCropBox: info.ref.hasCropBox,
        rotation: info.ref.rotation,
      );
    } finally {
      calloc.free(info);
    }
  }

  /// Viewer preferences. Returns null when the symbol is missing; otherwise
  /// `status` is the native result and the booleans are decoded from 0/1.
  ({
    int status,
    bool hideToolbar,
    bool hideMenubar,
    bool hideWindowUi,
    bool fitWindow,
    bool displayDocTitle,
    int direction,
    bool printScalingNone,
  })?
  viewerPreferences(Pointer<Void> doc) {
    final function = _viewPreferences;
    if (function == null) return null;
    final prefs = calloc<QwvViewPreferences>();
    try {
      prefs.ref.structSize = sizeOf<QwvViewPreferences>();
      final status = function(doc, prefs);
      return (
        status: status,
        hideToolbar: prefs.ref.hideToolbar != 0,
        hideMenubar: prefs.ref.hideMenubar != 0,
        hideWindowUi: prefs.ref.hideWindowUi != 0,
        fitWindow: prefs.ref.fitWindow != 0,
        displayDocTitle: prefs.ref.displayDocTitle != 0,
        direction: prefs.ref.direction,
        printScalingNone: prefs.ref.printScalingNone != 0,
      );
    } finally {
      calloc.free(prefs);
    }
  }

  /// Page label ranges. Returns null when the symbols are missing; otherwise
  /// `status` is the native result. Strings are copied before the native array
  /// is released, so the returned records own their values.
  ({
    int status,
    List<({int startPage, int style, int startNumber, String prefix})> ranges,
  })?
  pageLabels(Pointer<Void> doc) {
    final function = _pageLabels;
    final freeFunction = _pageLabelsFree;
    if (function == null || freeFunction == null) return null;
    final out = calloc<Pointer<QwvPageLabelRange>>();
    final count = calloc<UintPtr>();
    try {
      final status = function(doc, out, count);
      final base = out.value;
      final n = count.value;
      if (status != 0) {
        if (base != nullptr) freeFunction(base, n);
        return (status: status, ranges: const []);
      }
      final ranges =
          <({int startPage, int style, int startNumber, String prefix})>[];
      if (base != nullptr && n > 0) {
        for (var i = 0; i < n; i++) {
          final range = base[i];
          final prefixPtr = range.prefix;
          ranges.add((
            startPage: range.startPage,
            style: range.style,
            startNumber: range.startNumber,
            prefix: prefixPtr == nullptr ? '' : prefixPtr.toDartString(),
          ));
        }
        freeFunction(base, n);
      }
      return (status: 0, ranges: ranges);
    } finally {
      calloc.free(out);
      calloc.free(count);
    }
  }

  int rasterPage(
    Pointer<Void> doc,
    int page,
    double scale,
    int maxPixels,
    Pointer<Pointer<Uint8>> pixels,
    Pointer<Int32> width,
    Pointer<Int32> height,
    Pointer<UintPtr> bytes,
    Pointer<UintPtr> skipped,
  ) => _raster(
    doc,
    page,
    scale,
    maxPixels,
    pixels,
    width,
    height,
    bytes,
    skipped,
  );

  /// Additive diagnostics entry point. Older ABI 2 libraries lack it.
  bool get supportsRasterReport =>
      _rasterReport != null && _rasterReportFree != null;

  /// Bitmask of diagnostics this library can report, or null when unavailable.
  int? get rasterDiagnosticCoverage => _rasterCoverage?.call();

  int rasterPageReport(
    Pointer<Void> doc,
    int page,
    double scale,
    int maxPixels,
    bool allowTruncated,
    Pointer<QwvRasterReport> report,
  ) => _rasterReport!(
    doc,
    page,
    scale,
    maxPixels,
    allowTruncated ? 1 : 0,
    report,
  );

  void rasterReportFree(Pointer<QwvRasterReport> report) =>
      _rasterReportFree!(report);

  /// 统一区域/用途/预算/取消入口能力。
  ///
  /// 集成后的 `qwv_raster_page_ex` 使用本绑定的 80 字节 `QwvRasterRequest`
  /// （U04 72B + operation_id）并填写 80 字节 `QwvRasterReport`。因此路由
  /// 将 `qwv_raster_page_ex` 与统一报告符号（`qwv_raster_page_report` /
  /// `qwv_raster_report_free`）一起作为能力标记：早期只导出 72B `ex` 的中间
  /// 构建不在此绑定的支持范围；发行基线（e95a547）两者都没有。旧库必须走
  /// 整页回退（或 U02 报告入口），禁止把整页当局部。
  bool get supportsRasterRegion =>
      _rasterPageEx != null &&
      _rasterReport != null &&
      _rasterReportFree != null;

  int? get rasterAbiVersion => _rasterAbiVersion?.call();

  int rasterPageEx(
    Pointer<Void> doc,
    int page,
    Pointer<QwvRasterRequest> request,
    Pointer<QwvRasterReport> report,
  ) => _rasterPageEx!(doc, page, request, report);

  void freePixels(Pointer<Uint8> pixels) => _freePixels(pixels);

  void close(Pointer<Void> doc) => _close(doc);

  int outline(
    Pointer<Void> doc,
    Pointer<Pointer<QwvOutlineEntry>> out,
    Pointer<UintPtr> count,
  ) => _outline(doc, out, count);

  void outlineFree(Pointer<QwvOutlineEntry> entries, int count) =>
      _outlineFree(entries, count);

  int pageText(
    Pointer<Void> doc,
    int page,
    Pointer<Pointer<QwvTextRun>> out,
    Pointer<UintPtr> count,
  ) => _pageText(doc, page, out, count);

  void pageTextFree(Pointer<QwvTextRun> runs, int count) =>
      _pageTextFree(runs, count);

  /// 旧 ABI 2 动态库没有 `qwv_page_content_flags` 时为 false；内容字段必须
  /// 保持未知，不得转成 false/true。
  bool get supportsPageContentFlags => _pageContentFlags != null;

  /// 页面内容标志（三态整数：-1 未知 / 0 无 / 1 有）。缺符号或调用失败时
  /// 返回 null；调用方不得把 null 当作“无文字/无透明”。
  ({
    int hasText,
    int hasVisibleText,
    int hasSearchableText,
    int hasTransparency,
    int unknownReason,
  })?
  pageContentFlags(Pointer<Void> doc, int page) {
    final fn = _pageContentFlags;
    if (fn == null) return null;
    final out = calloc<QwvPageContentFlags>();
    try {
      out.ref.structSize = sizeOf<QwvPageContentFlags>();
      final status = fn(doc, page, out);
      if (status != 0) return null;
      return (
        hasText: out.ref.hasText,
        hasVisibleText: out.ref.hasVisibleText,
        hasSearchableText: out.ref.hasSearchableText,
        hasTransparency: out.ref.hasTransparency,
        unknownReason: out.ref.unknownReason,
      );
    } finally {
      calloc.free(out);
    }
  }
}

/// 与 `QwvOutlineEntry` 逐字段对应。
final class QwvOutlineEntry extends Struct {
  external Pointer<Utf8> title;

  @Size()
  external int pageIndex;

  @Int32()
  external int depth;

  @Int32()
  external int hasDestination;

  @Int32()
  external int hasXy;

  @Double()
  external double x;

  @Double()
  external double y;
}

/// 与 `QwvTextRun` 逐字段对应（坐标 y 向上，单位 pt）。
final class QwvTextRun extends Struct {
  @Double()
  external double x0;

  @Double()
  external double y0;

  @Double()
  external double x1;

  @Double()
  external double y1;

  external Pointer<Utf8> text;

  external Pointer<Utf8> fontName;

  @Double()
  external double fontSize;

  @Uint32()
  external int color;

  @Size()
  external int lineId;

  @Int32()
  external int isImage;
}

/// 与 `QwvSecurityInfo` 逐字段对应；新增能力，字段顺序不可变。
final class QwvSecurityInfo extends Struct {
  @Size()
  external int structSize;

  @Int32()
  external int encryption;

  @Int32()
  external int lockState;

  @Int32()
  external int printPermission;

  @Int32()
  external int session;
}

/// 与 `QwvRasterRequest` 逐字段对应（`struct_size` 必须为布局大小）。
///
/// `region_*` 是显示空间（旋转裁剪后页面左上原点、y 向下）的显示点坐标；
/// 区域判定与越界裁剪在原生侧完成。`operationId` 为 0 表示无取消；否则来自
/// `qwv_operation_open()`（U07）。x64 下 `sizeof == 80`：U04 的 72 字节布局
/// 之后追加 8 字节 operation_id。
final class QwvRasterRequest extends Struct {
  @Size()
  external int structSize;

  @Double()
  external double scale;

  @Size()
  external int maxPixels;

  @Int32()
  external int allowTruncated;

  @Int32()
  external int purpose;

  @Int32()
  external int hasRegion;

  @Double()
  external double regionX;

  @Double()
  external double regionY;

  @Double()
  external double regionWidth;

  @Double()
  external double regionHeight;

  @Uint64()
  external int operationId;
}

/// 与 `QwvRasterReport` 逐字段对应（`struct_size` 至少为布局大小）。
///
/// 前 9 字段为 U02 布局，尾部为 U03 外观诊断字段；legacy 路径下 `coverage`
/// 与 U03 字段按实现填 0。像素缓冲用 `qwv_raster_report_free` 或
/// `qwv_free_pixels` 释放。x64 下 `sizeof == 80`。
final class QwvRasterReport extends Struct {
  @Size()
  external int structSize;

  external Pointer<Uint8> pixels;

  @Int32()
  external int width;

  @Int32()
  external int height;

  @Size()
  external int bytes;

  @Size()
  external int opsApplied;

  @Size()
  external int opsSkipped;

  @Int32()
  external int truncated;

  @Uint32()
  external int coverage;

  @Size()
  external int annotationsMissingAppearance;

  @Size()
  external int widgetsMissingAppearance;

  @Int32()
  external int needsAppearances;
}

/// Raw metadata state/string tuple copied out of the native query.
typedef RawMetadataInfo = ({
  int infoState,
  int titleState,
  String? title,
  int authorState,
  String? author,
  int subjectState,
  String? subject,
  int keywordsState,
  String? keywords,
  int creatorState,
  String? creator,
  int producerState,
  String? producer,
  int createdState,
  String? created,
  int modifiedState,
  String? modified,
});

/// 与 `QwvMetadataInfo` 逐字段对应（ABI 2 追加能力）。
final class QwvMetadataInfo extends Struct {
  @Size()
  external int structSize;

  @Int32()
  external int infoState;

  @Int32()
  external int titleState;

  @Int32()
  external int authorState;

  @Int32()
  external int subjectState;

  @Int32()
  external int keywordsState;

  @Int32()
  external int creatorState;

  @Int32()
  external int producerState;

  @Int32()
  external int createdState;

  @Int32()
  external int modifiedState;

  external Pointer<Utf8> title;

  external Pointer<Utf8> author;

  external Pointer<Utf8> subject;

  external Pointer<Utf8> keywords;

  external Pointer<Utf8> creator;

  external Pointer<Utf8> producer;

  external Pointer<Utf8> created;

  external Pointer<Utf8> modified;
}

typedef _OpenNative =
    Int32 Function(Pointer<Utf8>, Pointer<Utf8>, Pointer<Pointer<Void>>);
typedef _OpenDart =
    int Function(Pointer<Utf8>, Pointer<Utf8>, Pointer<Pointer<Void>>);

typedef _OpenWithRepairNative =
    Int32 Function(Pointer<Utf8>, Pointer<Utf8>, Int32, Pointer<Pointer<Void>>);
typedef _OpenWithRepairDart =
    int Function(Pointer<Utf8>, Pointer<Utf8>, int, Pointer<Pointer<Void>>);

typedef _UnlockNative = Int32 Function(Pointer<Void>, Pointer<Utf8>);
typedef _UnlockDart = int Function(Pointer<Void>, Pointer<Utf8>);

typedef _SecurityInfoNative =
    Int32 Function(Pointer<Void>, Pointer<QwvSecurityInfo>);
typedef _SecurityInfoDart =
    int Function(Pointer<Void>, Pointer<QwvSecurityInfo>);

typedef _PageCountNative = Int32 Function(Pointer<Void>, Pointer<UintPtr>);
typedef _PageCountDart = int Function(Pointer<Void>, Pointer<UintPtr>);

typedef _PageInfoNative =
    Int32 Function(
      Pointer<Void>,
      UintPtr,
      Pointer<Double>,
      Pointer<Double>,
      Pointer<Int32>,
    );
typedef _PageInfoDart =
    int Function(
      Pointer<Void>,
      int,
      Pointer<Double>,
      Pointer<Double>,
      Pointer<Int32>,
    );

typedef _RasterNative =
    Int32 Function(
      Pointer<Void>,
      UintPtr,
      Double,
      UintPtr,
      Pointer<Pointer<Uint8>>,
      Pointer<Int32>,
      Pointer<Int32>,
      Pointer<UintPtr>,
      Pointer<UintPtr>,
    );
typedef _RasterDart =
    int Function(
      Pointer<Void>,
      int,
      double,
      int,
      Pointer<Pointer<Uint8>>,
      Pointer<Int32>,
      Pointer<Int32>,
      Pointer<UintPtr>,
      Pointer<UintPtr>,
    );

typedef _RasterReportNative =
    Int32 Function(
      Pointer<Void>,
      UintPtr,
      Double,
      UintPtr,
      Int32,
      Pointer<QwvRasterReport>,
    );
typedef _RasterReportDart =
    int Function(
      Pointer<Void>,
      int,
      double,
      int,
      int,
      Pointer<QwvRasterReport>,
    );

typedef _RasterPageExNative =
    Int32 Function(
      Pointer<Void>,
      UintPtr,
      Pointer<QwvRasterRequest>,
      Pointer<QwvRasterReport>,
    );
typedef _RasterPageExDart =
    int Function(
      Pointer<Void>,
      int,
      Pointer<QwvRasterRequest>,
      Pointer<QwvRasterReport>,
    );

typedef _OutlineNative =
    Int32 Function(
      Pointer<Void>,
      Pointer<Pointer<QwvOutlineEntry>>,
      Pointer<UintPtr>,
    );
typedef _OutlineDart =
    int Function(
      Pointer<Void>,
      Pointer<Pointer<QwvOutlineEntry>>,
      Pointer<UintPtr>,
    );

typedef _PageTextNative =
    Int32 Function(
      Pointer<Void>,
      UintPtr,
      Pointer<Pointer<QwvTextRun>>,
      Pointer<UintPtr>,
    );
typedef _PageTextDart =
    int Function(
      Pointer<Void>,
      int,
      Pointer<Pointer<QwvTextRun>>,
      Pointer<UintPtr>,
    );

typedef _MetadataInfoNative =
    Int32 Function(Pointer<Void>, Pointer<QwvMetadataInfo>);
typedef _MetadataInfoDart =
    int Function(Pointer<Void>, Pointer<QwvMetadataInfo>);

typedef _MetadataFreeNative = Void Function(Pointer<QwvMetadataInfo>);
typedef _MetadataFreeDart = void Function(Pointer<QwvMetadataInfo>);

typedef _OpOpenNative = Int32 Function(Pointer<Uint64>);
typedef _OpOpenDart = int Function(Pointer<Uint64>);

typedef _OpCancelNative = Int32 Function(Uint64);
typedef _OpCancelDart = int Function(int);

typedef _OpStateNative = Int32 Function(Uint64, Pointer<Int32>, Pointer<Int32>);
typedef _OpStateDart = int Function(int, Pointer<Int32>, Pointer<Int32>);

typedef _OpReleaseNative = Int32 Function(Uint64);
typedef _OpReleaseDart = int Function(int);

typedef _RasterCancellableNative =
    Int32 Function(
      Pointer<Void>,
      UintPtr,
      Double,
      UintPtr,
      Int32,
      Uint64,
      Pointer<Pointer<Uint8>>,
      Pointer<Int32>,
      Pointer<Int32>,
      Pointer<UintPtr>,
      Pointer<UintPtr>,
    );
typedef _RasterCancellableDart =
    int Function(
      Pointer<Void>,
      int,
      double,
      int,
      int,
      int,
      Pointer<Pointer<Uint8>>,
      Pointer<Int32>,
      Pointer<Int32>,
      Pointer<UintPtr>,
      Pointer<UintPtr>,
    );

typedef _PageContentFlagsNative =
    Int32 Function(Pointer<Void>, Size, Pointer<QwvPageContentFlags>);
typedef _PageContentFlagsDart =
    int Function(Pointer<Void>, int, Pointer<QwvPageContentFlags>);

/// native 库缺失时抛出；组合根据此回退到 Mock。
class QuirewiseLibraryMissing implements Exception {
  @override
  String toString() =>
      'Quirewise native library not found (set QUIREWISE_DLL or put quirewise.dll '
      'next to the executable)';
}

/// 与 `QwvPageInfoEx` 逐字段对应（U08 追加能力，字段顺序不可变）。
///
/// 原始矩形 `media_*` / `crop_*` 是 PDF 用户空间（未旋转、未乘 UserUnit）；
/// `width` / `height` 是显示点尺寸（旋转后 CropBox × UserUnit，只乘一次）。
final class QwvPageInfoEx extends Struct {
  @Size()
  external int structSize;

  @Size()
  external int index;

  @Double()
  external double mediaX0;

  @Double()
  external double mediaY0;

  @Double()
  external double mediaX1;

  @Double()
  external double mediaY1;

  @Double()
  external double cropX0;

  @Double()
  external double cropY0;

  @Double()
  external double cropX1;

  @Double()
  external double cropY1;

  @Double()
  external double width;

  @Double()
  external double height;

  @Double()
  external double userUnit;

  @Int32()
  external int hasCropBox;

  @Int32()
  external int rotation;
}

/// 与 `QwvViewPreferences` 逐字段对应（U08 追加能力）。
final class QwvViewPreferences extends Struct {
  @Size()
  external int structSize;

  @Int32()
  external int hideToolbar;

  @Int32()
  external int hideMenubar;

  @Int32()
  external int hideWindowUi;

  @Int32()
  external int fitWindow;

  @Int32()
  external int displayDocTitle;

  @Int32()
  external int direction;

  @Int32()
  external int printScalingNone;
}

/// 与 `QwvPageLabelRange` 逐字段对应（U08 追加能力）。
final class QwvPageLabelRange extends Struct {
  @Size()
  external int startPage;

  @Int32()
  external int style;

  @Int32()
  external int startNumber;

  external Pointer<Utf8> prefix;
}

/// 与 `QwvPageContentFlags` 逐字段对应（x64 下 32 字节）。
///
/// 字段为三态：-1 未确定/无法可靠判断，0 无，1 有。调用方必须把 -1 当作
/// 未知，不得当作 false。
final class QwvPageContentFlags extends Struct {
  @Size()
  external int structSize;

  @Int32()
  external int hasText;

  @Int32()
  external int hasVisibleText;

  @Int32()
  external int hasSearchableText;

  @Int32()
  external int hasTransparency;

  @Uint32()
  external int unknownReason;
}

typedef _PageInfoExNative =
    Int32 Function(Pointer<Void>, UintPtr, Pointer<QwvPageInfoEx>);
typedef _PageInfoExDart =
    int Function(Pointer<Void>, int, Pointer<QwvPageInfoEx>);

typedef _ViewPreferencesNative =
    Int32 Function(Pointer<Void>, Pointer<QwvViewPreferences>);
typedef _ViewPreferencesDart =
    int Function(Pointer<Void>, Pointer<QwvViewPreferences>);

typedef _PageLabelsNative =
    Int32 Function(
      Pointer<Void>,
      Pointer<Pointer<QwvPageLabelRange>>,
      Pointer<UintPtr>,
    );
typedef _PageLabelsDart =
    int Function(
      Pointer<Void>,
      Pointer<Pointer<QwvPageLabelRange>>,
      Pointer<UintPtr>,
    );
