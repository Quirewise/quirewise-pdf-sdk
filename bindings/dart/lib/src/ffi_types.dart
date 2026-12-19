// Native structure and function-signature definitions for shared-library
// ABI 3. Every field order, width and alignment mirrors
// `native/include/quirewise/qwv.h` for 64-bit targets; `verifyAbi3Layout()`
// checks `sizeOf()` for all 23 public structures before the first call.
//
// These declarations are deliberately internal. Application code uses the
// value types in `models.dart`, `text.dart` and `raster.dart`; only low-level
// ABI tests and the binding itself allocate these structures.
import 'dart:ffi';

import 'package:ffi/ffi.dart';

/// The shared-library ABI version this package implements (`QWV_ABI_VERSION`).
const int qwvAbiVersion = 3;

/// `sizeof` of every gated/public structure in ABI 3 on 64-bit targets.
const Map<String, int> qwvAbi3StructSizes = <String, int>{
  'QwvRect': 32,
  'QwvQuad': 64,
  'QwvFontOptions': 56,
  'QwvOpenOptions': 40,
  'QwvSecurityInfo': 32,
  'QwvMetadataInfo': 120,
  'QwvPageInfo': 120,
  'QwvViewPreferences': 48,
  'QwvPageLabelRange': 24,
  'QwvPageContentFlags': 40,
  'QwvOutlineEntry': 48,
  'QwvPageAnalysis': 192,
  'QwvTextInfo': 192,
  'QwvTextLine': 232,
  'QwvTextCluster': 192,
  'QwvImageInfo': 272,
  'QwvDiagnostic': 32,
  'QwvFontDiagnostic': 40,
  'QwvTextSearchResult': 40,
  'QwvTextHit': 48,
  'QwvTextMapping': 136,
  'QwvRasterRequest': 88,
  'QwvRasterReport': 96,
};

/// Thrown when the Dart-side structure layout differs from the frozen ABI.
class QwvLayoutMismatch implements Exception {
  QwvLayoutMismatch(this.details);

  final String details;

  @override
  String toString() => 'Quirewise layout mismatch: $details';
}

/// Checks that the Dart FFI structures match the frozen x64 ABI 3 layout.
///
/// Returns the verified `name -> size` map. Throws [QwvLayoutMismatch] when
/// the process is not 64-bit or any structure has an unexpected size.
Map<String, int> verifyAbi3Layout() {
  final pointerBytes = sizeOf<Pointer<Void>>();
  if (pointerBytes != 8) {
    throw QwvLayoutMismatch(
      'ABI 3 requires a 64-bit process (pointers are $pointerBytes bytes)',
    );
  }
  final actual = <String, int>{
    'QwvRect': sizeOf<QwvRect>(),
    'QwvQuad': sizeOf<QwvQuad>(),
    'QwvFontOptions': sizeOf<QwvFontOptions>(),
    'QwvOpenOptions': sizeOf<QwvOpenOptions>(),
    'QwvSecurityInfo': sizeOf<QwvSecurityInfo>(),
    'QwvMetadataInfo': sizeOf<QwvMetadataInfo>(),
    'QwvPageInfo': sizeOf<QwvPageInfo>(),
    'QwvViewPreferences': sizeOf<QwvViewPreferences>(),
    'QwvPageLabelRange': sizeOf<QwvPageLabelRange>(),
    'QwvPageContentFlags': sizeOf<QwvPageContentFlags>(),
    'QwvOutlineEntry': sizeOf<QwvOutlineEntry>(),
    'QwvPageAnalysis': sizeOf<QwvPageAnalysis>(),
    'QwvTextInfo': sizeOf<QwvTextInfo>(),
    'QwvTextLine': sizeOf<QwvTextLine>(),
    'QwvTextCluster': sizeOf<QwvTextCluster>(),
    'QwvImageInfo': sizeOf<QwvImageInfo>(),
    'QwvDiagnostic': sizeOf<QwvDiagnostic>(),
    'QwvFontDiagnostic': sizeOf<QwvFontDiagnostic>(),
    'QwvTextSearchResult': sizeOf<QwvTextSearchResult>(),
    'QwvTextHit': sizeOf<QwvTextHit>(),
    'QwvTextMapping': sizeOf<QwvTextMapping>(),
    'QwvRasterRequest': sizeOf<QwvRasterRequest>(),
    'QwvRasterReport': sizeOf<QwvRasterReport>(),
  };
  final problems = <String>[];
  for (final entry in qwvAbi3StructSizes.entries) {
    final found = actual[entry.key];
    if (found != entry.value) {
      problems.add('${entry.key}: expected ${entry.value}, got $found');
    }
  }
  if (problems.isNotEmpty) {
    throw QwvLayoutMismatch(problems.join('; '));
  }
  return actual;
}

// ---------------------------------------------------------------------------
// Value structures.

final class QwvRect extends Struct {
  @Double()
  external double x0;

  @Double()
  external double y0;

  @Double()
  external double x1;

  @Double()
  external double y1;
}

/// C `QwvQuad`: `double x[4]` followed by `double y[4]`, corners in the order
/// origin, origin+advance, origin+advance+up, origin+up.
final class QwvQuad extends Struct {
  @Double()
  external double x0;

  @Double()
  external double x1;

  @Double()
  external double x2;

  @Double()
  external double x3;

  @Double()
  external double y0;

  @Double()
  external double y1;

  @Double()
  external double y2;

  @Double()
  external double y3;
}

// ---------------------------------------------------------------------------
// Document lifetime and font policy.

final class QwvFontOptions extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Uint32()
  external int flags;

  @Uint32()
  external int reserved2;

  @Size()
  external int userDirCount;

  external Pointer<Pointer<Utf8>> userDirs;

  @Size()
  external int systemDirCount;

  external Pointer<Pointer<Utf8>> systemDirs;
}

final class QwvOpenOptions extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  external Pointer<Utf8> password;

  @Int32()
  external int repairLevel;

  @Uint32()
  external int flags;

  external Pointer<QwvFontOptions> fonts;
}

final class QwvFontDiagnostic extends Struct {
  @Uint32()
  external int severity;

  @Uint32()
  external int stage;

  @Uint32()
  external int codepoint;

  @Uint32()
  external int reserved;

  external Pointer<Utf8> code;

  external Pointer<Utf8> message;

  external Pointer<Utf8> path;
}

// ---------------------------------------------------------------------------
// Security, metadata, geometry, preferences, labels, outline, analysis.

final class QwvSecurityInfo extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Int32()
  external int encryption;

  @Int32()
  external int lockState;

  @Int32()
  external int printPermission;

  @Int32()
  external int session;
}

final class QwvMetadataInfo extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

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

final class QwvPageInfo extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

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

  @Int32()
  external int hasCropBox;

  @Int32()
  external int rotation;

  @Double()
  external double width;

  @Double()
  external double height;

  @Double()
  external double userUnit;
}

final class QwvViewPreferences extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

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

final class QwvPageLabelRange extends Struct {
  @Size()
  external int startPage;

  @Int32()
  external int style;

  @Int32()
  external int startNumber;

  external Pointer<Utf8> prefix;
}

final class QwvPageContentFlags extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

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

final class QwvPageAnalysis extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Size()
  external int pageIndex;

  @Size()
  external int pageCount;

  @Int32()
  external int pageClass;

  @Int32()
  external int confidence;

  @Uint32()
  external int flags;

  @Uint32()
  external int flags2;

  @Uint32()
  external int clusterCount;

  @Uint32()
  external int visibleClusterCount;

  @Uint32()
  external int hiddenClusterCount;

  @Uint32()
  external int unknownClusterCount;

  @Uint32()
  external int blankClusterCount;

  @Uint32()
  external int unmappedClusterCount;

  @Uint32()
  external int glyphlessClusterCount;

  @Uint32()
  external int type3ClusterCount;

  @Uint32()
  external int trHiddenClusterCount;

  @Uint32()
  external int colorHiddenClusterCount;

  @Uint32()
  external int alphaHiddenClusterCount;

  @Uint32()
  external int geometryHiddenClusterCount;

  @Uint32()
  external int layerHiddenClusterCount;

  @Uint32()
  external int coveredHiddenClusterCount;

  @Uint32()
  external int tinyOrZeroClusterCount;

  @Uint32()
  external int visibleOverlapClusterCount;

  @Uint32()
  external int hiddenDuplicateClusterCount;

  @Uint32()
  external int duplicateGroupCount;

  @Uint32()
  external int actualTextSpanCount;

  @Uint32()
  external int markedContentCount;

  @Uint32()
  external int mcidCount;

  @Uint32()
  external int structElementCount;

  @Uint32()
  external int conflictCount;

  @Uint32()
  external int imageCount;

  @Uint32()
  external int pageCoveringImageCount;

  @Uint32()
  external int visibleTextBytes;

  @Uint32()
  external int hiddenTextBytes;

  @Uint32()
  external int ocrTextBytes;

  @Uint32()
  external int unknownTextBytes;

  @Uint32()
  external int searchableTextBytes;

  @Uint32()
  external int allTextBytes;

  @Double()
  external double pageImageCoverage;

  @Uint32()
  external int diagnosticCount;

  @Uint32()
  external int reserved2;
}

// ---------------------------------------------------------------------------
// Text snapshot, clusters, images, diagnostics, search, hit testing, mapping.

final class QwvTextInfo extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Size()
  external int pageIndex;

  @Size()
  external int pageCount;

  @Size()
  external int lineCount;

  @Size()
  external int clusterCount;

  @Size()
  external int charCount;

  @Size()
  external int glyphCount;

  @Size()
  external int sourceCount;

  @Size()
  external int blankClusterCount;

  @Size()
  external int invisibleClusterCount;

  @Size()
  external int unknownVisibilityCount;

  @Size()
  external int glyphlessClusterCount;

  @Size()
  external int unmappedClusterCount;

  @Size()
  external int type3ClusterCount;

  @Size()
  external int realImageCount;

  @Size()
  external int xobjectImageCount;

  @Size()
  external int inlineImageCount;

  @Size()
  external int formImageCount;

  @Size()
  external int smaskImageCount;

  @Size()
  external int syntheticGlyphImageCount;

  @Size()
  external int diagnosticCount;

  @Uint32()
  external int flags;

  @Uint32()
  external int refinement;

  @Uint32()
  external int readingOrderFlags;

  @Uint32()
  external int readingOrderMode;
}

final class QwvTextLine extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Size()
  external int lineId;

  external Pointer<Utf8> text;

  @Size()
  external int textBytes;

  @Size()
  external int charCount;

  external QwvRect bbox;

  external QwvRect inkBbox;

  @Double()
  external double originX;

  @Double()
  external double originY;

  @Double()
  external double directionX;

  @Double()
  external double directionY;

  @Size()
  external int clusterCount;

  @Size()
  external int charQuadCount;

  @Size()
  external int visibleCount;

  @Size()
  external int invisibleCount;

  @Size()
  external int blankCount;

  @Size()
  external int unknownVisibilityCount;

  @Size()
  external int glyphlessCount;

  @Size()
  external int unmappedCount;

  @Size()
  external int type3Count;

  @Size()
  external int paintFirst;

  @Size()
  external int paintLast;
}

final class QwvTextCluster extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Uint32()
  external int cluster;

  @Uint32()
  external int line;

  @Int32()
  external int visibility;

  @Int32()
  external int writingMode;

  @Int32()
  external int direction;

  @Uint32()
  external int flags;

  @Uint32()
  external int glyphCount;

  @Uint32()
  external int sourceCount;

  @Size()
  external int u16Start;

  @Size()
  external int u16End;

  @Size()
  external int byteStart;

  @Size()
  external int byteEnd;

  @Double()
  external double originX;

  @Double()
  external double originY;

  @Double()
  external double baselineX;

  @Double()
  external double baselineY;

  @Double()
  external double advanceX;

  @Double()
  external double advanceY;

  external QwvQuad quad;
}

final class QwvImageInfo extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Int32()
  external int kind;

  @Uint32()
  external int flags;

  @Uint32()
  external int paintIndex;

  @Uint32()
  external int occurrence;

  @Uint32()
  external int inlineIndex;

  @Uint32()
  external int scopeKind;

  @Uint32()
  external int scopeDepth;

  @Int64()
  external int objectNumber;

  @Int64()
  external int generation;

  @Int64()
  external int scopeObjectNumber;

  @Int64()
  external int scopeGeneration;

  @Uint64()
  external int inlineOffset;

  external Pointer<Utf8> resourceName;

  external Pointer<Utf8> scopeName;

  external Pointer<Utf8> blendMode;

  external QwvRect bbox;

  external QwvQuad quad;

  @Uint32()
  external int pixelWidth;

  @Uint32()
  external int pixelHeight;

  @Uint32()
  external int bitsPerComponent;

  @Uint32()
  external int colorComponents;

  @Int32()
  external int isImageMask;

  @Int32()
  external int hasSmask;

  @Int32()
  external int hasOc;

  @Int32()
  external int ocVisible;

  @Int64()
  external int smaskObjectNumber;

  @Int64()
  external int smaskGeneration;

  @Double()
  external double fillAlpha;

  @Double()
  external double strokeAlpha;
}

final class QwvDiagnostic extends Struct {
  @Uint32()
  external int severity;

  @Uint32()
  external int reserved;

  external Pointer<Utf8> code;

  external Pointer<Utf8> message;

  external Pointer<Utf8> location;
}

final class QwvTextSearchResult extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Int32()
  external int found;

  @Uint32()
  external int reserved2;

  @Size()
  external int normStartU16;

  @Size()
  external int normEndU16;
}

final class QwvTextHit extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Int32()
  external int kind;

  @Uint32()
  external int cluster;

  @Uint32()
  external int line;

  @Int32()
  external int caretAfter;

  @Int32()
  external int reversedDirection;

  @Size()
  external int caretU16;
}

final class QwvTextMapping extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  external QwvRect cropBox;

  @Int32()
  external int rotation;

  @Int32()
  external int reserved2;

  @Double()
  external double userUnit;

  @Double()
  external double displayWidth;

  @Double()
  external double displayHeight;

  external QwvRect viewport;

  @Double()
  external double scale;

  @Int32()
  external int mirrorX;

  @Int32()
  external int mirrorY;

  @Int32()
  external int width;

  @Int32()
  external int height;
}

// ---------------------------------------------------------------------------
// Raster and cancellation.

final class QwvRasterRequest extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Int32()
  external int purpose;

  @Uint32()
  external int flags;

  @Double()
  external double scale;

  @Size()
  external int maxPixels;

  @Int32()
  external int hasRegion;

  @Uint32()
  external int reserved2;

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

final class QwvRasterReport extends Struct {
  @Size()
  external int structSize;

  @Uint32()
  external int abiVersion;

  @Uint32()
  external int reserved;

  @Int32()
  external int purpose;

  @Uint32()
  external int flags;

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

  @Uint32()
  external int coverage;

  @Uint32()
  external int reserved2;

  @Size()
  external int annotationsMissingAppearance;

  @Size()
  external int widgetsMissingAppearance;

  @Int32()
  external int needsAppearances;

  @Int32()
  external int reserved3;
}
