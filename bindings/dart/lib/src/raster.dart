// Unified raster entry, report and cooperative cancellation over ABI 3.
import 'dart:ffi';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'constants.dart';
import 'ffi_types.dart';
import 'gates.dart';
import 'models.dart';
import 'native.dart';

/// Raster request for `qwv_raster()`. There is no legacy purpose.
///
/// [scale] is device pixels per display point and must be positive.
/// When the document's effective print permission is `reducedQuality`, a
/// `PRINT` request must keep `scale * 72 <= 150` (see [PrintPolicy]); larger
/// scales are rejected with [QuirewiseReducedQualityPrintException] before the
/// native call. `VIEW` requests are never subject to the print limit.
/// [maxPixels] is the pixel budget; 0 selects the 4096 x 4096 default.
/// [region] is a display-space rectangle (top-left origin, `y` down, display
/// points); null renders the full page. [allowTruncated] opts in to truncation
/// instead of failing with `resource_limit`. [operationId] is a token from
/// [RasterOperation.begin] or 0 for a non-cancellable render.
class RasterRequest {
  const RasterRequest({
    this.purpose = RasterPurpose.view,
    this.scale = 1.0,
    this.maxPixels = 0,
    this.region,
    this.allowTruncated = false,
    this.operationId = 0,
  });

  final RasterPurpose purpose;
  final double scale;
  final int maxPixels;
  final PdfRect? region;
  final bool allowTruncated;
  final int operationId;

  bool get hasRegion => region != null;
}

/// Rasterized page pixels and report diagnostics.
///
/// Pixels are copied out of the native report and stored as RGBA8, top-down,
/// with no row padding (`width * height * 4` bytes). The native report is freed
/// before this value is returned, so it stays valid after the document is
/// closed.
class RasterImage {
  RasterImage._({
    required this.width,
    required this.height,
    required this.pixels,
    required this.purpose,
    required this.truncated,
    required this.opsApplied,
    required this.opsSkipped,
    required this.coverage,
    required this.annotationsMissingAppearance,
    required this.widgetsMissingAppearance,
    required this.needsAppearances,
  });

  /// Renders [page] through `qwv_raster()`. [request] may be null for the
  /// library defaults (VIEW, scale 1.0, default budget, full page, no
  /// cancellation).
  static RasterImage capture(
    QuirewiseNative native,
    Pointer<Void> document,
    int page,
    RasterRequest? request,
  ) {
    if (request != null && request.purpose == RasterPurpose.print) {
      _enforceReducedQualityPrintPolicy(native, document, request);
    }
    final requestPtr = request == null ? nullptr : calloc<QwvRasterRequest>();
    final report = calloc<QwvRasterReport>();
    try {
      if (request != null) {
        gateRasterRequest(requestPtr);
        final ref = requestPtr.ref;
        ref.purpose = request.purpose.value;
        ref.flags = request.allowTruncated
            ? RasterRequestFlags.allowTruncated
            : 0;
        ref.scale = request.scale;
        ref.maxPixels = request.maxPixels;
        final region = request.region;
        if (region != null) {
          ref.hasRegion = 1;
          ref.regionX = region.x0;
          ref.regionY = region.y0;
          ref.regionWidth = region.width;
          ref.regionHeight = region.height;
        } else {
          ref.hasRegion = 0;
        }
        ref.operationId = request.operationId;
      }
      gateRasterReport(report);
      final status = native.raster(document, page, requestPtr, report);
      if (status != QwvStatus.ok) {
        native.check(status, 'qwv_raster', detail: 'page $page');
      }
      final ref = report.ref;
      final width = ref.width;
      final height = ref.height;
      final bytes = ref.bytes;
      final expected = width * height * 4;
      if (width < 0 || height < 0 || bytes != expected) {
        throw QuirewiseStatusException(
          operation: 'qwv_raster',
          status: QwvStatus.internal,
          statusName: native.statusName(QwvStatus.internal),
          detail: 'inconsistent report ${width}x$height bytes=$bytes',
        );
      }
      final pixels = Uint8List(bytes);
      if (bytes > 0) {
        if (ref.pixels == nullptr) {
          throw QuirewiseStatusException(
            operation: 'qwv_raster',
            status: QwvStatus.internal,
            statusName: native.statusName(QwvStatus.internal),
            detail: 'report owns no pixels for $bytes bytes',
          );
        }
        pixels.setRange(0, bytes, ref.pixels.asTypedList(bytes));
      }
      final image = RasterImage._(
        width: width,
        height: height,
        pixels: pixels,
        purpose: RasterPurpose.fromValue(ref.purpose),
        truncated: (ref.flags & RasterReportFlags.truncated) != 0,
        opsApplied: ref.opsApplied,
        opsSkipped: ref.opsSkipped,
        coverage: ref.coverage,
        annotationsMissingAppearance: ref.annotationsMissingAppearance,
        widgetsMissingAppearance: ref.widgetsMissingAppearance,
        needsAppearances: ref.needsAppearances != 0,
      );
      return image;
    } finally {
      // The report owns the pixels; free it after copying, and also on every
      // error path. The library zeroes the report, so this is safe.
      native.rasterFree(report);
      calloc.free(report);
      if (requestPtr != nullptr) calloc.free(requestPtr);
    }
  }

  final int width;
  final int height;

  /// RGBA8 pixels, top-down, no row padding.
  final Uint8List pixels;

  final RasterPurpose purpose;

  /// True when the report flag `QWV_RASTER_REPORT_FLAG_TRUNCATED` is set.
  final bool truncated;

  final int opsApplied;
  final int opsSkipped;

  /// Raster diagnostic coverage mask (`QW_PDF_RASTER_DIAG_*`).
  final int coverage;

  final int annotationsMissingAppearance;
  final int widgetsMissingAppearance;
  final bool needsAppearances;

  int get bytes => pixels.length;

  /// Returns `(r, g, b, a)` at pixel `(x, y)`.
  (int, int, int, int) pixelAt(int x, int y) {
    RangeError.checkValueInInterval(x, 0, width - 1, 'x');
    RangeError.checkValueInInterval(y, 0, height - 1, 'y');
    final offset = (y * width + x) * 4;
    return (
      pixels[offset],
      pixels[offset + 1],
      pixels[offset + 2],
      pixels[offset + 3],
    );
  }

  /// Counts pixels with at least one RGB channel at or below [threshold].
  ///
  /// On the white default background this is the ink count: any channel
  /// <= 250 is considered non-white.
  int nonWhitePixelCount({int threshold = 250}) {
    var count = 0;
    for (var i = 0; i + 3 < pixels.length; i += 4) {
      if (pixels[i] <= threshold ||
          pixels[i + 1] <= threshold ||
          pixels[i + 2] <= threshold) {
        count += 1;
      }
    }
    return count;
  }

  @override
  String toString() =>
      'RasterImage(${width}x$height, purpose=$purpose, '
      'truncated=$truncated, bytes=$bytes)';
}

/// Applies the `reducedQuality` print-resolution limit before the native call.
///
/// The library reports `denied`/`unknown` as a `PRINT` failure itself; this
/// helper only adds the 150 dpi ceiling for `reducedQuality`, which the library
/// does not enforce because the public shared-library contract lets a reduced
/// quality session print at any scale. The query is a read-only structure
/// call, so a locked or invalid handle simply falls through to `qwv_raster`,
/// which reports the appropriate status.
void _enforceReducedQualityPrintPolicy(
  QuirewiseNative native,
  Pointer<Void> document,
  RasterRequest request,
) {
  final info = calloc<QwvSecurityInfo>();
  final PrintPermission permission;
  try {
    gateSecurityInfo(info);
    final status = native.securityInfo(document, info);
    if (status != QwvStatus.ok) return;
    permission = PrintPermission.fromValue(info.ref.printPermission);
  } finally {
    calloc.free(info);
  }
  if (permission != PrintPermission.reducedQuality) return;
  final dpi = request.scale * PrintPolicy.pointsPerInch;
  if (dpi > PrintPolicy.reducedQualityMaxDpi + 1e-9) {
    throw QuirewiseReducedQualityPrintException(
      scale: request.scale,
      requestedDpi: dpi,
      maxDpi: PrintPolicy.reducedQualityMaxDpi,
    );
  }
}

/// A process-unique, single-use cancellation token.
///
/// Create with [begin], pass [id] in [RasterRequest.operationId], then cancel
/// (from any isolate that can reach the operation table through a bound
/// library) and release. Cancelling never invalidates the document handle.
class RasterOperation {
  RasterOperation._(this.native, this.id);

  /// Allocates a new operation id. Throws [QuirewiseStatusException] on
  /// failure; ids are not reused.
  static RasterOperation begin(QuirewiseNative native) {
    final out = calloc<Uint64>();
    try {
      native.check(native.operationOpen(out), 'qwv_operation_open');
      final id = out.value;
      if (id == 0) {
        native.check(QwvStatus.internal, 'qwv_operation_open');
      }
      return RasterOperation._(native, id);
    } finally {
      calloc.free(out);
    }
  }

  final QuirewiseNative native;
  final int id;
  bool _released = false;

  bool get isReleased => _released;

  /// Requests cancellation. Returns [CancelResult.accepted],
  /// [CancelResult.alreadyRequested], [CancelResult.tooLate] or
  /// [CancelResult.unknownOperation]. Idempotent while pending.
  int cancel() => native.operationCancel(id);

  /// Queries `(state, status)`; returns null when the operation is unknown.
  ({OperationState state, int status})? state() => stateById(native, id);

  /// Releases the operation. Returns [ReleaseResult.done],
  /// [ReleaseResult.unknown] or [ReleaseResult.busy].
  int release() {
    if (_released) return ReleaseResult.unknown;
    final result = native.operationRelease(id);
    if (result == ReleaseResult.done || result == ReleaseResult.unknown) {
      _released = true;
    }
    return result;
  }

  /// Cancels an operation id from anywhere in the process (the operation
  /// table is process-global and does not depend on a document handle).
  static int cancelById(QuirewiseNative native, int id) =>
      native.operationCancel(id);

  /// Queries the state of an operation id from anywhere in the process.
  static ({OperationState state, int status})? stateById(
    QuirewiseNative native,
    int id,
  ) {
    final outState = calloc<Int32>();
    final outStatus = calloc<Int32>();
    try {
      final status = native.operationState(id, outState, outStatus);
      if (status != QwvStatus.ok) return null;
      return (
        state: OperationState.fromValue(outState.value),
        status: outStatus.value,
      );
    } finally {
      calloc.free(outState);
      calloc.free(outStatus);
    }
  }

  /// Releases an operation id from anywhere in the process.
  static int releaseById(QuirewiseNative native, int id) =>
      native.operationRelease(id);

  @override
  String toString() => 'RasterOperation($id)';
}
