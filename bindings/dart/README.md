# Quirewise PDF for Dart

English · [简体中文](README.zh-CN.md)

Open PDF files, inspect pages, read outlines and text, and render RGBA images with Dart 3.11 or later. Flutter is optional. Use one document per isolate and close it when finished.

Download `quirewise.dll` (Windows x64) or `libquirewise.so` (Linux x64) from the [matching native release](https://github.com/Quirewise/quirewise-pdf-sdk/releases/tag/native-v0.2.5). Verify `SHA256SUMS`, then place the library next to your executable or set `QUIREWISE_DLL` to its absolute path. Pin both dependencies to the same `native-v` tag. The Dart package version follows the SDK interface, while native tags identify tested binary builds.

This package is **0.64.0** and targets SDK 0.64.0. `native-v0.2.5` is the latest *published* native tag (SDK 0.63.0); a matching 0.64.0 native release tag is created when the candidate is published. Against an older native build the bindings still load and fall back by capability probing (see [Raster diagnostics](#raster-diagnostics) and [Cancellation](#cancellation)), but the new security, metadata, geometry, page-label, viewer-preference and content queries stay `unknown`/`null`, and region, purpose and cancellation requests raise `unsupported`. Version 0.64.0 contains source-breaking Dart changes; see [MIGRATION-0.64.md](MIGRATION-0.64.md) before upgrading.

```yaml
dependencies:
  quirewise_pdf:
    git:
      url: https://github.com/Quirewise/quirewise-pdf-sdk.git
      ref: native-v0.2.5
      path: bindings/dart
```

```dart
import 'package:quirewise_pdf/quirewise_pdf.dart';

Future<int> pageCount(String path) async {
  final pdf = QuirewiseDocumentSource();
  try {
    return (await pdf.open(path)).pageCount;
  } finally {
    await pdf.close();
  }
}
```

`DocumentInfo.security` reports independent encryption facts and the effective
print permission of the current session:

```dart
final info = await pdf.open(path, password: password);
switch (info.security.printPermission) {
  case DocumentPrintPermission.allowed:
    // Print normally.
    break;
  case DocumentPrintPermission.reducedQuality:
    // Print only through a low-quality path (at most 150 dpi) that cannot
    // export the original document or a full-resolution raster.  Refuse to
    // print if the consumer cannot enforce that limit.
    break;
  case DocumentPrintPermission.denied:
  case DocumentPrintPermission.unknown:
    // Do not print.  Unknown is not allowed.
    break;
}
```

`info.encrypted` is `true` for an encrypted document even after it is unlocked,
`false` for an unencrypted one, and `null` when an older native library lacks
the security query.  The same fallback keeps `printPermission` and `session`
unknown; it never turns them into "allowed".  `/PrintScaling` is a viewer
preference and is not part of the permission.

`DocumentInfo.metadata` carries the `/Info` snapshot decoded when the document
was opened: `title`, `author`, `subject`, `keywords`, `creator`, `producer`,
`created` and `modified` (raw PDF date strings such as
`D:20261215153000+08'00'`, so time-zone suffixes are preserved). Each field is a
`MetadataField` whose `state` distinguishes `absent` (missing key, `null`
value), `empty` (present, `''`), `present` (non-empty UTF-8), `invalid` (wrong
PDF type, embedded NUL, invalid UTF-8 or over the 64 KiB field limit) and
`unavailable` (encrypted and locked). `info.title` and `info.author` keep the
simple nullable-string shape: `null` for missing/unreadable, `''` for empty.

```dart
final info = await pdf.open(path);
final title = info.metadata.title;
if (title.state == MetadataState.present) {
  print(title.value); // UTF-8 Dart string, still readable after close()
}
if (info.metadata.infoState == MetadataInfoState.unavailable) {
  // Encrypted and locked: reopen with a password to read metadata.
}
```

The metadata is decoded from the same in-memory snapshot that `open()` already
holds, so replacing or deleting the file afterwards does not change it. The
strings are Dart copies; they are not tied to the native handle lifetime. With
an older ABI 2 library that lacks `qwv_metadata_info`, every field stays
`unknown` and `title`/`author` stay `null`.

## Page geometry, page labels and viewer preferences

`PageInfo` keeps the raw boxes (`mediaBox`, `cropBox`) in PDF user space
(unrotated, before `/UserUnit`) separate from the display size (`width`,
`height`: rotated CropBox × `/UserUnit`, applied exactly once) and reports the
normalised clockwise `rotation`. `label` is the logical page label; it is
separate from the real 0-based `index`. `userRectToDisplay()` and
`displayRectToUser()` apply rotation and `/UserUnit` exactly once.

```dart
final page = await pdf.pageInfo(0);
print('${page.index}: ${page.label} ${page.width}x${page.height}pt '
    'rotate=${page.rotation}');
print('raw crop=${page.cropBox} userUnit=${page.userUnit}');

final labels = await pdf.pageLabels(); // null on pre-U08 libraries
print(labels?.labelFor(2)); // logical label; decimal default when /PageLabels is absent
final prefs = await pdf.viewerPreferences(); // null on pre-U08 libraries
print(prefs?.printScalingNone); // /PrintScaling /None only; not a print permission
```

Older ABI 2 libraries do not export `qwv_page_info_ex`, `qwv_view_preferences`
or `qwv_page_labels`. `PageInfo` then keeps `width`/`height`/`rotation` from the
historical `qwv_page_info`, while the raw boxes, `/UserUnit`, label, viewer
preferences and page labels are null (unknown), never guessed defaults.
Geometry, label and preference queries throw `EngineErrorCode.locked` while the
document is locked. `ViewerPreferences.printScalingNone` is a viewer
preference; the effective print permission is
`DocumentInfo.security.printPermission`, and the two are independent.

Page content flags are tri-state and opt-in: `pageInfo(page)` is the geometry
fast path and leaves `hasText`, `hasTransparency`, `hasVisibleText` and
`hasSearchableText` as `null` (unknown) without extracting text or rendering;
`pageInfo(page, detectContent: true)` calls `qwv_page_content_flags` and fills
them. `contentUnknownReason` carries the reason bits (`pageContentUnknown*`
constants; `pageContentUnknownUnavailable = 1 << 31` on old libraries or call
failure). `null` means unknown and must never be treated as `false`/`true`.

## Build and verify

From the SDK root on Linux, use Git, CMake 3.21+, Ninja, a C compiler, Python 3.10+ and Dart. The build uses the checked-out SDK and [pinned dependencies](../../native/sources.lock.json). For Windows use clang-cl in an x64 MSVC environment and substitute `dist/quirewise.dll` as shown in [CI](../../.github/workflows/native.yml).

```sh
python native/tools/clone_quirewise.py
python native/tools/build_native.py
python native/tools/verify_native.py dist/libquirewise.so --fixture build/smoke.pdf
python native/tools/verify_security.py dist/libquirewise.so

python native/tools/verify_metadata.py dist/libquirewise.so
python native/tools/verify_page_geometry.py dist/libquirewise.so
export QUIREWISE_DLL="$PWD/dist/libquirewise.so"
export QUIREWISE_TEST_PDF="$PWD/build/smoke.pdf"
cd bindings/dart
dart pub get
dart analyze
dart test
dart run example/migration_064.dart "$QUIREWISE_TEST_PDF"
```

`example/migration_064.dart` is the runnable 0.63 → 0.64 migration check (nullable
content flags, `DocumentInfo(security:)`, a custom `DocumentSource`, region
requests, explicit print and cancellation, and the legacy-library fallback).

## Raster diagnostics

`Raster` carries `opsSkipped`, `truncated`, and `RasterDiagnostics`
(`completeness`, `gaps`, `coverage`, `missingAppearances`, `missingWidgets`,
`needsAppearances`). With the unified `qwv_raster_page_ex` entry, one
`rasterize()` call applies the display-space region (`x`/`y`/`width`/`height`,
top-left origin, display points), the output `purpose` (`RasterPurpose.legacy`
= historical painting, `view`/`print` = purpose-aware annotations and optional
content), the pixel budget (`maxPixels`) and truncation (`allowTruncated`), and
returns the U02 skip/truncation diagnostics plus the U03 missing-appearance
fields. Output-box priority is `outWidth`/`outHeight` (both > 0: fit inside the
box; one side: that side) and `scale` only when neither is given. Missing
appearances, `needsAppearances`, or truncation make the result `incomplete`
(or at least `unknown` when only `/NeedAppearances` is reported); `opsSkipped
== 0` alone never proves completeness.

Older libraries: a whole-page request falls back to `qwv_raster_page_report`
(which supports `allowTruncated`) or the legacy `qwv_raster_page`; clean
results are `unknown`, and `allowTruncated: true` raises
`EngineException(EngineErrorCode.unsupported)` on a library with neither.
Region, non-legacy purpose, and cancellation never degrade to a legacy render.
On a U07-only library (cancel symbols, no unified `ex`), whole-page
cancellation falls back to `qwv_raster_page_cancellable`; that ABI 2 entry has
no `truncated` output, so `allowTruncated: true` with an operation raises
`unsupported` instead of reporting `truncated=false`.

See [RASTER_DIAGNOSTICS.md](RASTER_DIAGNOSTICS.md) for stage coverage, the
error mapping table, and the compatibility contract.

## Cancellation

Long renders can be cancelled cooperatively from the same or another isolate.
An operation is single-use: create it with `RasterOperation.begin()`, pass it
to `rasterize(..., operation: op)`, cancel by id, then release it. The cancel
request is accepted while the operation is queued (the call returns
`EngineErrorCode.canceled` before page work or pixel allocation) or while it is
running (the native interpreter/rasteriser observes it at the next checkpoint).
Cancelling after the call returned is reported as `RasterCancelResult.tooLate`;
a completed result is never discarded. The document handle stays usable after
a cancelled call, but must not be closed while a call is still executing.

```dart
final op = RasterOperation.begin();
try {
  final future = source.rasterize(
    RasterRequest(page: 0, scale: 2, outWidth: 1200, outHeight: 1600),
    operation: op,
  );
  // From another isolate (or a UI callback that can reach one):
  //   Isolate.run(() => cancelRasterOperation(op.id));
  final raster = await future;
} on EngineException catch (e) {
  if (e.code == EngineErrorCode.canceled) {
    // No partial pixels were returned; the handle is still open.
  }
} finally {
  op.release();
}
```

`RasterOperation.cancelById`, `rasterOperationState` and
`releaseRasterOperation` only need the integer operation id, so they can be
called from any isolate. When the loaded native library predates the
`qwv_operation_*` symbols, `RasterOperation.begin()` throws
`EngineErrorCode.unsupported`; it never silently falls back to a
non-cancellable render. Plain `rasterize(request)` without an operation keeps
the legacy behaviour.

On a U07-only library (cancel symbols but no unified `qwv_raster_page_ex`), a
whole-page legacy cancellation falls back to `qwv_raster_page_cancellable`;
that entry has no `truncated` output, so `allowTruncated: true` together with
an `operation` raises `unsupported` instead of reporting `truncated=false`.
Region and non-legacy purpose requests still raise `unsupported`. See
[RASTER_DIAGNOSTICS.md](RASTER_DIAGNOSTICS.md) for the fallback and
`allowTruncated` mutual-exclusion contract.

On the unified library cancellation is carried by
`QwvRasterRequest.operation_id`; a pre-cancelled operation returns `-12` before
page, lock or budget work. Preflight failures raised before the native call
(locked document, invalid region/scale/budget arguments, unusable operation
state) do not submit the operation: a freshly allocated operation stays
`queued`, so release it after such a failure. Once submitted, cancellation or
failure is recorded by the native operation table as `cancelled`/`-12` or
`failed`/status.
