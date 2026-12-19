// Status codes, capability bits, flags and enumerations of shared-library
// ABI 3. Values mirror `native/include/quirewise/qwv.h`; see `docs/ABI-3.md`
// for their semantics.

/// Native status values returned by every `qwv_*` entry point.
abstract final class QwvStatus {
  static const int ok = 0;
  static const int invalidArgument = -1;
  static const int outOfMemory = -2;
  static const int io = -3;
  static const int format = -4;
  static const int unsupported = -5;
  static const int decode = -6;
  static const int empty = -8;
  static const int externalDecoderRequired = -9;
  static const int resourceLimit = -11;
  static const int cancelled = -12;
  static const int security = -13;
  static const int internal = -14;
  static const int abiMismatch = -15;
  static const int structSize = -16;
}

/// Bits returned by `qwv_capabilities()`.
abstract final class CapabilityBits {
  static const int rasterView = 1 << 0;
  static const int rasterPrint = 1 << 1;
  static const int rasterRegion = 1 << 2;
  static const int rasterTruncate = 1 << 3;
  static const int cancelInProgress = 1 << 4;
  static const int cancelPreStart = 1 << 5;
  static const int cancelIdempotent = 1 << 6;
  static const int cancelStateQuery = 1 << 7;
  static const int fontConfig = 1 << 8;
  static const int fontDiagnostics = 1 << 9;
  static const int textSnapshot = 1 << 10;
  static const int textInteraction = 1 << 11;
  static const int readingOrder = 1 << 12;
  static const int pageAnalysis = 1 << 13;
}

/// Document font policy flags (`QWV_FONT_*`).
abstract final class FontFlags {
  static const int allowUserDirs = 1 << 0;
  static const int allowSystem = 1 << 1;
  static const int deterministic = 1 << 2;
  static const int known = allowUserDirs | allowSystem | deterministic;

  /// Default policy: user directories allowed but none configured; system
  /// discovery off. Offline and deterministic.
  static const int defaultFlags = allowUserDirs;
}

/// Snapshot creation flags (`QWV_TEXT_SNAPSHOT_*`).
abstract final class TextSnapshotFlags {
  static const int readingOrder = 1 << 0;
  static const int skipGlyphImages = 1 << 1;
  static const int known = readingOrder | skipGlyphImages;
}

/// Layout refinement reported by [TextInfo.refinement].
abstract final class TextRefinement {
  static const int none = 0;
  static const int complex = 1 << 0;
  static const int baseFallback = 1 << 1;
}

/// Snapshot classification bits (`QWV_TEXT_FLAG_*`).
abstract final class TextFlags {
  static const int hasText = 1 << 0;
  static const int hasVisibleText = 1 << 1;
  static const int hasInvisibleText = 1 << 2;
  static const int hasUnknownVisibility = 1 << 3;
  static const int hasGlyphlessText = 1 << 4;
  static const int hasUnmappedText = 1 << 5;
  static const int hasType3Text = 1 << 6;
  static const int hasRealImages = 1 << 7;
  static const int hasInlineImages = 1 << 8;
  static const int hasFormImages = 1 << 9;
  static const int hasSoftMaskImages = 1 << 10;
  static const int scanOnly = 1 << 11;
}

/// Reading-order flags (`QWV_ORDER_*`).
abstract final class ReadingOrderFlags {
  static const int columnsDetected = 1 << 0;
  static const int ambiguousColumns = 1 << 1;
  static const int spanningElements = 1 << 2;
  static const int headerDetected = 1 << 3;
  static const int footerDetected = 1 << 4;
  static const int footnoteDetected = 1 << 5;
  static const int tableDetected = 1 << 6;
  static const int formulaDetected = 1 << 7;
  static const int structureVerified = 1 << 8;
  static const int structureConflict = 1 << 9;
  static const int untagged = 1 << 10;
  static const int structureUnmapped = 1 << 11;
  static const int geometryFallback = 1 << 12;
  static const int orderUncertain = 1 << 13;
  static const int reordered = 1 << 14;
  static const int mixedDirection = 1 << 15;
  static const int rtlColumns = 1 << 16;
  static const int pageContinuation = 1 << 17;
  static const int artifactsPresent = 1 << 18;
  static const int structurePartial = 1 << 19;
}

/// Per-cluster flags (`QWV_TEXT_CLUSTER_FLAG_*`).
abstract final class TextClusterFlags {
  static const int glyphless = 1 << 0;
  static const int unmapped = 1 << 1;
  static const int type3 = 1 << 2;
  static const int semanticOnly = 1 << 3;
}

/// Real-image flags (`QWV_IMAGE_FLAG_*`).
abstract final class ImageFlags {
  static const int formScope = 1 << 0;
  static const int flipX = 1 << 1;
  static const int flipY = 1 << 2;
  static const int softMask = 1 << 3;
  static const int imageMask = 1 << 4;
  static const int optionalContent = 1 << 5;
}

/// Page-analysis flags (`QWV_PAGE_FLAG_*`).
abstract final class PageFlags {
  static const int hasTextLayer = 1 << 0;
  static const int hasVisibleText = 1 << 1;
  static const int hasHiddenText = 1 << 2;
  static const int hasUnknownText = 1 << 3;
  static const int hasRealImages = 1 << 4;
  static const int hasPageCoveringImage = 1 << 5;
  static const int scanCandidate = 1 << 6;
  static const int hiddenOcrLayer = 1 << 7;
  static const int doubleTextLayer = 1 << 8;
  static const int hasVisibleOverlap = 1 << 9;
  static const int hasHiddenDuplicateGroup = 1 << 10;
  static const int hasBlankText = 1 << 11;
  static const int hasActualText = 1 << 12;
  static const int hasMarkedContent = 1 << 13;
  static const int hasStructureTree = 1 << 14;
  static const int pageTagged = 1 << 15;
  static const int untagged = 1 << 16;
  static const int structureValid = 1 << 17;
  static const int structureConflict = 1 << 18;
  static const int hasArtifacts = 1 << 19;
  static const int hasClosedLayerText = 1 << 20;
  static const int hasWhiteOrBgText = 1 << 21;
  static const int hasOutOfPageText = 1 << 22;
  static const int hasOutsideCropText = 1 << 23;
  static const int hasClippedText = 1 << 24;
  static const int hasTinyOrZeroSizeText = 1 << 25;
  static const int hasTransparentText = 1 << 26;
  static const int hasCoveredText = 1 << 27;
  static const int hasType3Text = 1 << 28;
  static const int hasUnmappedText = 1 << 29;
  static const int hasVectorPaint = 1 << 30;
}

/// Secondary page-analysis flags (`QWV_PAGE_FLAG2_*`).
abstract final class PageFlags2 {
  static const int analysisIncomplete = 1 << 0;
  static const int classHeuristic = 1 << 1;
  static const int structureTruncated = 1 << 2;
  static const int ocPartial = 1 << 3;
  static const int colorUnknownPresent = 1 << 4;
  static const int clipApproximated = 1 << 5;
}

/// Page classes reported by `qwv_page_analysis()`.
enum PageClass {
  empty(1),
  vectorOnly(2),
  imageOnly(3),
  visibleTextOnly(4),
  visibleTextAndImage(5),
  hiddenTextOnly(6),
  hiddenTextAndImage(7),
  whitespaceTextOnly(8),
  unrecognized(9);

  const PageClass(this.value);
  final int value;

  static PageClass? fromValue(int value) {
    for (final item in values) {
      if (item.value == value) return item;
    }
    return null;
  }
}

/// Confidence of a page classification.
enum PageConfidence {
  high(1),
  medium(2),
  low(3);

  const PageConfidence(this.value);
  final int value;

  static PageConfidence? fromValue(int value) {
    for (final item in values) {
      if (item.value == value) return item;
    }
    return null;
  }
}

/// Encryption facts (`QwvEncryption`).
enum DocumentEncryption {
  unknown(0),
  none(1),
  encrypted(2);

  const DocumentEncryption(this.value);
  final int value;

  static DocumentEncryption fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => unknown);
}

/// Effective lock state (`QwvLockState`).
enum DocumentLockState {
  unlocked(0),
  locked(1),
  wrongPassword(2);

  const DocumentLockState(this.value);
  final int value;

  static DocumentLockState fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => locked);
}

/// Effective print permission of the current session (`QwvPrintPermission`).
enum PrintPermission {
  unknown(0),
  allowed(1),
  reducedQuality(2),
  denied(3);

  const PrintPermission(this.value);
  final int value;

  static PrintPermission fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => unknown);
}

/// Session that opened the document (`QwvSession`).
enum DocumentSession {
  unknown(0),
  none(1),
  user(2),
  owner(3);

  const DocumentSession(this.value);
  final int value;

  static DocumentSession fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => unknown);
}

/// State of the `/Info` dictionary.
enum MetadataInfoState {
  absent(0),
  present(1),
  invalid(2),
  unavailable(3);

  const MetadataInfoState(this.value);
  final int value;

  static MetadataInfoState fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => unavailable);
}

/// State of one `/Info` field.
enum MetadataFieldState {
  absent(0),
  empty(1),
  present(2),
  invalid(3),
  unavailable(4);

  const MetadataFieldState(this.value);
  final int value;

  static MetadataFieldState fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => unavailable);
}

/// Opt-in index recovery level passed to `qwv_open_document()`.
enum RepairLevel {
  none(0),
  rebuildIndex(1),
  salvage(2),
  deep(3);

  const RepairLevel(this.value);
  final int value;
}

/// Raster purpose (`QwvRasterPurpose`). There is no legacy purpose.
enum RasterPurpose {
  view(0),
  print(1);

  const RasterPurpose(this.value);
  final int value;

  static RasterPurpose fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => view);
}

/// Coordinate space used by mapping and space-aware interaction calls.
enum TextSpace {
  user(0),
  display(1),
  device(2);

  const TextSpace(this.value);
  final int value;
}

/// Cluster visibility classification.
enum TextVisibility {
  unspecified(0),
  unknown(1),
  visible(2),
  invisible(3),
  blank(4),
  semanticOnly(5);

  const TextVisibility(this.value);
  final int value;

  static TextVisibility fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => unknown);
}

/// Writing mode of a cluster.
enum TextWritingMode {
  unknown(0),
  horizontal(1),
  vertical(2);

  const TextWritingMode(this.value);
  final int value;

  static TextWritingMode fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => unknown);
}

/// Text direction of a cluster.
enum TextDirection {
  unknown(0),
  ltr(1),
  rtl(2),
  ttb(3),
  btt(4);

  const TextDirection(this.value);
  final int value;

  static TextDirection fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => unknown);
}

/// Font diagnostic stages (`QWV_FONT_DIAG_STAGE_*`).
abstract final class FontDiagnosticStage {
  static const int source = 0;
  static const int selection = 1;
}

/// Severity values used by font and snapshot diagnostics.
abstract final class DiagnosticSeverity {
  static const int info = 0;
  static const int warning = 1;
  static const int error = 2;
}

/// Values returned by `qwv_operation_cancel()`.
abstract final class CancelResult {
  static const int accepted = 0;
  static const int alreadyRequested = 1;
  static const int tooLate = 2;
  static const int unknownOperation = 3;
}

/// Operation states reported by `qwv_operation_state()`.
enum OperationState {
  unknown(0),
  queued(1),
  running(2),
  completed(3),
  cancelled(4),
  failed(5);

  const OperationState(this.value);
  final int value;

  static OperationState fromValue(int value) =>
      values.firstWhere((e) => e.value == value, orElse: () => unknown);
}

/// Values returned by `qwv_operation_release()`.
abstract final class ReleaseResult {
  static const int done = 0;
  static const int unknown = 1;
  static const int busy = 2;
}

/// Hit kinds reported by hit testing (`QWV_TEXT_HIT_*`).
abstract final class TextHitKind {
  static const int none = 0;
  static const int cluster = 1;
}

/// Raster request flags (`QWV_RASTER_FLAG_*`).
abstract final class RasterRequestFlags {
  static const int allowTruncated = 1 << 0;
}

/// Raster report flags (`QWV_RASTER_REPORT_FLAG_*`).
abstract final class RasterReportFlags {
  static const int truncated = 1 << 0;
}

/// Print-path limits enforced by the Dart binding.
///
/// The shared library applies the effective document print permission and fails
/// `PRINT` closed for `denied` or `unknown`. For `reducedQuality` the reader
/// must stay at or below 150 dpi and must not export the original document or
/// a full-resolution raster. The binding enforces the resolution limit on every
/// `PRINT` raster request: `scale` is device pixels per display point and one
/// display point is 1/72 inch, so `dpi = scale * 72`. Requests above
/// [reducedQualityMaxDpi] are rejected with
/// `QuirewiseReducedQualityPrintException` before the native call.
abstract final class PrintPolicy {
  /// PDF display points per inch.
  static const double pointsPerInch = 72.0;

  /// Maximum print resolution for a `reducedQuality` document.
  static const double reducedQualityMaxDpi = 150.0;

  /// Maximum `RasterRequest.scale` for a `reducedQuality` `PRINT` request.
  static const double reducedQualityMaxScale =
      reducedQualityMaxDpi / pointsPerInch;
}

/// Reason bits for tri-state content flags whose value is unknown.
abstract final class PageContentUnknown {
  static const int contentFilter = 1 << 0;
  static const int streamDecode = 1 << 1;
  static const int formDepth = 1 << 2;
  static const int formCycle = 1 << 3;
  static const int opLimit = 1 << 4;
  static const int resource = 1 << 5;
  static const int syntax = 1 << 6;
  static const int pattern = 1 << 7;
  static const int annotation = 1 << 8;
  static const int visibility = 1 << 9;
  static const int inlineImage = 1 << 10;
  static const int unavailable = 1 << 31;
}
