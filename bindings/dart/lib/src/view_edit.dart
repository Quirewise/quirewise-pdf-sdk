// Optional Dart FFI consumer for the PDF SDK view edit/scan API.
//
// The library under test is a shared build of Quirewise::PdfView compiled
// with QUIREWISE_PDF_SDK_BUILD_EDIT=ON (and PDF EDIT+SCAN).  It is selected
// explicitly with `QUIREWISE_PDF_VIEW_DLL` or [ViewEditNative.load].  This
// binding is additive to the ABI 3 `quirewise.dll` surface in
// `quirewise_pdf.dart`; it never loads an ABI 3 native library as a fallback.

import 'dart:convert';
import 'dart:ffi';
import 'dart:io';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

part 'view_edit_geometry.dart';

/// Raised when the optional view edit shared library cannot be loaded.
class ViewEditLibraryException implements Exception {
  ViewEditLibraryException(this.message);
  final String message;
  @override
  String toString() => 'ViewEditLibraryException: $message';
}

/// Raised when a required view edit symbol is absent.
class ViewEditSymbolMissingException extends ViewEditLibraryException {
  ViewEditSymbolMissingException(this.libraryPath, this.symbol)
    : super('library $libraryPath does not export $symbol');
  final String libraryPath;
  final String symbol;
}

/// A native view edit call returned a non-zero QwStatus.
class ViewEditStatusException implements Exception {
  ViewEditStatusException({
    required this.operation,
    required this.status,
    required this.code,
    required this.message,
  });

  final String operation;
  final int status;
  final String code;
  final String message;

  @override
  String toString() {
    final suffix = code.isEmpty ? '' : ' [$code]';
    return 'ViewEditStatusException: $operation failed ($status)$suffix: '
        '$message';
  }
}

/// Mirrors QwError (fixed 976-byte 64-bit native layout).
final class ViewEditErrorNative extends Struct {
  @Int32()
  external int status;

  @Int32()
  external int category;

  @Array<Uint8>(64)
  external Array<Uint8> code;

  @Array<Uint8>(512)
  external Array<Uint8> message;

  @Array<Uint8>(128)
  external Array<Uint8> location;

  @Int32()
  external int recoverable;

  @Int32()
  external int partial;

  @Array<Uint8>(256)
  external Array<Uint8> remediation;
}

final class ViewEditDrawInfoNative extends Struct {
  @Size()
  external int structSize;

  @Uint64()
  external int instanceId;

  @Size()
  external int pageIndex;

  @Uint32()
  external int width;

  @Uint32()
  external int height;

  @Int32()
  external int bitsPerComponent;

  @Int32()
  external int components;

  @Int32()
  external int editable;
}

final class ViewEditScanDetectionNative extends Struct {
  @Size()
  external int structSize;

  @Int32()
  external int eligible;

  @Int32()
  external int detected;

  @Uint32()
  external int detectionState;

  @Double()
  external double baselineAngleDegrees;

  @Double()
  external double correctionAngleDegrees;

  @Double()
  external double confidence;

  @Uint64()
  external int inkPixels;

  @Uint32()
  external int width;

  @Uint32()
  external int height;

  @Uint64()
  external int drawInstanceId;

  @Array<Uint8>(64)
  external Array<Uint8> reason;
}

final class ViewEditScanPreviewNative extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int detectionState;

  @Double()
  external double baselineAngleDegrees;

  @Double()
  external double correctionAngleDegrees;

  @Double()
  external double confidence;

  @Uint64()
  external int inkPixels;

  @Uint64()
  external int drawInstanceId;

  @Uint32()
  external int sourceWidth;

  @Uint32()
  external int sourceHeight;

  @Uint32()
  external int rotatedWidth;

  @Uint32()
  external int rotatedHeight;

  @Uint32()
  external int cropX;

  @Uint32()
  external int cropY;

  @Uint32()
  external int width;

  @Uint32()
  external int height;

  external Pointer<Uint8> pixels;

  @Size()
  external int pixelsSize;

  @Array<Uint8>(64)
  external Array<Uint8> reason;
}

final class ViewEditScanApplyInfoNative extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int detectionState;

  @Double()
  external double baselineAngleDegrees;

  @Double()
  external double correctionAngleDegrees;

  @Double()
  external double confidence;

  @Uint64()
  external int inkPixels;

  @Uint64()
  external int drawInstanceId;

  @Uint32()
  external int width;

  @Uint32()
  external int height;
}

final class ViewEditScanReframeInfoNative extends Struct {
  @Size()
  external int structSize;

  @Double()
  external double placedX0;

  @Double()
  external double placedY0;

  @Double()
  external double placedX1;

  @Double()
  external double placedY1;

  @Array<Double>(4)
  external Array<Double> mediaBox;

  @Array<Double>(4)
  external Array<Double> cropBox;

  @Array<Double>(4)
  external Array<Double> newMediaBox;

  @Array<Double>(4)
  external Array<Double> newCropBox;

  @Int32()
  external int mediaExpanded;

  @Int32()
  external int cropExpanded;

  @Int32()
  external int cropWritten;

  @Array<Uint8>(64)
  external Array<Uint8> reason;
}

String _asciiString(Array<Uint8> array, int length) {
  final bytes = <int>[];
  for (var i = 0; i < length; i++) {
    final value = array[i];
    if (value == 0) break;
    bytes.add(value);
  }
  return String.fromCharCodes(bytes);
}

String _utf8String(Array<Uint8> array, int length) {
  final bytes = <int>[];
  for (var i = 0; i < length; i++) {
    final value = array[i];
    if (value == 0) break;
    bytes.add(value);
  }
  return utf8.decode(bytes, allowMalformed: true);
}

/// One draw descriptor returned by [ViewEditDocument.drawAt]/[findDraw].
class ViewEditDrawInfo {
  const ViewEditDrawInfo({
    required this.instanceId,
    required this.pageIndex,
    required this.width,
    required this.height,
    required this.bitsPerComponent,
    required this.components,
    required this.editable,
  });

  final int instanceId;
  final int pageIndex;
  final int width;
  final int height;
  final int bitsPerComponent;
  final int components;
  final int editable;
}

class ViewEditScanDetection {
  const ViewEditScanDetection({
    required this.eligible,
    required this.detected,
    required this.detectionState,
    required this.baselineAngleDegrees,
    required this.correctionAngleDegrees,
    required this.confidence,
    required this.inkPixels,
    required this.width,
    required this.height,
    required this.drawInstanceId,
    required this.reason,
  });

  final int eligible;
  final int detected;
  final int detectionState;
  final double baselineAngleDegrees;
  final double correctionAngleDegrees;
  final double confidence;
  final int inkPixels;
  final int width;
  final int height;
  final int drawInstanceId;
  final String reason;
}

class ViewEditScanPreview {
  const ViewEditScanPreview({
    required this.detectionState,
    required this.baselineAngleDegrees,
    required this.correctionAngleDegrees,
    required this.confidence,
    required this.inkPixels,
    required this.drawInstanceId,
    required this.sourceWidth,
    required this.sourceHeight,
    required this.rotatedWidth,
    required this.rotatedHeight,
    required this.cropX,
    required this.cropY,
    required this.width,
    required this.height,
    required this.pixels,
    required this.reason,
  });

  final int detectionState;
  final double baselineAngleDegrees;
  final double correctionAngleDegrees;
  final double confidence;
  final int inkPixels;
  final int drawInstanceId;
  final int sourceWidth;
  final int sourceHeight;
  final int rotatedWidth;
  final int rotatedHeight;
  final int cropX;
  final int cropY;
  final int width;
  final int height;
  final Uint8List pixels;
  final String reason;
}

class ViewEditScanApplyInfo {
  const ViewEditScanApplyInfo({
    required this.detectionState,
    required this.baselineAngleDegrees,
    required this.correctionAngleDegrees,
    required this.confidence,
    required this.inkPixels,
    required this.drawInstanceId,
    required this.width,
    required this.height,
  });

  final int detectionState;
  final double baselineAngleDegrees;
  final double correctionAngleDegrees;
  final double confidence;
  final int inkPixels;
  final int drawInstanceId;
  final int width;
  final int height;
}

/// Page-box reframe result returned by [ViewEditDocument.scanReframeExpanded].
class ViewEditScanReframeInfo {
  const ViewEditScanReframeInfo({
    required this.placedX0,
    required this.placedY0,
    required this.placedX1,
    required this.placedY1,
    required this.mediaBox,
    required this.cropBox,
    required this.newMediaBox,
    required this.newCropBox,
    required this.mediaExpanded,
    required this.cropExpanded,
    required this.cropWritten,
    required this.reason,
  });

  final double placedX0;
  final double placedY0;
  final double placedX1;
  final double placedY1;
  final List<double> mediaBox;
  final List<double> cropBox;
  final List<double> newMediaBox;
  final List<double> newCropBox;
  final int mediaExpanded;
  final int cropExpanded;
  final int cropWritten;
  final String reason;
}

typedef _OpenN =
    Int32 Function(
      Pointer<Uint8>,
      Size,
      Pointer<Void>,
      Pointer<Pointer<Void>>,
      Pointer<ViewEditErrorNative>,
    );
typedef _OpenD =
    int Function(
      Pointer<Uint8>,
      int,
      Pointer<Void>,
      Pointer<Pointer<Void>>,
      Pointer<ViewEditErrorNative>,
    );
typedef _CloseN = Void Function(Pointer<Void>);
typedef _CloseD = void Function(Pointer<Void>);
typedef _VoidToSizeN = Size Function(Pointer<Void>);
typedef _VoidToSizeD = int Function(Pointer<Void>);
typedef _DrawAtN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Pointer<ViewEditDrawInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _DrawAtD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<ViewEditDrawInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _FindDrawN =
    Int32 Function(
      Pointer<Void>,
      Uint64,
      Pointer<ViewEditDrawInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _FindDrawD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<ViewEditDrawInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ReadPixelsN =
    Int32 Function(
      Pointer<Void>,
      Uint64,
      Pointer<Pointer<Uint8>>,
      Pointer<Size>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ReadPixelsD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<Pointer<Uint8>>,
      Pointer<Size>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ReplaceRgbaN =
    Int32 Function(
      Pointer<Void>,
      Uint64,
      Uint32,
      Uint32,
      Pointer<Uint8>,
      Size,
      Pointer<ViewEditErrorNative>,
    );
typedef _ReplaceRgbaD =
    int Function(
      Pointer<Void>,
      int,
      int,
      int,
      Pointer<Uint8>,
      int,
      Pointer<ViewEditErrorNative>,
    );
typedef _ReplaceGrayN =
    Int32 Function(
      Pointer<Void>,
      Uint64,
      Uint32,
      Uint32,
      Pointer<Uint8>,
      Size,
      Pointer<Uint8>,
      Size,
      Pointer<ViewEditErrorNative>,
    );
typedef _ReplaceGrayD =
    int Function(
      Pointer<Void>,
      int,
      int,
      int,
      Pointer<Uint8>,
      int,
      Pointer<Uint8>,
      int,
      Pointer<ViewEditErrorNative>,
    );
typedef _RotateDrawN =
    Int32 Function(Pointer<Void>, Uint64, Int32, Pointer<ViewEditErrorNative>);
typedef _RotateDrawD =
    int Function(Pointer<Void>, int, int, Pointer<ViewEditErrorNative>);
typedef _RotatePageN =
    Int32 Function(Pointer<Void>, Size, Int32, Pointer<ViewEditErrorNative>);
typedef _RotatePageD =
    int Function(Pointer<Void>, int, int, Pointer<ViewEditErrorNative>);
typedef _VoidToIntN = Int32 Function(Pointer<Void>);
typedef _VoidToIntD = int Function(Pointer<Void>);
typedef _ErrorOpN = Int32 Function(Pointer<Void>, Pointer<ViewEditErrorNative>);
typedef _ErrorOpD = int Function(Pointer<Void>, Pointer<ViewEditErrorNative>);
typedef _WriteN =
    Int32 Function(
      Pointer<Void>,
      Pointer<Pointer<Uint8>>,
      Pointer<Size>,
      Pointer<ViewEditErrorNative>,
    );
typedef _WriteD =
    int Function(
      Pointer<Void>,
      Pointer<Pointer<Uint8>>,
      Pointer<Size>,
      Pointer<ViewEditErrorNative>,
    );
typedef _FreeN = Void Function(Pointer<Void>);
typedef _FreeD = void Function(Pointer<Void>);
typedef _ScanDetectN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Pointer<ViewEditScanDetectionNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanDetectD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<ViewEditScanDetectionNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanPreviewN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Pointer<ViewEditScanPreviewNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanPreviewD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<ViewEditScanPreviewNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanDestroyN = Void Function(Pointer<ViewEditScanPreviewNative>);
typedef _ScanDestroyD = void Function(Pointer<ViewEditScanPreviewNative>);
typedef _ScanApplyN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Pointer<ViewEditScanApplyInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanApplyD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<ViewEditScanApplyInfoNative>,
      Pointer<ViewEditErrorNative>,
    );

typedef _ScanReframeN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Pointer<ViewEditScanReframeInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanReframeD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<ViewEditScanReframeInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ReplaceImage8N =
    Int32 Function(
      Pointer<Void>,
      Uint64,
      Uint32,
      Uint32,
      Int32,
      Pointer<Uint8>,
      Size,
      Uint32,
      Int32,
      Pointer<ViewEditErrorNative>,
    );
typedef _ReplaceImage8D =
    int Function(
      Pointer<Void>,
      int,
      int,
      int,
      int,
      Pointer<Uint8>,
      int,
      int,
      int,
      Pointer<ViewEditErrorNative>,
    );

/// Loaded optional view edit shared library and its direct FFI symbols.
class ViewEditNative {
  ViewEditNative._(this.libraryPath, DynamicLibrary library)
    : _open = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_open_memory',
        (f, s) => f.lookupFunction<_OpenN, _OpenD>(s),
      ),
      _close = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_close',
        (f, s) => f.lookupFunction<_CloseN, _CloseD>(s),
      ),
      _pageCount = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_page_count',
        (f, s) => f.lookupFunction<_VoidToSizeN, _VoidToSizeD>(s),
      ),
      _drawCount = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_draw_count',
        (f, s) => f.lookupFunction<_VoidToSizeN, _VoidToSizeD>(s),
      ),
      _drawAt = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_draw_at',
        (f, s) => f.lookupFunction<_DrawAtN, _DrawAtD>(s),
      ),
      _findDraw = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_find_draw',
        (f, s) => f.lookupFunction<_FindDrawN, _FindDrawD>(s),
      ),
      _readPixels = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_read_pixels',
        (f, s) => f.lookupFunction<_ReadPixelsN, _ReadPixelsD>(s),
      ),
      _replaceRgba = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_replace_draw_rgba8',
        (f, s) => f.lookupFunction<_ReplaceRgbaN, _ReplaceRgbaD>(s),
      ),
      _replaceGray = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_replace_draw_gray8_alpha',
        (f, s) => f.lookupFunction<_ReplaceGrayN, _ReplaceGrayD>(s),
      ),
      _rotateDraw = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_rotate_draw',
        (f, s) => f.lookupFunction<_RotateDrawN, _RotateDrawD>(s),
      ),
      _pageRotate = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_page_rotate',
        (f, s) => f.lookupFunction<_RotatePageN, _RotatePageD>(s),
      ),
      _canUndo = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_can_undo',
        (f, s) => f.lookupFunction<_VoidToIntN, _VoidToIntD>(s),
      ),
      _canRedo = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_can_redo',
        (f, s) => f.lookupFunction<_VoidToIntN, _VoidToIntD>(s),
      ),
      _undo = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_undo',
        (f, s) => f.lookupFunction<_ErrorOpN, _ErrorOpD>(s),
      ),
      _redo = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_redo',
        (f, s) => f.lookupFunction<_ErrorOpN, _ErrorOpD>(s),
      ),
      _writeMemory = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_write_memory',
        (f, s) => f.lookupFunction<_WriteN, _WriteD>(s),
      ),
      _free = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_free',
        (f, s) => f.lookupFunction<_FreeN, _FreeD>(s),
      ),
      _scanDetect = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_detect',
        (f, s) => f.lookupFunction<_ScanDetectN, _ScanDetectD>(s),
      ),
      _scanPreview = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_preview',
        (f, s) => f.lookupFunction<_ScanPreviewN, _ScanPreviewD>(s),
      ),
      _scanPreviewDestroy = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_preview_destroy',
        (f, s) => f.lookupFunction<_ScanDestroyN, _ScanDestroyD>(s),
      ),
      _scanApply = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_apply',
        (f, s) => f.lookupFunction<_ScanApplyN, _ScanApplyD>(s),
      ),
      _scanApplyExpanded = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_apply_expanded',
        (f, s) => f.lookupFunction<_ScanApplyN, _ScanApplyD>(s),
      ),
      _scanPreviewExpanded = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_preview_expanded',
        (f, s) => f.lookupFunction<_ScanPreviewN, _ScanPreviewD>(s),
      ),
      _scanReframeExpanded = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_reframe_expanded',
        (f, s) => f.lookupFunction<_ScanReframeN, _ScanReframeD>(s),
      ),
      _scanDetectQuad = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_detect_quad',
        (f, s) => f.lookupFunction<_ScanQuadDetectN, _ScanQuadDetectD>(s),
      ),
      _scanPreviewPerspective = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_preview_perspective',
        (f, s) => f.lookupFunction<_ScanPreviewN, _ScanPreviewD>(s),
      ),
      _scanApplyPerspective = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_apply_perspective',
        (f, s) => f.lookupFunction<_ScanApplyN, _ScanApplyD>(s),
      ),
      _scanPreviewDewarp = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_preview_dewarp',
        (f, s) => f.lookupFunction<_ScanPreviewN, _ScanPreviewD>(s),
      ),
      _scanApplyDewarp = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_apply_dewarp',
        (f, s) => f.lookupFunction<_ScanApplyN, _ScanApplyD>(s),
      ),
      _scanPreviewCrop = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_preview_crop',
        (f, s) => f.lookupFunction<_ScanPreviewCropN, _ScanPreviewCropD>(s),
      ),
      _scanApplyCrop = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_scan_apply_crop',
        (f, s) => f.lookupFunction<_ScanApplyCropN, _ScanApplyCropD>(s),
      ),
      _replaceImage8 = _lookup(
        library,
        libraryPath,
        'qw_pdf_view_edit_replace_draw_image8',
        (f, s) => f.lookupFunction<_ReplaceImage8N, _ReplaceImage8D>(s),
      );

  final String libraryPath;
  final _OpenD _open;
  final _CloseD _close;
  final _VoidToSizeD _pageCount;
  final _VoidToSizeD _drawCount;
  final _DrawAtD _drawAt;
  final _FindDrawD _findDraw;
  final _ReadPixelsD _readPixels;
  final _ReplaceRgbaD _replaceRgba;
  final _ReplaceGrayD _replaceGray;
  final _RotateDrawD _rotateDraw;
  final _RotatePageD _pageRotate;
  final _VoidToIntD _canUndo;
  final _VoidToIntD _canRedo;
  final _ErrorOpD _undo;
  final _ErrorOpD _redo;
  final _WriteD _writeMemory;
  final _FreeD _free;
  final _ScanDetectD _scanDetect;
  final _ScanPreviewD _scanPreview;
  final _ScanDestroyD _scanPreviewDestroy;
  final _ScanApplyD _scanApply;
  final _ScanApplyD _scanApplyExpanded;
  final _ScanPreviewD _scanPreviewExpanded;
  final _ScanReframeD _scanReframeExpanded;
  final _ScanQuadDetectD _scanDetectQuad;
  final _ScanPreviewD _scanPreviewPerspective;
  final _ScanApplyD _scanApplyPerspective;
  final _ScanPreviewD _scanPreviewDewarp;
  final _ScanApplyD _scanApplyDewarp;
  final _ScanPreviewCropD _scanPreviewCrop;
  final _ScanApplyCropD _scanApplyCrop;
  final _ReplaceImage8D _replaceImage8;

  static T _lookup<T extends Function>(
    DynamicLibrary library,
    String path,
    String symbol,
    T Function(DynamicLibrary, String) resolve,
  ) {
    try {
      return resolve(library, symbol);
    } on ArgumentError {
      throw ViewEditSymbolMissingException(path, symbol);
    }
  }

  /// Loads the shared view edit library from [libraryPath] or
  /// `QUIREWISE_PDF_VIEW_DLL`; a missing path is an explicit failure.
  static Map<String, int> get nativeStructSizes => <String, int>{
    'error': sizeOf<ViewEditErrorNative>(),
    'draw_info': sizeOf<ViewEditDrawInfoNative>(),
    'scan_detection': sizeOf<ViewEditScanDetectionNative>(),
    'scan_preview': sizeOf<ViewEditScanPreviewNative>(),
    'scan_apply': sizeOf<ViewEditScanApplyInfoNative>(),
    'scan_reframe': sizeOf<ViewEditScanReframeInfoNative>(),
    'scan_quad': sizeOf<ViewEditScanQuadInfoNative>(),
  };

  static ViewEditNative load({String? libraryPath}) {
    final candidate =
        libraryPath ?? Platform.environment['QUIREWISE_PDF_VIEW_DLL'];
    if (candidate == null || candidate.isEmpty) {
      throw ViewEditLibraryException(
        'set QUIREWISE_PDF_VIEW_DLL or pass libraryPath to ViewEditNative.load',
      );
    }
    final absolute = File(candidate).absolute.path;
    if (!File(absolute).existsSync()) {
      throw ViewEditLibraryException('library does not exist: $absolute');
    }
    try {
      final library = DynamicLibrary.open(absolute);
      return ViewEditNative._(absolute, library);
    } on ViewEditSymbolMissingException {
      rethrow;
    } on Object catch (cause) {
      throw ViewEditLibraryException('cannot load $absolute: $cause');
    }
  }
}

/// Dart handle over one native QwPdfViewEdit.
class ViewEditDocument {
  ViewEditDocument._(this._native, this._handle);

  final ViewEditNative _native;
  Pointer<Void> _handle;
  bool _closed = false;

  static ViewEditDocument open(Uint8List bytes, {ViewEditNative? native}) {
    if (bytes.isEmpty) {
      throw ViewEditStatusException(
        operation: 'open_memory',
        status: -1,
        code: 'pdf/view/edit_invalid_argument',
        message: 'PDF bytes are required',
      );
    }
    final owner = native ?? ViewEditNative.load();
    final data = malloc.allocate<Uint8>(bytes.length);
    final out = calloc<Pointer<Void>>();
    final error = calloc<ViewEditErrorNative>();
    try {
      data.asTypedList(bytes.length).setAll(0, bytes);
      final status = owner._open(data, bytes.length, nullptr, out, error);
      if (status != 0) {
        throw _statusException('open_memory', status, error.ref);
      }
      return ViewEditDocument._(owner, out.value);
    } finally {
      malloc.free(data);
      calloc.free(out);
      calloc.free(error);
    }
  }

  void _ensureOpen(String operation) {
    if (_closed || _handle == nullptr) {
      throw ViewEditStatusException(
        operation: operation,
        status: -1,
        code: 'pdf/view/edit_invalid_argument',
        message: 'document is closed',
      );
    }
  }

  int get pageCount {
    _ensureOpen('page_count');
    return _native._pageCount(_handle);
  }

  int get drawCount {
    _ensureOpen('draw_count');
    return _native._drawCount(_handle);
  }

  ViewEditDrawInfo drawAt(int index) {
    _ensureOpen('draw_at');
    final info = calloc<ViewEditDrawInfoNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditDrawInfoNative>();
      final status = _native._drawAt(_handle, index, info, error);
      if (status != 0) throw _statusException('draw_at', status, error.ref);
      return _drawInfo(info.ref);
    } finally {
      calloc.free(info);
      calloc.free(error);
    }
  }

  ViewEditDrawInfo findDraw(int instanceId) {
    _ensureOpen('find_draw');
    final info = calloc<ViewEditDrawInfoNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditDrawInfoNative>();
      final status = _native._findDraw(_handle, instanceId, info, error);
      if (status != 0) throw _statusException('find_draw', status, error.ref);
      return _drawInfo(info.ref);
    } finally {
      calloc.free(info);
      calloc.free(error);
    }
  }

  Uint8List readPixels(int instanceId) {
    _ensureOpen('read_pixels');
    final out = calloc<Pointer<Uint8>>();
    final size = calloc<Size>();
    final error = calloc<ViewEditErrorNative>();
    try {
      final status = _native._readPixels(_handle, instanceId, out, size, error);
      if (status != 0) throw _statusException('read_pixels', status, error.ref);
      final length = size.value;
      if (out.value == nullptr || length == 0) {
        return Uint8List(0);
      }
      return Uint8List.fromList(out.value.asTypedList(length));
    } finally {
      calloc.free(out);
      calloc.free(size);
      calloc.free(error);
    }
  }

  void replaceDrawRgba8(int instanceId, int width, int height, Uint8List rgba) {
    _ensureOpen('replace_draw_rgba8');
    final data = malloc.allocate<Uint8>(rgba.isEmpty ? 1 : rgba.length);
    final error = calloc<ViewEditErrorNative>();
    try {
      if (rgba.isNotEmpty) {
        data.asTypedList(rgba.length).setAll(0, rgba);
      }
      final status = _native._replaceRgba(
        _handle,
        instanceId,
        width,
        height,
        data,
        rgba.length,
        error,
      );
      if (status != 0) {
        throw _statusException('replace_draw_rgba8', status, error.ref);
      }
    } finally {
      malloc.free(data);
      calloc.free(error);
    }
  }

  void replaceDrawGray8Alpha(
    int instanceId,
    int width,
    int height,
    Uint8List gray, {
    Uint8List? alpha,
  }) {
    _ensureOpen('replace_draw_gray8_alpha');
    final grayPtr = malloc.allocate<Uint8>(gray.isEmpty ? 1 : gray.length);
    final alphaPtr = alpha == null
        ? nullptr.cast<Uint8>()
        : malloc.allocate<Uint8>(alpha.isEmpty ? 1 : alpha.length);
    final error = calloc<ViewEditErrorNative>();
    try {
      if (gray.isNotEmpty) {
        grayPtr.asTypedList(gray.length).setAll(0, gray);
      }
      if (alpha != null && alpha.isNotEmpty) {
        alphaPtr.asTypedList(alpha.length).setAll(0, alpha);
      }
      final status = _native._replaceGray(
        _handle,
        instanceId,
        width,
        height,
        grayPtr,
        gray.length,
        alphaPtr,
        alpha?.length ?? 0,
        error,
      );
      if (status != 0) {
        throw _statusException('replace_draw_gray8_alpha', status, error.ref);
      }
    } finally {
      malloc.free(grayPtr);
      if (alpha != null) malloc.free(alphaPtr);
      calloc.free(error);
    }
  }

  void rotateDraw(int instanceId, int degrees) {
    _ensureOpen('rotate_draw');
    final error = calloc<ViewEditErrorNative>();
    try {
      final status = _native._rotateDraw(_handle, instanceId, degrees, error);
      if (status != 0) throw _statusException('rotate_draw', status, error.ref);
    } finally {
      calloc.free(error);
    }
  }

  void rotatePage(int pageIndex, int degrees) {
    _ensureOpen('page_rotate');
    final error = calloc<ViewEditErrorNative>();
    try {
      final status = _native._pageRotate(_handle, pageIndex, degrees, error);
      if (status != 0) throw _statusException('page_rotate', status, error.ref);
    } finally {
      calloc.free(error);
    }
  }

  bool get canUndo {
    _ensureOpen('can_undo');
    return _native._canUndo(_handle) != 0;
  }

  bool get canRedo {
    _ensureOpen('can_redo');
    return _native._canRedo(_handle) != 0;
  }

  void undo() {
    _ensureOpen('undo');
    final error = calloc<ViewEditErrorNative>();
    try {
      final status = _native._undo(_handle, error);
      if (status != 0) throw _statusException('undo', status, error.ref);
    } finally {
      calloc.free(error);
    }
  }

  void redo() {
    _ensureOpen('redo');
    final error = calloc<ViewEditErrorNative>();
    try {
      final status = _native._redo(_handle, error);
      if (status != 0) throw _statusException('redo', status, error.ref);
    } finally {
      calloc.free(error);
    }
  }

  Uint8List writeBytes() {
    _ensureOpen('write_memory');
    final out = calloc<Pointer<Uint8>>();
    final size = calloc<Size>();
    final error = calloc<ViewEditErrorNative>();
    try {
      final status = _native._writeMemory(_handle, out, size, error);
      if (status != 0) {
        throw _statusException('write_memory', status, error.ref);
      }
      final length = size.value;
      if (out.value == nullptr || length == 0) return Uint8List(0);
      try {
        return Uint8List.fromList(out.value.asTypedList(length));
      } finally {
        _native._free(out.value.cast<Void>());
      }
    } finally {
      calloc.free(out);
      calloc.free(size);
      calloc.free(error);
    }
  }

  ViewEditScanDetection scanDetect(int pageIndex) {
    _ensureOpen('scan_detect');
    final info = calloc<ViewEditScanDetectionNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditScanDetectionNative>();
      final status = _native._scanDetect(_handle, pageIndex, info, error);
      if (status != 0) throw _statusException('scan_detect', status, error.ref);
      final value = info.ref;
      return ViewEditScanDetection(
        eligible: value.eligible,
        detected: value.detected,
        detectionState: value.detectionState,
        baselineAngleDegrees: value.baselineAngleDegrees,
        correctionAngleDegrees: value.correctionAngleDegrees,
        confidence: value.confidence,
        inkPixels: value.inkPixels,
        width: value.width,
        height: value.height,
        drawInstanceId: value.drawInstanceId,
        reason: _asciiString(value.reason, 64),
      );
    } finally {
      calloc.free(info);
      calloc.free(error);
    }
  }

  ViewEditScanPreview scanPreview(int pageIndex) {
    _ensureOpen('scan_preview');
    final info = calloc<ViewEditScanPreviewNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditScanPreviewNative>();
      final status = _native._scanPreview(_handle, pageIndex, info, error);
      if (status != 0) {
        throw _statusException('scan_preview', status, error.ref);
      }
      final value = info.ref;
      final length = value.pixelsSize;
      Uint8List pixels;
      if (value.pixels != nullptr && length > 0) {
        pixels = Uint8List.fromList(value.pixels.asTypedList(length));
      } else {
        pixels = Uint8List(0);
      }
      return ViewEditScanPreview(
        detectionState: value.detectionState,
        baselineAngleDegrees: value.baselineAngleDegrees,
        correctionAngleDegrees: value.correctionAngleDegrees,
        confidence: value.confidence,
        inkPixels: value.inkPixels,
        drawInstanceId: value.drawInstanceId,
        sourceWidth: value.sourceWidth,
        sourceHeight: value.sourceHeight,
        rotatedWidth: value.rotatedWidth,
        rotatedHeight: value.rotatedHeight,
        cropX: value.cropX,
        cropY: value.cropY,
        width: value.width,
        height: value.height,
        pixels: pixels,
        reason: _asciiString(value.reason, 64),
      );
    } finally {
      _native._scanPreviewDestroy(info);
      calloc.free(info);
      calloc.free(error);
    }
  }

  ViewEditScanApplyInfo scanApply(int pageIndex) {
    _ensureOpen('scan_apply');
    final info = calloc<ViewEditScanApplyInfoNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditScanApplyInfoNative>();
      final status = _native._scanApply(_handle, pageIndex, info, error);
      if (status != 0) throw _statusException('scan_apply', status, error.ref);
      final value = info.ref;
      return ViewEditScanApplyInfo(
        detectionState: value.detectionState,
        baselineAngleDegrees: value.baselineAngleDegrees,
        correctionAngleDegrees: value.correctionAngleDegrees,
        confidence: value.confidence,
        inkPixels: value.inkPixels,
        drawInstanceId: value.drawInstanceId,
        width: value.width,
        height: value.height,
      );
    } finally {
      calloc.free(info);
      calloc.free(error);
    }
  }

  ViewEditScanPreview scanPreviewExpanded(int pageIndex) {
    _ensureOpen('scan_preview_expanded');
    final info = calloc<ViewEditScanPreviewNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditScanPreviewNative>();
      final status = _native._scanPreviewExpanded(
        _handle,
        pageIndex,
        info,
        error,
      );
      if (status != 0) {
        throw _statusException('scan_preview_expanded', status, error.ref);
      }
      final value = info.ref;
      final length = value.pixelsSize;
      Uint8List pixels;
      if (value.pixels != nullptr && length > 0) {
        pixels = Uint8List.fromList(value.pixels.asTypedList(length));
      } else {
        pixels = Uint8List(0);
      }
      return ViewEditScanPreview(
        detectionState: value.detectionState,
        baselineAngleDegrees: value.baselineAngleDegrees,
        correctionAngleDegrees: value.correctionAngleDegrees,
        confidence: value.confidence,
        inkPixels: value.inkPixels,
        drawInstanceId: value.drawInstanceId,
        sourceWidth: value.sourceWidth,
        sourceHeight: value.sourceHeight,
        rotatedWidth: value.rotatedWidth,
        rotatedHeight: value.rotatedHeight,
        cropX: value.cropX,
        cropY: value.cropY,
        width: value.width,
        height: value.height,
        pixels: pixels,
        reason: _asciiString(value.reason, 64),
      );
    } finally {
      _native._scanPreviewDestroy(info);
      calloc.free(info);
      calloc.free(error);
    }
  }

  ViewEditScanApplyInfo scanApplyExpanded(int pageIndex) {
    _ensureOpen('scan_apply_expanded');
    final info = calloc<ViewEditScanApplyInfoNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditScanApplyInfoNative>();
      final status = _native._scanApplyExpanded(
        _handle,
        pageIndex,
        info,
        error,
      );
      if (status != 0) {
        throw _statusException('scan_apply_expanded', status, error.ref);
      }
      final value = info.ref;
      return ViewEditScanApplyInfo(
        detectionState: value.detectionState,
        baselineAngleDegrees: value.baselineAngleDegrees,
        correctionAngleDegrees: value.correctionAngleDegrees,
        confidence: value.confidence,
        inkPixels: value.inkPixels,
        drawInstanceId: value.drawInstanceId,
        width: value.width,
        height: value.height,
      );
    } finally {
      calloc.free(info);
      calloc.free(error);
    }
  }

  ViewEditScanReframeInfo scanReframeExpanded(int pageIndex) {
    _ensureOpen('scan_reframe_expanded');
    final info = calloc<ViewEditScanReframeInfoNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditScanReframeInfoNative>();
      final status = _native._scanReframeExpanded(
        _handle,
        pageIndex,
        info,
        error,
      );
      if (status != 0) {
        throw _statusException('scan_reframe_expanded', status, error.ref);
      }
      final value = info.ref;
      return ViewEditScanReframeInfo(
        placedX0: value.placedX0,
        placedY0: value.placedY0,
        placedX1: value.placedX1,
        placedY1: value.placedY1,
        mediaBox: <double>[
          value.mediaBox[0],
          value.mediaBox[1],
          value.mediaBox[2],
          value.mediaBox[3],
        ],
        cropBox: <double>[
          value.cropBox[0],
          value.cropBox[1],
          value.cropBox[2],
          value.cropBox[3],
        ],
        newMediaBox: <double>[
          value.newMediaBox[0],
          value.newMediaBox[1],
          value.newMediaBox[2],
          value.newMediaBox[3],
        ],
        newCropBox: <double>[
          value.newCropBox[0],
          value.newCropBox[1],
          value.newCropBox[2],
          value.newCropBox[3],
        ],
        mediaExpanded: value.mediaExpanded,
        cropExpanded: value.cropExpanded,
        cropWritten: value.cropWritten,
        reason: _asciiString(value.reason, 64),
      );
    } finally {
      calloc.free(info);
      calloc.free(error);
    }
  }

  void replaceDrawImage8(
    int instanceId,
    int width,
    int height,
    int components,
    Uint8List samples, {
    int encoding = 0,
    bool allowLossy = false,
  }) {
    _ensureOpen('replace_draw_image8');
    final data = malloc.allocate<Uint8>(samples.isEmpty ? 1 : samples.length);
    final error = calloc<ViewEditErrorNative>();
    try {
      if (samples.isNotEmpty) {
        data.asTypedList(samples.length).setAll(0, samples);
      }
      final status = _native._replaceImage8(
        _handle,
        instanceId,
        width,
        height,
        components,
        data,
        samples.length,
        encoding,
        allowLossy ? 1 : 0,
        error,
      );
      if (status != 0) {
        throw _statusException('replace_draw_image8', status, error.ref);
      }
    } finally {
      malloc.free(data);
      calloc.free(error);
    }
  }

  void close() {
    if (_closed) return;
    _native._close(_handle);
    _handle = nullptr;
    _closed = true;
  }

  static ViewEditDrawInfo _drawInfo(ViewEditDrawInfoNative value) {
    return ViewEditDrawInfo(
      instanceId: value.instanceId,
      pageIndex: value.pageIndex,
      width: value.width,
      height: value.height,
      bitsPerComponent: value.bitsPerComponent,
      components: value.components,
      editable: value.editable,
    );
  }

  static ViewEditStatusException _statusException(
    String operation,
    int status,
    ViewEditErrorNative error,
  ) {
    final code = _asciiString(error.code, 64);
    var message = _utf8String(error.message, 512);
    if (message.isEmpty) message = 'native status $status';
    return ViewEditStatusException(
      operation: operation,
      status: status,
      code: code,
      message: message,
    );
  }
}
