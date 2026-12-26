# Changelog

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
