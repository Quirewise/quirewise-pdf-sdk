# Quirewise PDF SDK

Open a PDF, inspect page geometry, search text and render RGBA pixels from C or Dart.
The SDK includes View, Render and Raster. It uses the separately versioned
[PDF library](https://github.com/Quirewise/quirewise-pdf) for parsing.

**Upgrading?** Upgrade the Dart package and the shared library together.
Version 0.67.0 keeps **qwv ABI 3** and the default 86-symbol surface. ABI 2
binaries are rejected before the binding reads any structures. See the
[0.67.0 upgrade guide](docs/UPGRADE-0.67.0.md), the
[Dart migration guide](bindings/dart/MIGRATION-0.65.md) for the 0.64 to 0.65
ABI 3 change, and the [C migration guide](docs/MIGRATION-ABI-3.md).

Version 0.67.0 adds an optional edit/scan consumer in source builds with
`QUIREWISE_PDF_SDK_BUILD_EDIT=ON`. The prebuilt native releases keep this
optional surface disabled; they expose the same ABI 3 library interface as
0.66.0.

## Install for Dart

Use Dart 3.11 or newer within the 3.x series. Add this dependency to `pubspec.yaml`
and run `dart pub get`:

```yaml
dependencies:
  quirewise_pdf:
    git:
      url: https://github.com/Quirewise/quirewise-pdf-sdk.git
      ref: v0.67.0
      path: bindings/dart
```

Download [the matching native release](https://github.com/Quirewise/quirewise-pdf-sdk/releases/tag/native-v0.2.9).
Choose `quirewise.dll` for Windows x64 or `libquirewise.so` for Linux x64.
Download `NOTICES.txt` and `SHA256SUMS` as well. Verify your files against
the checksums and keep the notices with the library when redistributing it.
Set `QUIREWISE_DLL` to the absolute path of the library or place the library
next to your executable.

```dart
import 'package:quirewise_pdf/quirewise_pdf.dart';

void main(List<String> args) {
  final document = QuirewiseDocument.open(args.single);
  try {
    final page = document.pageGeometry(0);
    print('${page.width} x ${page.height} pt');
  } finally {
    document.close();
  }
}
```

Save as `bin/page.dart` and run `dart run bin/page.dart paper.pdf` with a
readable PDF containing at least one page. See the [binding reference](bindings/dart/README.md),
[Chinese guide](bindings/dart/README.zh-CN.md) and [standalone example](examples/dart_reader/README.md).

## Build the native library

Use Git, Python 3.12, CMake 3.21 or newer, Ninja and a C11 compiler. Windows
builds use clang-cl from a Visual Studio developer shell. Start in a fresh
checkout of this SDK tag. The first command materializes the
[locked dependencies](native/sources.lock.json) into `.native/src`.

```sh
python native/tools/clone_quirewise.py
python native/tools/build_native.py
python native/tools/verify_abi.py dist/libquirewise.so
python native/tools/verify_native.py dist/libquirewise.so
python native/tools/release_notices.py dist/libquirewise.so
```

On Windows, replace `dist/libquirewise.so` with `dist/quirewise.dll`.
The [public header](native/include/quirewise/qwv.h) and
[ABI reference](docs/ABI-3.md) cover version checks, ownership and cancellation.

## Use the C components

The CMake component packages and the single qwv shared library expose different
interfaces. For a source build with the pinned dependencies, run the clone
command above, then run these commands from the SDK root in Bash:

```bash
args=()
for dep in types core charset crypto deflate png jpeg jp2 jbig2 ccitt pdf; do
  args+=("-DQUIREWISE_${dep^^}_SOURCE_DIR=$PWD/.native/src/quirewise-$dep")
done
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON "${args[@]}"
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/install"
```

| CMake target | Responsibilities |
| --- | --- |
| `Quirewise::PdfView` | Document handles, geometry, metadata, text layout and operation cancellation |
| `Quirewise::PdfRender` | Versioned display lists, including paint, image, text and annotation commands |
| `Quirewise::PdfRaster` | Page, region, band and thumbnail rendering, image and glyph cache controls |

For installed consumers, set `CMAKE_PREFIX_PATH` to the installation prefix
and use `find_package(QuirewisePdfRaster CONFIG REQUIRED)`. Link your target
against `Quirewise::PdfRaster`.

The prebuilt qwv libraries use the same PDF rendering path as the default
source build with the pinned dependencies.

## Optional source builds

The default build keeps the existing rendering and search behavior. To use
the standalone components, run the following from the SDK root in Bash.
The second lock supplies the optional libraries. Both commands use the same
source directory.

```bash
python native/tools/clone_quirewise.py
python native/tools/clone_quirewise.py --lock native/components.lock.json
bash native/tools/check_components.sh .native/src build-components
```

This builds, tests and installs a separate component prefix. It enables
Graphics replay, including supported glyph runs and tiling patterns, and
Unicode normalization in search. See the [ABI notes](docs/ABI-3.md) for
the search semantics and [pattern support](docs/TILING-PATTERNS.md) for
the replay limits. Use the [reader example](examples/dart_reader/README.md)
to print through the Windows PDF queue with document permissions enforced.

## Licensing

The SDK is licensed under [Apache-2.0](LICENSE). See [NOTICE](NOTICE) and
[earlier MIT terms](LICENSES/MIT.txt). The eleven dependency revisions pinned
for this release use Apache-2.0 and retain earlier MIT notices. The two embedded Noto fonts use the SIL Open
Font License 1.1. The shared library includes no PDF/A writer color profile.

[Changes in 0.67.0](CHANGELOG.md) · [Additional C build notes in Chinese](README.zh-CN.md)
