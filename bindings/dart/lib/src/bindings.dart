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

/// 我们自己的 stable ABI（见 native/quirewise_view_shim.c）。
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
          >('qwv_page_text_free');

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

  int? documentBytes(Pointer<Void> doc) => _documentBytes?.call(doc);

  int? repairCount(Pointer<Void> doc) => _repairCount?.call(doc);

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

  /// 区域/预算扩展入口。旧 ABI 2 动态库缺少该符号。
  ///
  /// 只有同时导出 `qwv_raster_page_ex` 才支持区域请求；`qwv_raster_abi_version`
  /// 是附加的能力探测（当前栅格 ABI 3）。旧库必须走整页回退，禁止把整页当局部。
  bool get supportsRasterRegion => _rasterPageEx != null;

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
/// 区域判定与越界裁剪在原生侧完成。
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
}

/// 与 `QwvRasterReport` 逐字段对应（`struct_size` 至少为布局大小）。
///
/// 前 9 字段为 U02 布局，尾部为 U03 外观诊断字段；legacy 路径下 `coverage`
/// 与 U03 字段按实现填 0。像素缓冲用 `qwv_raster_report_free` 或
/// `qwv_free_pixels` 释放。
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

/// native 库缺失时抛出；组合根据此回退到 Mock。
class QuirewiseLibraryMissing implements Exception {
  @override
  String toString() =>
      'Quirewise native library not found (set QUIREWISE_DLL or put quirewise.dll '
      'next to the executable)';
}
