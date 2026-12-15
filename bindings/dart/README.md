# Quirewise PDF for Dart

English · [简体中文](README.zh-CN.md)

Open PDF files, inspect pages, read outlines and text, and render RGBA images with Dart 3.11 or later. Flutter is optional. Use one document per isolate and close it when finished.

Download `quirewise.dll` (Windows x64) or `libquirewise.so` (Linux x64) from the [matching native release](https://github.com/Quirewise/quirewise-pdf-sdk/releases/tag/native-v0.2.5). Verify `SHA256SUMS`, then place the library next to your executable or set `QUIREWISE_DLL` to its absolute path. Pin both dependencies to the same `native-v` tag. The Dart package version follows the SDK interface, while native tags identify tested binary builds.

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

## Build and verify

From the SDK root on Linux, use Git, CMake 3.21+, Ninja, a C compiler, Python 3.10+ and Dart. The build uses the checked-out SDK and [pinned dependencies](../../native/sources.lock.json). For Windows use clang-cl in an x64 MSVC environment and substitute `dist/quirewise.dll` as shown in [CI](../../.github/workflows/native.yml).

```sh
python native/tools/clone_quirewise.py
python native/tools/build_native.py
python native/tools/verify_native.py dist/libquirewise.so --fixture build/smoke.pdf
python native/tools/verify_security.py dist/libquirewise.so
export QUIREWISE_DLL="$PWD/dist/libquirewise.so"
export QUIREWISE_TEST_PDF="$PWD/build/smoke.pdf"
cd bindings/dart
dart pub get
dart analyze
dart test
```

## Raster diagnostics

`Raster` carries `opsSkipped`, `truncated`, and `RasterDiagnostics`
(`completeness`, `gaps`, `coverage`). `RasterRequest.maxPixels` sets an explicit
pixel budget and `RasterRequest.allowTruncated` opts into a clipped image. Older
libraries without `qwv_raster_page_report` still render normal pages; clean
results are reported as `unknown`, and `allowTruncated: true` raises
`EngineException(EngineErrorCode.unsupported)`.

See [RASTER_DIAGNOSTICS.md](RASTER_DIAGNOSTICS.md) for stage coverage, the
error mapping table, and the compatibility contract.
