# Changelog

## 0.67.0 - optional edit/scan consumer (C11 and Dart)

This release keeps `qwv` ABI 3, the default 86 exported `qwv_*` symbols and
the existing Dart reader/render APIs. Pair the `v0.67.0` source and Dart
package with the `native-v0.2.9` native release. The prebuilt native libraries
keep the optional edit/scan surface disabled; the additions below are
available in source builds with `QUIREWISE_PDF_SDK_BUILD_EDIT=ON` and the
matching PDF/ImgProc/Vision dependencies.

See the [0.67.0 upgrade guide](docs/UPGRADE-0.67.0.md).

- `QUIREWISE_PDF_SDK_BUILD_EDIT=ON` (default OFF) exposes the optional
  `Quirewise::PdfView` edit/scan C11 API in
  `pdf_view_edit.h` (ABI 1): `QwPdfViewEdit` opens a PDF buffer,
  reads/replaces draw pixels (opaque RGBA8 or Gray8+alpha), rotates draw
  instances/pages, runs Gray8 scan deskew detect/preview/apply, undoes/redoes
  and serializes the edited PDF.  Enabling it requires the linked PDF library
  built with EDIT+SCAN and the ImgProc/Vision packages.  Shared view exports
  gain 22 additive `qw_pdf_view_edit_*` symbols only when enabled; default
  headers, ABI 34 and exports are unchanged.  The Dart package adds the
  corresponding `ViewEditDocument`/`ViewEditNative` FFI consumer and an
  opt-in real-library test (`QUIREWISE_PDF_VIEW_DLL`).
- Additive consumers for the expanded-canvas scan and page-box reframe:
  `qw_pdf_view_edit_scan_preview_expanded()`,
  `qw_pdf_view_edit_scan_apply_expanded()` and
  `qw_pdf_view_edit_scan_reframe_expanded()` (with
  `QwPdfViewEditScanReframeInfo`) mirror the PDF Edit expanded/reframe APIs;
  `qw_pdf_view_edit_replace_draw_image8()` adds the image8 lossless/JPEG
  rewrite (explicit `allow_lossy`, `pdf/edit_lossy_not_allowed` on refusal);
  the Dart binding adds `scanPreviewExpanded`, `scanApplyExpanded`,
  `scanReframeExpanded`, `replaceDrawImage8` and the matching native struct
  layout (`ViewEditScanReframeInfoNative`, size 248).  The shared view with
  `QUIREWISE_PDF_SDK_BUILD_EDIT=ON` now exports 26 `qw_pdf_view_edit_*`
  symbols.  Default-off headers, ABI 34 and exports are unchanged.

- Additive capture-correction consumers for the PDF Edit scan geometry API
  (requires linked PDF `9bafc99` or newer):
  `qw_pdf_view_edit_scan_detect_quad()` (with
  `QwPdfViewEditScanQuadInfo`), `..._scan_preview_perspective()`,
  `..._scan_apply_perspective()`, `..._scan_preview_dewarp()`,
  `..._scan_apply_dewarp()`, `..._scan_preview_crop()` and
  `..._scan_apply_crop()`.  Perspective/dewarp apply only on Vision FOUND
  (`pdf/scan_quad_low_confidence`/`pdf/scan_quad_not_detected`/
  `pdf/scan_dewarp_low_confidence`/`pdf/scan_dewarp_not_detected` otherwise),
  crop enforces in-range rectangles (`pdf/scan_crop_out_of_range`), and
  ineligible multi-draw/vector/annotation pages keep `pdf/scan_not_eligible`
  with no mutation.  The Dart binding adds
  `scanDetectQuad`, `scanPreviewPerspective`, `scanApplyPerspective`,
  `scanPreviewDewarp`, `scanApplyDewarp`, `scanPreviewCrop`, `scanApplyCrop`
  (extension `ViewEditGeometry`), `ViewEditScanQuadInfo` and the
  `ViewEditScanQuadInfoNative` layout (size 272).  The shared view with
  `QUIREWISE_PDF_SDK_BUILD_EDIT=ON` now exports 33 `qw_pdf_view_edit_*`
  symbols.  Default-off headers, ABI 34 and exports are unchanged.

- Scan consumers accept 8-bit DeviceRGB scan pages (PDF d2cb14a): scanDetect reports the RGB
  draw, scanPreview/scanPreviewExpanded return interleaved RGB pixels of
  length width*height*3 and scanApply/scanApplyExpanded commit lossless
  image8 RGB replacements; unsupported-colour draws still fail with the PDF
  error codes.

## 0.66.0

- The optional Graphics path replays supported text and tiling patterns.
  It applies glyph hints in device space and applies the pattern base matrix
  once. Unsupported pages retain whole-page fallback.
- Document-bound image caches release their resources on the last document
  reference. New component APIs expose release notifications, document
  serials, scoped Type 3 glyph access and Graphics replay statistics.
- Source builds can opt into Unicode NFKC case folding and whitespace
  normalization while retaining source spans.
- MSVC builds enable C11 atomics. Component installation includes embedded
  dependencies and separate documentation directories.
- The standalone reader adds printing through Microsoft Print to PDF.
  Denied jobs and reduced-quality jobs above 150 dpi are rejected.
- The shared library retains ABI 3 and its 86 qwv entry points. Pair the
  v0.66.0 bindings with native-v0.2.8. Optional component features remain
  disabled in the prebuilt libraries.
- The pinned dependencies now use Apache-2.0. Keep NOTICES.txt with
  redistributed binaries for historical MIT and embedded font terms.

## 0.65.0

**Breaking change for C and Dart consumers of the shared library.** Upgrade both components together. The new library reports ABI 3. The Dart loader rejects ABI 2 before reading any structures.

## Upgrade

1. Pin the Dart package to the SDK tag in `pubspec.yaml` and run `dart pub get` with Dart 3.11 or later in the 3.x series.

   ```yaml
   dependencies:
     quirewise_pdf:
       git:
         url: https://github.com/Quirewise/quirewise-pdf-sdk.git
         ref: v0.65.0
         path: bindings/dart
   ```

2. Download the [matching native release](https://github.com/Quirewise/quirewise-pdf-sdk/releases/tag/native-v0.2.7). Select `quirewise.dll` for Windows x64 or `libquirewise.so` for Linux x64. Verify the library and accompanying `NOTICES.txt` against `SHA256SUMS`. Set `QUIREWISE_DLL` to the absolute library path.
3. Migrate to the synchronous `QuirewiseDocument` API and unified text snapshots. C clients should check `qwv_abi_version()` before using the new structures and ownership rules. See the [Dart migration guide](https://github.com/Quirewise/quirewise-pdf-sdk/blob/v0.65.0/bindings/dart/MIGRATION-0.65.md) and [C migration guide](https://github.com/Quirewise/quirewise-pdf-sdk/blob/v0.65.0/docs/MIGRATION-ABI-3.md).

To roll back, restore the previous client code, SDK `v0.64.0` and native release `native-v0.2.6` together.

## Rendering and licensing

The C components now expose per-thread glyph and image cache controls. The renderer can reuse repeated indirect image resources within a document. These component APIs are separate from the 86 exported qwv functions. The native downloads use the default rendering path.

The SDK uses Apache-2.0. Earlier MIT notices remain in place. The eleven pinned dependencies retain their MIT terms and the embedded Noto fonts use SIL OFL 1.1. Keep `NOTICES.txt` with redistributed libraries.

[Earlier releases](https://github.com/Quirewise/quirewise-pdf-sdk/blob/v0.64.0/CHANGELOG.md)
