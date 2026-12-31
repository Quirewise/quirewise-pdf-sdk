# Quirewise PDF for Dart

English · [简体中文](README.zh-CN.md)

Open PDF documents, inspect page geometry and metadata, read text with reading
order, search, select, copy, map coordinates and render RGBA pages through the
Quirewise shared library. The package targets **shared-library ABI 3** and the
**0.67.0** SDK; Flutter is optional.

The native library is `quirewise.dll` (Windows x64) or `libquirewise.so` (Linux
x64) from the matching native release. Pin the Dart package and the native
binary to the same release. A library reporting any ABI other than 3 is
rejected explicitly; there is no ABI 2 fallback and no optional-symbol probing.

```yaml
dependencies:
  quirewise_pdf:
    git:
      url: https://github.com/Quirewise/quirewise-pdf-sdk.git
      ref: v0.67.0
      path: bindings/dart
```

Upgrading from 0.66.0? Version 0.67.0 keeps ABI 3 and the existing value API;
see the [0.67.0 upgrade guide](../../docs/UPGRADE-0.67.0.md). Upgrading from
0.64.0? Read [MIGRATION-0.65.md](MIGRATION-0.65.md): 0.65.0 is a breaking
release with a new FFI layer, a value-based reader API, a unified text
snapshot model and no legacy-library routes. For the C contract see
[`docs/ABI-3.md`](../../docs/ABI-3.md) and
[`docs/MIGRATION-ABI-3.md`](../../docs/MIGRATION-ABI-3.md).

## Library loading and the ABI gate

`QuirewiseNative.load()` resolves the library in this order:

1. the explicit `libraryPath` argument;
2. the `QUIREWISE_DLL` environment variable;
3. the platform file name next to the running executable;
4. the platform file name in the current directory.

An explicit path or `QUIREWISE_DLL` is never replaced by another candidate. The
loader reads the file bytes (so it can report a SHA-256), opens the library,
calls **only** `qwv_abi_version()`, and:

- rejects any value other than 3 with `QuirewiseIncompatibleLibraryException`
  before resolving another symbol or touching a structure;
- then checks `qwv_abi_check(3)` and binds all 86 public symbols eagerly;
- verifies the 23 Dart structure sizes against the frozen 64-bit ABI 3 layout.

Report the loaded identity after a successful gate:

```dart
final native = QuirewiseNative.load();
print('${native.libraryPath} sha256=${native.librarySha256} '
    'abi=${native.abiVersion} version=${native.version} '
    'symbols=${native.boundSymbolCount}');
```

Failure modes are typed: `QuirewiseLibraryMissingException` (no file),
`QuirewiseLibraryLoadException` (unreadable, permission denied or not a shared
library), `QuirewiseIncompatibleLibraryException` (wrong ABI) and
`QuirewiseStatusException` (a native call returned a non-zero
`QwvStatus`). `QuirewiseNative.load` never falls back to an older library.

## Quick start

```dart
import 'package:quirewise_pdf/quirewise_pdf.dart';

void main() {
  final document = QuirewiseDocument.open('paper.pdf');
  try {
    final page = document.pageGeometry(0);
    print('${page.width}x${page.height} pt, rotate=${page.rotation}');

    final snapshot = document.textSnapshot(
      0,
      flags: TextSnapshotFlags.readingOrder,
    );
    try {
      print(snapshot.sourceText);
      final hit = snapshot.hitTest(12.75, 189.85);
      if (hit.isHit) {
        final selection = snapshot.selectLogical(hit.caretU16, hit.caretU16 + 2);
        try {
          print(selection.copyText());
        } finally {
          selection.close();
        }
      }
    } finally {
      snapshot.close();
    }

    final image = document.raster(
      0,
      request: const RasterRequest(scale: 2.0, purpose: RasterPurpose.view),
    );
    print('${image.width}x${image.height} RGBA bytes=${image.bytes}');
  } finally {
    document.close();
  }
}
```

The binding is synchronous FFI. A document handle is not thread-safe: use one
document per isolate and close it when finished. When a UI must stay responsive,
run long work in a helper isolate; operation ids are process-global, so a
render can be cancelled from another isolate.

## Documents, geometry, security and metadata

| API | Purpose |
|---|---|
| `QuirewiseDocument.open(path, {password, repairLevel, fontPolicy, native})` | Open a UTF-8 path; encrypted documents open locked |
| `pageCount`, `documentBytes`, `repairCount`, `lockState` | Document facts |
| `unlock([password])` | Unlock; a wrong password throws `security` (-13) |
| `securityInfo` | Encryption, lock state, effective print permission, session |
| `metadata`, `title`, `author` | Decoded `/Info` snapshot; Dart copies survive `close()` |
| `pageGeometry(index)` | Raw media/crop boxes, rotation, display size, `/UserUnit` |
| `viewPreferences` | `/ViewerPreferences` subset |
| `pageLabels` | `/PageLabels` ranges and `labelFor(index)` |
| `outline` | Flattened outline entries |
| `pageContentFlags(index)` | Tri-state content flags (`bool?`, never guessed) |
| `pageAnalysis(index)` | Opt-in page classification (hidden text, scan/OCR, duplicates, structure) |
| `textSnapshot(index, {flags})` | Text snapshot; caller closes it |
| `raster(index, {request})` | Unified raster entry; returns copied RGBA8 |
| `fontPolicy`, `setFontPolicy`, `refreshFonts`, `fontDiagnostics` | Document-level font policy and diagnostics |
| `close()` | Release the handle; idempotent |

`PageGeometry` keeps raw boxes in PDF user space (unrotated, before `/UserUnit`)
separate from display size (`width`, `height`: rotated effective CropBox times
`/UserUnit` exactly once) and the normalised clockwise `rotation`.
`PdfRect userRectToDisplay(...)` and `displayRectToUser(...)` apply rotation and
`/UserUnit` once and are exact inverses.

Encrypted documents open in the locked state. Passing a wrong password to
`open` still returns a handle whose `lockState` is
`DocumentLockState.wrongPassword`; calling `unlock` with a wrong password throws
`QuirewiseStatusException` with status `QwvStatus.security` and leaves the
handle usable for another attempt. The owner password grants every permission.

`SecurityInfo.printPermission` is independent of `/PrintScaling`:

| `PrintPermission` | Meaning for the reader |
|---|---|
| `allowed` | Normal printing |
| `reducedQuality` | Printing is allowed only through a path at or below 150 dpi that cannot export the original document or full-resolution raster |
| `denied` | Do not print; `VIEW` rendering still works after user unlock |
| `unknown` | Do not print; `unknown` is never `allowed` |

`PRINT` raster requests fail closed with `security` for `denied` or `unknown`
permissions. A pre-cancelled operation returns `cancelled` before the
permission check.

For `reducedQuality`, the binding enforces the 150 dpi ceiling on every `PRINT`
raster request before calling the library:

```dart
final document = QuirewiseDocument.open('restricted.pdf', password: 'user');
// reducedQuality: dpi = scale * 72, so scale must be <= 150 / 72.
final page = document.raster(
  0,
  request: const RasterRequest(
    purpose: RasterPurpose.print,
    scale: 2.0, // 144 dpi: allowed
  ),
);
try {
  document.raster(
    0,
    request: const RasterRequest(
      purpose: RasterPurpose.print,
      scale: 4.0, // 288 dpi: refused before the native call
    ),
  );
} on QuirewiseReducedQualityPrintException catch (error) {
  print('refused ${error.requestedDpi} dpi > ${error.maxDpi} dpi');
}
```

`scale` is device pixels per display point and one display point is 1/72 inch,
so `dpi = scale * 72`; `PrintPolicy.reducedQualityMaxDpi` (150) and
`PrintPolicy.reducedQualityMaxScale` (`150 / 72`) expose the limit. The exact
150 dpi boundary is accepted (float-safe), requests above it throw
`QuirewiseReducedQualityPrintException` with `scale`, `requestedDpi` and
`maxDpi`, allocate no pixels and leave the handle usable. The check runs in
`RasterImage.capture`, so `document.raster` and direct capture calls are both
covered. `VIEW` requests are never limited, and an `allowed` session (including
an owner unlock) is not limited. The binding exposes no original-document or
full-resolution export API, so the ≤ 150 dpi raster path is the only `PRINT`
path available to a reduced-quality session; a consumer that adds its own
export must keep that path low quality as well.

`PageContentFlags` values are tri-state: `true`, `false` or `null` (not
determined). `unknownReason` carries `PageContentUnknown` bits; never treat
`null` as absent. `PageAnalysis` is separate and opt-in: it never changes page
geometry or content flags and never rasterizes.

## Text snapshots, clusters and interaction

`textSnapshot(index, flags: ...)` accepts 0 (visual lines and paint order) or
`TextSnapshotFlags.readingOrder` (logical reading order for multi-column
pages, vertical writing, RTL, structure trees, tables and formulas) plus
`TextSnapshotFlags.skipGlyphImages` (accepted for uniformity; synthetic glyph
images are never produced).

- **Text model:** `sourceText` is the logical page text (lines in reading order,
  one `U+000A` between lines). `normalizedText` applies search normalization:
  compatibility ligature expansion, optional diacritic folding, zero-width
  removal, simple case folding, whitespace collapse and line-break hyphen
  joining.
- **Offsets:** text interaction offsets are UTF-16 code units (`*U16`); byte
  offsets are UTF-8 bytes. Cluster ranges are half-open `[start, end)` and may
  be empty for glyphless or unmapped clusters. Conversions never split a
  surrogate pair; an interior offset maps to the start of its scalar.
- **Clusters:** `TextCluster` carries identity, visibility, writing mode,
  direction, flags, glyph/source counts, both ranges, origin, baseline, advance
  and a selection quad in page user space.
- **Selection:** `selectLogical`, `selectNormalized` and `selectPoints` expand
  to whole clusters, so ligatures, combining sequences, ActualText spans and
  surrogate pairs are never split. A `TextSelection` owns copied text, cluster
  ids and quads and survives closing the snapshot; release it with `close()`.
- **Search:** runs on normalized text. `search(query, fromNormU16: ...)`
  returns normalized offsets; `normalizedRangeToLogical` and
  `logicalRangeToNormalized` bridge to logical offsets. An empty query or a
  query past the text reports `found == false` with success.
- **Hit testing:** works in page user space (points, `y` up). A miss reports
  `TextHitKind.none` with cluster and line `TextHit.noIndex` (`0xFFFFFFFF`).

`TextMapping.init(native, pageGeometry, {viewport, scale, mirrorX, mirrorY})`
maps user, display and device space. Device pixel centres are
`(px + 0.5, py + 0.5)`; viewport extents use `ceil()`. `hitTestSpace` and
`selectPointsSpace` accept display or device coordinates through a mapping.
Release a mapping with `dispose()`.

### UTF-8, UTF-16 and negative cases

The public helpers in `offsets.dart` validate input before it reaches the
native API:

```dart
final bytes = strictUtf8Encode('A\u{20000}\uFE01B😀'); // 13 UTF-8 bytes
final text = strictUtf8Decode(bytes);                   // strict, never U+FFFD
final piece = sliceUtf16(text, 1, 4);                   // U+20000 + VS16
final span = sliceUtf8(bytes, 0, 8);                    // same, byte range
final offset = utf16OffsetToUtf8Byte(text, 2);          // 1 (scalar start)
```

- `strictUtf8Encode` / `strictUtf8Decode` reject malformed UTF-8, overlong
  forms, encoded surrogates, values above U+10FFFF and unpaired surrogates.
- `sliceUtf16` / `sourceTextForU16Range` reject negative, reversed and
  out-of-range spans and endpoints that would split a surrogate pair.
- `sliceUtf8` / `sourceTextForByteRange` reject negative, reversed and
  out-of-range spans, endpoints inside a multi-byte sequence and malformed
  UTF-8.
- The native conversion entries reject out-of-range cluster ids and offsets with
  `invalid_argument` and reject a malformed raw UTF-8 query without touching the
  result structure. Searching with an embedded NUL throws `ArgumentError`.

## Raster, permissions and cancellation

`RasterRequest` selects a purpose (`view` or `print`), `scale` (device pixels
per display point), `maxPixels` (`0` selects the 4096 × 4096 default), an
optional display-space `region` (`PdfRect`, top-left origin, `y` down),
`allowTruncated` and an optional `operationId`. There is no legacy purpose.
`RasterImage.capture` copies the RGBA8 pixels (top-down, no row padding) and
frees the native report, so the result stays valid after `document.close()`.

- A budget failure throws `resourceLimit` (-11) and allocates no pixels.
- Truncation is opt-in with `allowTruncated: true`; the result then reports
  `truncated == true` and `width * height <= maxPixels`.
- `coverage`, `opsApplied`, `opsSkipped`, `annotationsMissingAppearance`,
  `widgetsMissingAppearance` and `needsAppearances` describe the report.
- `pixelAt(x, y)` returns `(r, g, b, a)`; `nonWhitePixelCount()` counts ink on a
  white background.

Long renders can be cancelled cooperatively:

```dart
final operation = RasterOperation.begin(document.native);
try {
  final image = document.raster(
    0,
    request: RasterRequest(scale: 4.0, operationId: operation.id),
  );
  // A running cancel may lose the race; the image is then complete.
} on QuirewiseStatusException catch (error) {
  if (error.status == QwvStatus.cancelled) {
    // No partial pixels were returned; the handle is still usable.
  }
} finally {
  operation.release();
}
```

Operation ids are process-unique and single-use. Cancel is idempotent and can
be requested from any isolate that can reach the operation table
(`RasterOperation.cancelById` with a loaded binding). A pre-cancelled operation
returns `cancelled` before page, permission or budget work; a running cancel is
observed at raster checkpoints and may lose the race. Cancelling never closes or
invalidates the document handle. `release()` returns `done`, `unknown` or
`busy`.

## Font policy and diagnostics

Font policy is document-level and per handle. The default policy
(`FontFlags.defaultFlags`) allows configured user directories (none by
default) and keeps system discovery off, so it behaves offline and
deterministically. The library copies the directory strings into the handle.

```dart
final document = QuirewiseDocument.open(
  'paper.pdf',
  fontPolicy: FontPolicy.userDirectories(['/opt/reader/fonts']),
);
document.setFontPolicy(FontPolicy.deterministic); // embedded + built-in only
document.refreshFonts();                          // drop cached selections
for (final diagnostic in document.fontDiagnostics(0)) {
  print('${diagnostic.code}: ${diagnostic.message}');
}
```

- `FontFlags.allowUserDirs` probes configured `userDirs` in order.
- `FontFlags.allowSystem` probes configured `systemDirs`, or the platform
  default directories when empty. Host fonts are read-only and must never be
  copied into a package, log or output.
- `FontFlags.deterministic` ignores user and system directories.
- `setFontPolicy(null)` resets the handle to the default policy. Invalid
  policies (unknown flags, missing directory pointers) are rejected without
  changing the current policy; an open with an invalid policy fails.

`fontDiagnostics(page)` resolves the page layout and all glyphs under the active
policy and returns source and selection events such as `pdf/select/identified`,
`pdf/select/deterministic`, `pdf/select/mapped_builtin`,
`pdf/select/mapped_user`, `pdf/font/deterministic` and `pdf/font/missing`.
`FontDiagnostic.code` is the stable identifier; `message` may change; `path`
is informational and may name a host font that was read.

## Repository layout and tests

- `lib/` – the package (`quirewise_pdf.dart` is the public entry point).
- `example/quickstart.dart` – runnable quick start.
- `test/` – real-library tests; fixtures under `test/fixtures/`.
- `tool/load_probe.dart` – library load probe with stable exit codes.
- `../../examples/dart_reader/` – standalone reader example and acceptance
  suite (no LumaLeaf dependency).

The ABI 3 tests require real artefacts and fail rather than skip when configuration is
missing; the optional view edit suite skips explicitly only when its own variable is
unset (see below):

| Variable | Purpose |
|---|---|
| `QUIREWISE_DLL` | ABI 3 `quirewise.dll` or `libquirewise.so` under test |
| `QUIREWISE_ABI2_LIBRARY` | A real ABI 2 binary used only by the rejection tests |
| `QUIREWISE_TEST_FONT_DIR` | Directory holding a font file for user-directory policy tests |
| `QUIREWISE_PDF_VIEW_DLL` | Optional shared `Quirewise::PdfView` built with `QUIREWISE_PDF_SDK_BUILD_EDIT=ON`; enables the view edit/scan Dart suite |
| `QUIREWISE_EXPECT_SHA256` | Optional expected library SHA-256 |

```sh
cd bindings/dart
dart pub get
dart format --output=none --set-exit-if-changed lib test
dart analyze
dart test -r expanded

# Standalone reader example and its acceptance tests
cd ../../examples/dart_reader
dart pub get
dart test
dart run bin/quirewise_reader.dart \
  --pdf ../../bindings/dart/test/fixtures/text/cjk-lines.pdf \
  --lib "$QUIREWISE_DLL" --out reader-out --zoom 2.0 --rotate 0 --query 国家图书馆
```

The suite covers: version/layout gates and full symbol surface; missing, corrupt,
permission-denied and real ABI 2 libraries; open/close/reopen, repair, UTF-8
paths; geometry, labels and preferences; metadata; content flags and page
analysis; security and print permission; text snapshot, clusters, UTF-8/UTF-16
offsets, selections, copy, search, hit testing and mapping; six reading-order
fixtures; font policy and diagnostics; raster modes, regions, budgets,
truncation, invisible text, sheet permissions and cancellation; the reader
sequence with annotated PNG assertions at 0° and 90°.

The native library is built from the SDK checkout with the pinned upstream
sources; see the repository README for `native/tools/` and the CI workflow
`.github/workflows/native.yml`. A real ABI 2 binary for the rejection test can
be downloaded from the legacy native release or built from an older SDK tag;
the test proves it reports ABI 2 and still exports `qwv_open_file` before
asserting the loader's explicit rejection.

## Limitations

- The binding is synchronous and x64-only; it verifies structure sizes at load
  and refuses a non-64-bit process.
- Handles are not thread-safe and must not be closed while a call is running.
  Cancellation never invalidates a handle.
- A running cancellation can lose the race with a completed render; the
  acceptance evidence for a pre-cancelled operation is deterministic, and the
  cross-isolate running test accepts either the cancelled or completed outcome.
- Raw `Qwv*` structures are internal; tests import them for deliberate
  layout-gate negatives. Application code uses the value types.
- Host system fonts are opt-in and read-only. A font directory that does not
  exist is a diagnostic, not an error; the resolver falls back to embedded
  programs and built-in assets.
- The example reader derives its default query from the first token of the
  normalized text and requires a page with at least two clusters; pass `--query`
  for a specific search or use it as a starting point for a real viewer.


## Optional view edit/scan Dart consumer

The additive `ViewEditDocument` / `ViewEditNative` classes in
`lib/src/view_edit.dart` are exported from `package:quirewise_pdf` and wrap a
shared `Quirewise::PdfView` built with `QUIREWISE_PDF_SDK_BUILD_EDIT=ON`
(which requires the PDF library built with EDIT+SCAN and the ImgProc/Vision
packages).  They are a direct FFI consumer of the C11 `qw_pdf_view_edit_*`
API: open memory, enumerate/find draws, read pixels, replace a draw with
opaque RGBA8 or Gray8+alpha, rotate a draw instance/page, run Gray8 scan
deskew detect/preview/apply, run the expanded-canvas scan variants
(`scanPreviewExpanded`/`scanApplyExpanded`), expand the page boxes to the
placed scan canvas (`scanReframeExpanded`, `ViewEditScanReframeInfo`), replace
a draw through the image8 API (`replaceDrawImage8`: lossless unfiltered or
explicitly lossy JPEG with `allowLossy`), undo/redo and serialize the edited
PDF.

Capture correction (requires a shared view linked against PDF `9bafc99` or
newer) is exposed through the `ViewEditGeometry` extension on
`ViewEditDocument`: `scanDetectQuad` returns `ViewEditScanQuadInfo`
(eligibility, Vision state, corners, homography, confidence, rectified
dimensions); `scanPreviewPerspective`/`scanApplyPerspective`,
`scanPreviewDewarp`/`scanApplyDewarp` and
`scanPreviewCrop(page, x, y, width, height)`/`scanApplyCrop(...)` return the
existing `ViewEditScanPreview`/`ViewEditScanApplyInfo` values (preview pixels
are tight Gray8 or RGB24 and `pixels.length` reflects the components).
Perspective and dewarp apply only on Vision FOUND (`pdf/scan_quad_low_confidence`,
`pdf/scan_quad_not_detected`, `pdf/scan_dewarp_low_confidence` and
`pdf/scan_dewarp_not_detected` are surfaced as `ViewEditStatusException`
status -5); an out-of-range crop is `pdf/scan_crop_out_of_range`; pages with
multiple draws, vector text or annotations remain `pdf/scan_not_eligible`
without mutation.

Set `QUIREWISE_PDF_VIEW_DLL` to that shared library to run
`test/view_edit_test.dart` with real native calls.  When the variable is
absent the optional group is reported as skipped; the existing ABI 3 suite
still fails on missing `QUIREWISE_DLL`.  The view edit ABI is separate from
the ABI 3 `quirewise.dll` target and never falls back to it.  The Dart binding
does not expose the PDF Edit project journal; event 11/12/13 replay remains
covered by the PDF/C11 evidence.
