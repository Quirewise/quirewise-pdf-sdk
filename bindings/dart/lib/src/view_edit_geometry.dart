// Capture-correction consumers for the optional Dart view edit binding:
// document-quad detection, perspective rectification, column dewarp and
// arbitrary rectangle crop.  Part of view_edit.dart so these methods share
// the private native handle and error helpers of ViewEditDocument.
part of 'view_edit.dart';

final class ViewEditScanQuadInfoNative extends Struct {
  @Size()
  external int structSize;

  @Int32()
  external int eligible;

  @Int32()
  external int detected;

  @Uint32()
  external int detectionState;

  @Array<Double>(8)
  external Array<Double> corners;

  @Array<Double>(9)
  external Array<Double> homography;

  @Double()
  external double confidence;

  @Double()
  external double lineRms;

  @Double()
  external double areaFraction;

  @Uint32()
  external int sourceWidth;

  @Uint32()
  external int sourceHeight;

  @Uint32()
  external int rectWidth;

  @Uint32()
  external int rectHeight;

  @Uint64()
  external int drawInstanceId;

  @Array<Uint8>(64)
  external Array<Uint8> reason;
}

/// Document-quad detection result returned by
/// [ViewEditGeometry.scanDetectQuad].
class ViewEditScanQuadInfo {
  const ViewEditScanQuadInfo({
    required this.eligible,
    required this.detected,
    required this.detectionState,
    required this.corners,
    required this.homography,
    required this.confidence,
    required this.lineRms,
    required this.areaFraction,
    required this.sourceWidth,
    required this.sourceHeight,
    required this.rectWidth,
    required this.rectHeight,
    required this.drawInstanceId,
    required this.reason,
  });

  final int eligible;
  final int detected;
  final int detectionState;
  final List<double> corners;
  final List<double> homography;
  final double confidence;
  final double lineRms;
  final double areaFraction;
  final int sourceWidth;
  final int sourceHeight;
  final int rectWidth;
  final int rectHeight;
  final int drawInstanceId;
  final String reason;
}

typedef _ScanQuadDetectN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Pointer<ViewEditScanQuadInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanQuadDetectD =
    int Function(
      Pointer<Void>,
      int,
      Pointer<ViewEditScanQuadInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanPreviewCropN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Uint32,
      Uint32,
      Uint32,
      Uint32,
      Pointer<ViewEditScanPreviewNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanPreviewCropD =
    int Function(
      Pointer<Void>,
      int,
      int,
      int,
      int,
      int,
      Pointer<ViewEditScanPreviewNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanApplyCropN =
    Int32 Function(
      Pointer<Void>,
      Size,
      Uint32,
      Uint32,
      Uint32,
      Uint32,
      Pointer<ViewEditScanApplyInfoNative>,
      Pointer<ViewEditErrorNative>,
    );
typedef _ScanApplyCropD =
    int Function(
      Pointer<Void>,
      int,
      int,
      int,
      int,
      int,
      Pointer<ViewEditScanApplyInfoNative>,
      Pointer<ViewEditErrorNative>,
    );

extension ViewEditGeometry on ViewEditDocument {
  /// Runs Vision document-quad detection on the single scan-eligible draw.
  /// Non-FOUND results still return normally with [ViewEditScanQuadInfo.detected]
  /// zero; they must not be passed to the perspective apply methods.
  ViewEditScanQuadInfo scanDetectQuad(int pageIndex) {
    _ensureOpen('scan_detect_quad');
    final info = calloc<ViewEditScanQuadInfoNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditScanQuadInfoNative>();
      final status = _native._scanDetectQuad(_handle, pageIndex, info, error);
      if (status != 0) {
        throw ViewEditDocument._statusException(
          'scan_detect_quad',
          status,
          error.ref,
        );
      }
      final value = info.ref;
      return ViewEditScanQuadInfo(
        eligible: value.eligible,
        detected: value.detected,
        detectionState: value.detectionState,
        corners: <double>[for (var i = 0; i < 8; i++) value.corners[i]],
        homography: <double>[for (var i = 0; i < 9; i++) value.homography[i]],
        confidence: value.confidence,
        lineRms: value.lineRms,
        areaFraction: value.areaFraction,
        sourceWidth: value.sourceWidth,
        sourceHeight: value.sourceHeight,
        rectWidth: value.rectWidth,
        rectHeight: value.rectHeight,
        drawInstanceId: value.drawInstanceId,
        reason: _asciiString(value.reason, 64),
      );
    } finally {
      calloc.free(info);
      calloc.free(error);
    }
  }

  ViewEditScanPreview scanPreviewPerspective(int pageIndex) => _geometryPreview(
    'scan_preview_perspective',
    (handle, info, error) =>
        _native._scanPreviewPerspective(handle, pageIndex, info, error),
  );

  ViewEditScanApplyInfo scanApplyPerspective(int pageIndex) => _geometryApply(
    'scan_apply_perspective',
    (handle, info, error) =>
        _native._scanApplyPerspective(handle, pageIndex, info, error),
  );

  ViewEditScanPreview scanPreviewDewarp(int pageIndex) => _geometryPreview(
    'scan_preview_dewarp',
    (handle, info, error) =>
        _native._scanPreviewDewarp(handle, pageIndex, info, error),
  );

  ViewEditScanApplyInfo scanApplyDewarp(int pageIndex) => _geometryApply(
    'scan_apply_dewarp',
    (handle, info, error) =>
        _native._scanApplyDewarp(handle, pageIndex, info, error),
  );

  ViewEditScanPreview scanPreviewCrop(
    int pageIndex,
    int x,
    int y,
    int width,
    int height,
  ) => _geometryPreview(
    'scan_preview_crop',
    (handle, info, error) => _native._scanPreviewCrop(
      handle,
      pageIndex,
      x,
      y,
      width,
      height,
      info,
      error,
    ),
  );

  ViewEditScanApplyInfo scanApplyCrop(
    int pageIndex,
    int x,
    int y,
    int width,
    int height,
  ) => _geometryApply(
    'scan_apply_crop',
    (handle, info, error) => _native._scanApplyCrop(
      handle,
      pageIndex,
      x,
      y,
      width,
      height,
      info,
      error,
    ),
  );

  ViewEditScanPreview _geometryPreview(
    String operation,
    int Function(
      Pointer<Void>,
      Pointer<ViewEditScanPreviewNative>,
      Pointer<ViewEditErrorNative>,
    )
    invoke,
  ) {
    _ensureOpen(operation);
    final info = calloc<ViewEditScanPreviewNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditScanPreviewNative>();
      final status = invoke(_handle, info, error);
      if (status != 0) {
        throw ViewEditDocument._statusException(operation, status, error.ref);
      }
      final value = info.ref;
      final length = value.pixelsSize;
      final pixels = value.pixels != nullptr && length > 0
          ? Uint8List.fromList(value.pixels.asTypedList(length))
          : Uint8List(0);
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

  ViewEditScanApplyInfo _geometryApply(
    String operation,
    int Function(
      Pointer<Void>,
      Pointer<ViewEditScanApplyInfoNative>,
      Pointer<ViewEditErrorNative>,
    )
    invoke,
  ) {
    _ensureOpen(operation);
    final info = calloc<ViewEditScanApplyInfoNative>();
    final error = calloc<ViewEditErrorNative>();
    try {
      info.ref.structSize = sizeOf<ViewEditScanApplyInfoNative>();
      final status = invoke(_handle, info, error);
      if (status != 0) {
        throw ViewEditDocument._statusException(operation, status, error.ref);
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
}
