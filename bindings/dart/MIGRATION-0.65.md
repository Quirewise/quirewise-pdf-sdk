# Migrating the Dart binding from 0.64 to 0.65 (shared library ABI 2 → 3)

Quirewise 0.65.0 is a **breaking** release for the Dart package. The native
shared library moves from ABI 2 to ABI 3 and the package FFI layer, public API
and document-loading contract were rebuilt for it. There is no compatibility
layer: an ABI 2 native library is rejected before any structure is read, optional
symbol probing is gone, and none of the old fallback call paths remain.

The normative C contract is [`docs/ABI-3.md`](../../docs/ABI-3.md); the C-side
migration table is [`docs/MIGRATION-ABI-3.md`](../../docs/MIGRATION-ABI-3.md).
This document maps the Dart API.

## 1. Versions and artefacts

| Item | 0.64 | 0.65 |
|---|---|---|
| Dart package `quirewise_pdf` | 0.64.0 | **0.65.0** |
| Shared library ABI | 2 | **3** (`QWV_ABI_VERSION 3`) |
| Library version | 0.64.x | **0.65.0** |
| Windows binary | ABI 2 copy | **`quirewise.dll`** |
| Linux binary | ABI 2 `.so` | **`libquirewise.so`** |
| Old-library behaviour | symbol probes + fallback matrix | **rejected at `qwv_abi_version()`** |
| API style | async `DocumentSource` | **synchronous, value-based `QuirewiseDocument`** |

Pin the Dart package and the native binary to the same release. A 0.65 Dart
binding must not be paired with an ABI 2 binary, and a 0.64 binding must not be
paired with an ABI 3 binary.

## 2. Library loading: no fallback

`QuirewiseBindings.tryLoad()` (nullable, capability-probing) is removed. Use
`QuirewiseNative.load({libraryPath})`:

| 0.64 | 0.65 |
|---|---|
| `QuirewiseBindings.tryLoad()` returning `null` when missing | `QuirewiseNative.load()` throwing `QuirewiseLibraryMissingException` |
| probe `providesSymbol` / `supportsRepair` / `supportsCancel` etc. | all 86 ABI 3 symbols bound eagerly after the version gate |
| loaded ABI 2 library opened through older routes | `QuirewiseIncompatibleLibraryException(reportedAbi: 2, expectedAbi: 3)`; no other symbol resolves |
| `QUIREWISE_DLL` → exe dir → bare name | `libraryPath` → `QUIREWISE_DLL` → exe dir → current dir; explicit/env path never replaced |
| no reported binary identity | `native.libraryPath`, `native.librarySha256`, `native.abiVersion`, `native.version`, `native.boundSymbolCount` |
| missing/corrupt/permission errors collapsed | `QuirewiseLibraryMissingException`, `QuirewiseLibraryLoadException`, `QuirewiseIncompatibleLibraryException` |

The loader reads the file for its SHA-256 before opening it, so a permission
denied read fails as `QuirewiseLibraryLoadException` and a missing file as
`QuirewiseLibraryMissingException`. Every call that takes a **gated** structure
sets `struct_size = sizeof`, `abi_version = 3` and `reserved = 0` (the 17 fully
gated structures; 2 diagnostics carry only `reserved` and 4 value/array
elements have no gate — see `docs/ABI-3.md`); the library rejects a mismatched
gate with `struct_size` (-16) or `abi_mismatch` (-15).

## 3. Document API

The async `DocumentSource` abstraction, `QuirewiseDocumentSource`,
`EngineException`/`EngineErrorCode` and the `DocumentInfo` snapshot are removed.
The package is now synchronous FFI; move long work to an isolate yourself.

| 0.64 | 0.65 |
|---|---|
| `QuirewiseDocumentSource()` + `await source.open(path, password: ...)` | `QuirewiseDocument.open(path, password: ..., repairLevel: ..., fontPolicy: ..., native: ...)` |
| `await source.close()` | `document.close()` (idempotent); methods after close throw `StateError` |
| `info.pageCount`, `info.repairCount` | `document.pageCount`, `document.repairCount` |
| `info.security` | `document.securityInfo` |
| `info.metadata` / `info.title` / `info.author` | `document.metadata` / `document.title` / `document.author` |
| `info.encrypted` (`bool?` derived) | `document.securityInfo.encrypted` (`bool?` derived from `encryption`) |
| wrong password at `open` threw an error | `open` returns a locked handle with `lockState == DocumentLockState.wrongPassword`; `unlock` throws `security` (-13) |
| `DocumentInfo` captured at open | query `metadata`, `securityInfo`, `outline`, `pageLabels` on demand or cache them in your model |
| `EngineException` + `EngineErrorCode` enum | `QuirewiseStatusException` with `status` (int), `statusName` (stable token), `operation`, `detail` |

`QwvStatus` constants and `native.statusName(status)` give the stable tokens
(`ok`, `invalid_argument`, `io`, `format`, `security`, `cancelled`,
`resource_limit`, `abi_mismatch`, `struct_size`, ...). Map errors on `status`
first; do not parse messages.

## 4. Geometry, labels, preferences and flags

`PageInfo` is replaced by `PageGeometry`. Raw boxes are always present in ABI 3
(no nullable geometry fallback), and the display size includes `/UserUnit` and
`/Rotate` exactly once.

| 0.64 | 0.65 |
|---|---|
| `await source.pageInfo(i)` | `document.pageGeometry(i)` |
| `page.index`, `page.width`, `page.height`, `page.rotation` | same names on `PageGeometry` |
| `page.mediaBox`, `page.cropBox` (nullable) | `mediaBox`, `cropBox` (`PdfRect`, always known); `effectiveCropBox` |
| `page.hasCropBox`, `page.userUnit` (nullable) | `bool`, `double` |
| `page.label` (nullable) | `document.pageLabels.labelFor(i)` (no cache); `PageGeometry` does not embed the label |
| `userRectToDisplay` / `displayRectToUser` | same methods on `PageGeometry` |
| `await source.pageLabels()` (nullable) | `document.pageLabels` (never null; empty ranges = default decimal) |
| `await source.viewerPreferences()` (nullable) | `document.viewPreferences` |
| `pageInfo(page, detectContent: true)` + `contentUnknownReason` | `document.pageContentFlags(page)`; `unknownReason` + `PageContentUnknown` bits |
| `PageInfo.hasText` etc. (`bool?`) | `PageContentFlags.hasText` etc. (`bool?`, tri-state) |
| `pageContentUnknown*` constants | `PageContentUnknown.*` |
| no page analysis | `document.pageAnalysis(page)` returning `PageAnalysis` |

`PageLabels`, `PageLabelRange`, `PageLabelStyle` keep their shapes. A
`PageGeometry` no longer carries a cached label; resolve labels through
`pageLabels.labelFor(index)`.

## 5. Text and interaction

The ABI 2 `QwvTextRun` page-text model and all conversion helpers are gone. ABI 3
exposes one snapshot: lines, clusters, UTF-16 and byte ranges, quads, search,
hit testing, selections and mapping.

| 0.64 | 0.65 |
|---|---|
| `pageText` runs (x0/y0/x1/y1/text/font/size/colour) | `document.textSnapshot(page, flags: ...)`; `TextLine`, `TextCluster` |
| default visual lines only | flags 0 = visual lines/paint order; `TextSnapshotFlags.readingOrder` builds the logical reading-order view and interaction model |
| `TextRun` coordinates as user-space rectangles | `TextLine.bbox`, `inkBbox`, `originX/Y`, `directionX/Y`; `TextCluster.quad` in user space (`PdfQuad`) |
| no logical clusters | `TextCluster` with visibility, writing mode, direction, flags, glyph/source counts, u16/byte ranges and selection quad |
| no search | `snapshot.search(query, fromNormU16: ...)` on normalized text; `TextSearchResult` |
| no selection/copy | `selectLogical`, `selectNormalized`, `selectPoints`; `TextSelection.copyText()` / `text` |
| no hit testing | `snapshot.hitTest(userX, userY)`; `TextHit` with `noIndex` for misses |
| no coordinate mapping | `TextMapping.init(native, pageGeometry, ...)`; `hitTestSpace`, `selectPointsSpace` |
| no cluster conversion helpers | `clusterU16Range`, `clusterByteRange`, `clusterQuad`, `clusterText`, `sourceTextForU16Range`, `sourceTextForByteRange` |
| no strict Dart UTF helpers | `strictUtf8Encode/Decode`, `sliceUtf16`, `sliceUtf8`, `utf16OffsetToUtf8Byte`, `checkUtf16Range`, `checkUtf8Range` |

Reader migration sketch:

```dart
// 0.64: page text runs
final runs = await source.pageText(0);

// 0.65: snapshot + clusters + selection
final snapshot = document.textSnapshot(
  0,
  flags: TextSnapshotFlags.readingOrder,
);
try {
  final result = snapshot.search('library');
  if (result.found) {
    final selection = snapshot.selectNormalized(
      result.normStartU16,
      result.normEndU16,
    );
    try {
      final copied = selection.copyText(); // logical order, cluster-aligned
      final quads = selection.quads;       // page user space
    } finally {
      selection.close();
    }
  }
} finally {
  snapshot.close();
}
```

Important semantics:

- Offsets are UTF-16 code units; byte offsets are UTF-8. Conversions never split
  a surrogate pair; an interior offset maps to its scalar start.
- Cluster ranges are half-open and may be empty. Selections expand to whole
  clusters; a reversed drag reports `reversed == true` and anchor > focus.
- `sourceText` joins lines with `U+000A`; glyphless/formula-only lines add no
  characters and no invented line break.
- A snapshot borrows its data from the document; close it before the document.
  Selections are owned copies and survive closing the snapshot.

## 6. Raster and cancellation

ABI 2's separate raster entries (`qwv_raster_page*`, legacy purpose numbers,
`qwv_free_pixels`, report-free aliases) are removed. ABI 3 has one `qwv_raster`
with gated request/report structures.

| 0.64 | 0.65 |
|---|---|
| `RasterRequest(page:, scale:, outWidth:, outHeight:, x/y/width/height, purpose:, allowTruncated:)` | `RasterRequest(purpose:, scale:, maxPixels:, region: PdfRect?, allowTruncated:, operationId:)`; `page` is a parameter of `document.raster(page, request: ...)` |
| `RasterPurpose.legacy` / `view` / `print` | `RasterPurpose.view` / `print` only; purpose `2` is rejected |
| `Raster` with `rgba` | `RasterImage` with `pixels` (RGBA8, copied), `bytes`, `width`, `height` |
| `rasterized.rgba` | `image.pixels` |
| `outWidth`/`outHeight` fit box | not part of ABI 3; choose `scale` or render then resize |
| `RasterDiagnostics.completeness/gaps` | `RasterImage` fields `coverage`, `truncated`, `opsApplied`, `opsSkipped`, `annotationsMissingAppearance`, `widgetsMissingAppearance`, `needsAppearances`; classify in the caller |
| `RasterOperation.begin()` (no argument) | `RasterOperation.begin(document.native)`; `cancelById/stateById/releaseById` need a loaded binding |
| `RasterOperation.cancelById(id)` | `RasterOperation.cancelById(native, id)` |
| old-library region/purpose/cancel fallback | none: an ABI 2 library never loads, and the ABI 3 calls always use the unified entry |
| `unknown` completeness on old libraries | `PrintPermission.unknown` is a fail-closed print state, never a render fallback |

`RasterImage.capture` frees the native report after copying the pixels. Budget
failure throws `resource_limit` and allocates no pixels; truncation requires
`allowTruncated: true`; pre-cancel returns `cancelled` before page/permission/
budget checks; a running cancel may lose the race. Operation ids are process
unique and single use; cancel is idempotent and safe from another isolate.

## 7. Print permission and security

| 0.64 | 0.65 |
|---|---|
| `DocumentEncryption` (`unknown/none/encrypted`) | same names (`DocumentEncryption`) |
| `DocumentLockState` (`unknown/unlocked/locked/wrongPassword`) | `DocumentLockState` (`unlocked/locked/wrongPassword`; no `unknown`) |
| `DocumentPrintPermission` (`unknown/allowed/reducedQuality/denied`) | `PrintPermission` (same values, new name) |
| `DocumentSession` (`unknown/none/user/owner`) | `DocumentSession` (same names) |
| caller enforced print permission | the library fails closed for `PRINT` on `denied`/`unknown`; for `reducedQuality` the binding rejects `PRINT` above 150 dpi with `QuirewiseReducedQualityPrintException` (`scale * 72` dpi; 150 dpi accepted; `VIEW` and owner/allowed sessions unaffected) |
| `/PrintScaling` separate | still separate (`viewPreferences.printScalingNone` does not grant print) |

`SecurityInfo.unknown` print permission is never `allowed`. A locked handle
reports `printPermission == unknown` and denies page/text/raster work with
`security`. The owner password grants every permission.

`reducedQuality` printing must stay at or below 150 dpi and must not export the
original document or a full-resolution raster. Pass
`scale <= PrintPolicy.reducedQualityMaxScale` (`150 / 72`) on a `PRINT`
`RasterRequest`; the binding throws `QuirewiseReducedQualityPrintException`
above that boundary before the native call and exposes no original-document or
full-resolution export. The exact 150 dpi scale is accepted. `VIEW` requests
are never capped.

## 8. Font policy and page analysis (new)

ABI 2 had no document font policy and no page analysis. To opt into host font
directories, pass a `FontPolicy` at open or call `setFontPolicy`:

```dart
final document = QuirewiseDocument.open(
  'paper.pdf',
  fontPolicy: FontPolicy.userDirectories(['/opt/reader/fonts']),
);
document.setFontPolicy(FontPolicy.deterministic); // embedded + built-in only
for (final item in document.fontDiagnostics(0)) {
  print('${item.code} ${item.path ?? ''}');
}
```

The default policy is offline and deterministic: no system directories, no
configured user directories. `FontDiagnostic.code` is the stable token;
`path` may name a host font that was read and must not be copied into logs,
packages or outputs. `setFontPolicy(null)` resets to the default; invalid
policies are rejected without changing the current policy.

`document.pageAnalysis(page)` is opt-in and independent of geometry/content
flags; it classifies hidden text, scan/OCR layers, duplicate layers, structure
and real images without rasterizing. `PageClass`, `PageConfidence`, `PageFlags`
and `PageFlags2` carry the results.

## 9. Tests and CI

The ABI 2 fallback/legacy suites are deleted, not skipped:

- `legacy_region_test.dart` and the `native-v0.2.5` fallback download are gone.
- The old-library step now loads a **real ABI 2** binary and asserts
  `QuirewiseIncompatibleLibraryException` with `reportedAbi == 2`; the test also
  verifies the fixture reports ABI 2 and still exports `qwv_open_file`.
- Tests require `QUIREWISE_DLL`, `QUIREWISE_ABI2_LIBRARY` and
  `QUIREWISE_TEST_FONT_DIR`; missing configuration fails the suite instead of
  skipping it. `QUIREWISE_EXPECT_SHA256` optionally pins the library hash.
- No native test is mocked. Failure tests cover missing library, non-library
  file, permission denied (Windows ACL or Linux `chmod 000`, dropping privileges
  when running as root) and the ABI 2 binary.
- CI runs the Dart suite and `examples/dart_reader` acceptance suite against the
  freshly built ABI 3 library on Windows x64 and Linux x64, and runs the ABI 2
  rejection step separately.

## 10. Checklist

1. Bump `quirewise_pdf` to 0.65.0 and pin the native release to the same tag.
2. Replace `tryLoad`, `DocumentSource` and `EngineException` with
   `QuirewiseNative.load`, `QuirewiseDocument` and
   `QuirewiseStatusException`/status names.
3. Remove code that relied on nullable `PageInfo` boxes, labels on `PageInfo`,
   `qwv_*` symbol probes or legacy raster fallbacks.
4. Move page-text runs to `textSnapshot`; use `TextSelection` for copy and
   `TextMapping` for display/device coordinates.
5. Switch raster calls to the unified request (`scale`, `maxPixels`, `region`,
   `allowTruncated`, `operationId`); drop `legacy` purpose and `outWidth`/`outHeight`.
6. Review print permission handling: for `reducedQuality` keep `PRINT` at
   `scale <= PrintPolicy.reducedQualityMaxScale` (the binding rejects higher
   scales with `QuirewiseReducedQualityPrintException`) and keep any custom
   export path low quality; `unknown`/`denied` must not print.
7. Add explicit `FontPolicy` only where user/system directories are wanted.
8. Update tests to the new failures (missing/wrong library, wrong password at
   `unlock`, gate rejections) and add coverage for ABI 2 rejection.
