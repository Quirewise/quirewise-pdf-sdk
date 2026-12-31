# Upgrading the Quirewise PDF SDK from 0.66.0 to 0.67.0

This page covers pairing, migration and rollback for the 0.67.0 release.

## Versions and downloads

| Item | 0.66.0 (previous) | 0.67.0 (this release) |
|---|---|---|
| Source Git ref | `v0.66.0` | `v0.67.0` |
| Windows/Linux native library | `native-v0.2.8` | `native-v0.2.9` |
| Native assets | `quirewise.dll`, `libquirewise.so`, `NOTICES.txt`, `SHA256SUMS` | same names |
| Dart package `quirewise_pdf` | `0.66.0` | `0.67.0` |

Use the [native-v0.2.9 release](https://github.com/Quirewise/quirewise-pdf-sdk/releases/tag/native-v0.2.9)
for the prebuilt libraries and the
[v0.67.0 source/Dart release](https://github.com/Quirewise/quirewise-pdf-sdk/releases/tag/v0.67.0)
for bindings and source. Compare every download with `SHA256SUMS` and keep
`NOTICES.txt` with redistributed binaries. Native binaries are Windows x64
(clang-cl/MSVC ABI) and Linux x64 (GCC, Ubuntu). Dart 3.11.x is required.
macOS is not a prebuilt target; binaries are not code-signed.

## ABI and compatibility

- The shared library keeps `qwv` ABI **3** and the default **86** exported
  `qwv_*` symbols. The default C header/API ABI (`QuirewisePdfView` 34) and
  the Dart reader/render value API are unchanged. ABI 2 binaries are still
  rejected before any structure is read.
- Existing 0.66.0 reader, search, selection, mapping and raster calls retain
  their names, arguments and semantics. The recommended update is to move the
  Dart package and native library together to 0.67.0; the default API is
  source-compatible for 0.66.0 callers.
- 0.67.0 adds an **optional** edit/scan consumer (`pdf_view_edit.h`, edit API
  ABI 1) when the source build sets `QUIREWISE_PDF_SDK_BUILD_EDIT=ON`. With
  that option the shared view adds up to 33 `qw_pdf_view_edit_*` symbols and
  requires a linked PDF built with `QUIREWISE_PDF_BUILD_EDIT=ON` and
  `QUIREWISE_PDF_BUILD_SCAN=ON`, plus public ImgProc and Vision packages. The
  prebuilt `quirewise.dll` and `libquirewise.so` keep this optional surface
  **disabled** and remain plain ABI 3 libraries.
- Dart callers get `ViewEditDocument`/`ViewEditNative` in the 0.67.0 package.
  They require a separate `Quirewise::PdfView` shared library built with edit
  enabled (`QUIREWISE_PDF_VIEW_DLL`); the prebuilt qwv library is not that
  library. Missing optional symbols are reported explicitly, never replaced
  by a fallback library.

## Initialization and minimal calls

C: point `QUIREWISE_DLL` at the matching library or pass an explicit path.
Call `qwv_abi_version()` before filling any ABI 3 structure, reject anything
other than 3, then use the existing document/open and page calls:

```c
QwvOpenOptions options;
void *document = NULL;
qwv_open_options_init(&options);
if (qwv_abi_version() == QWV_ABI_VERSION &&
    qwv_open_document("paper.pdf", &options, &document) == QWV_STATUS_OK) {
    /* read geometry/text/raster; close with qwv_close */
    qwv_close(document);
}
```

Dart:

```dart
final document = QuirewiseDocument.open('paper.pdf');
try {
  final page = document.pageGeometry(0);
  // existing 0.66.0 calls continue to work
  print('${page.width} x ${page.height} pt');
} finally {
  document.close();
}
```

The optional edit/scan consumer is a separate API. A minimal pattern is:
open a buffer with `ViewEditDocument.open`/`ViewEditNative`, inspect eligible
draws, call `scanDetect` or `scanDetectQuad`, mutate only on an explicit apply
call, undo with `undo` if needed, and write the result through the editor.
Library-owned previews and edit handles must be released by their documented
close/free functions.

## What changed

- Optional draw-image replacement and page/draw rotation, Gray8 and RGB scan
  deskew, expanded-canvas scan, page-box reframe, perspective/dewarp/crop
  consumers and lossless/JPEG image8 rewrite.
- The Dart package exposes the corresponding `ViewEditDocument` and
  `ViewEditGeometry` surface and optional real-library tests.
- The pinned public dependency locks move to the 0.67.0 release revisions and
  the `native-v0.2.9` tag is built from those public commits.

## Lifecycle and errors

- Close every `QuirewiseDocument` (`qwv_close_document` / Dart `close()`); a
  document must not be used after close. Cancel requests through the public
  operation API and release ownership-bearing results as documented.
- The optional edit API requires an unencrypted PDF. Apply operations are
  explicit; preview/detect calls do not mutate the document. Undo/redo and
  save/reopen are documented in `view/README.md`.
- ABI gates return `qwv/abi_mismatch`, `qwv/struct_size` or the documented
  status for a wrong library/layout. Do not probe optional edit symbols on
  the default library.
- Optional scan refusals remain explicit: `pdf/scan_not_eligible`,
  `pdf/scan_quad_low_confidence`, `pdf/scan_quad_not_detected`,
  `pdf/scan_dewarp_low_confidence`, `pdf/scan_dewarp_not_detected`,
  `pdf/scan_crop_out_of_range`, `pdf/edit_lossy_not_allowed`, and
  `pdf/scan_not_built` when the optional build/flags are absent. A refusal
  leaves the editor, history and bytes unchanged; there is no silent
  flattening or fallback.

## Limits and unverified items

- The prebuilt native release is the default ABI 3 reader/renderer; edit and
  scan APIs are source-build optional. Do not claim that the prebuilt library
  contains them.
- The optional edit consumer is limited to its documented eligibility rules:
  unencrypted IMAGE_ONLY pages with one editable draw for scan correction;
  multi-draw/vector/annotation pages return `pdf/scan_not_eligible`.
- Not implemented or not verified in this release include SMask composition
  scanning, ICC/CMYK/16-bit conversion scanning, JPX/JBIG2/CMYK image rewrite,
  CCITT/Indexed re-encoding, custom crop placement matrices and positive
  `dewarp LOW_CONFIDENCE` cases. An annotated real photographed/scanned
  corpus is not included; synthetic and self-authored fixtures only.
- MSVC/clang variants other than the published Windows x64 clang-cl build,
  macOS, sanitizer, 32-bit and real-scan accuracy remain outside this
  release's verification matrix. See `docs/ABI-3.md`, `view/README.md` and
  `bindings/dart/README.md` for full contracts.

## Rollback

Keep the previous pair (`v0.66.0`, `native-v0.2.8` and Dart `0.66.0`)
available. For an existing 0.66.0 reader/render workflow, pin both the Dart
package and native library back together if a regression is found; do not mix
an older binding with a newer native binary or overwrite published assets.
0.67.0 optional edit/scan output and edit projects require the 0.67.0 source
and matching edit-enabled build; they are not a supported 0.66.0 workflow.
Retain the affected input, library SHA-256 and error detail (`QwvStatus` or
`ViewEditStatusException`) for a corrected 0.67.x release without replacing
existing tags or assets.
