# Quirewise standalone reader example

A minimal PDF reader built only on the `quirewise_pdf` Dart package (shared
library ABI 3). It does not depend on LumaLeaf or any other application code.
One run exercises the complete reader path against a real native library:

1. **open** – load the library, verify its ABI and SHA-256, open the PDF, read
   pages, security, metadata and outline;
2. **page turn** – navigate to the next page and back when the document has
   more than one page;
3. **zoom / rotate** – render the page at `--zoom` and apply a reader-side
   clockwise view rotation (`--rotate 0|90|180|270`);
4. **hit test** – click the first text cluster through the user → display →
   device mapping and check a blank point misses;
5. **reverse selection** – drag from the second cluster back to the first and
   verify the selection is reversed and cluster-aligned;
6. **copy** – copy the selected text and compare it with the source slice;
7. **search** – search the normalized text, map the match back to logical
   offsets and select it;
8. **highlight projection** – project selection quads from page user space
   onto the rendered bitmap, paint the highlight and hit marker, assert the
   changed pixels and save `page-<n>-annotated.png` (plus `page-<n>-plain.png`);
9. **cancel** – create an operation, pre-cancel it, confirm the render returns
   `cancelled` without harming the handle, then release it;
10. **reopen** – close and reopen the document and confirm text and geometry
    still match.

The run prints the real library path, SHA-256, ABI, version and every check,
and writes a UTF-8 `report.json` next to the images. The process exits non-zero
if any check fails.

## Run

The native library must be ABI 3: `quirewise.dll` for Windows x64 or
`libquirewise.so` for Linux x64. Pass `--lib` or set `QUIREWISE_DLL`.

```sh
cd examples/dart_reader
dart pub get
dart run bin/quirewise_reader.dart \
  --pdf ../../bindings/dart/test/fixtures/text/cjk-lines.pdf \
  --lib /path/to/quirewise.dll \
  --out reader-out \
  --zoom 2.0 \
  --rotate 0 \
  --query 国家图书馆 \
  --expect-sha256 <sha256-of-the-library>
```

Options:

| Option | Meaning |
|---|---|
| `--pdf <file>` | PDF to read (required; must contain text) |
| `--lib <path>` | Native library; defaults to `QUIREWISE_DLL` |
| `--out <dir>` | Output directory (default `./reader-out`) |
| `--page <index>` | Start page (0-based; default 0) |
| `--zoom <scale>` | Device pixels per display point (default 2.0) |
| `--rotate <deg>` | Reader view rotation: 0, 90, 180 or 270 |
| `--query <text>` | Search text; by default the first token of the normalized text |
| `--password <text>` | Password for an encrypted document |
| `--expect-sha256 <hex>` | Fail unless the loaded library matches this SHA-256 |
| `--json <path>` | Report path (default `<out>/report.json`) |

`stdout` is ASCII-only (library identity, steps, check counts, output paths);
the report and images carry the document text.

## Print one page on Windows

Run the separate print command from this example directory on Windows x64
with the local **Microsoft Print to PDF** queue enabled and `QUIREWISE_DLL`
set to the ABI 3 library. Choose a new output file on a local fixed drive.

```powershell
dart run bin/print_page.dart ../../bindings/dart/test/fixtures/text/cjk-lines.pdf printed.pdf 0 144
```

The two optional numbers select the zero-based page and the raster resolution
in dpi (defaults 0 and 144, range 1 to 600 dpi). For an encrypted input, set
`QUIREWISE_PRINT_PASSWORD` in the process environment. The reader obtains a
complete `PRINT` raster first, then submits that bitmap through Windows GDI
to the named local PDF driver. It never selects the system default printer.
The command reports the Windows job ID and output length after reopening
the one-page PDF. Existing files are preserved. Printing flattens the page
to pixels, so the printed PDF has no selectable text or interactive forms.

The page is centered on the default paper. Oversized pages shrink to fit
only for unrestricted sessions that allow print scaling. With reduced
permission or `/PrintScaling /None`, a page too large for the printable area
is rejected. Denied or unknown permissions and reduced-quality requests
above 150 dpi fail before any job is submitted.

To exercise the actual queue, run `dart test tool/windows_print_test.dart`.
This explicit test prints two temporary files. It reopens the results and
checks color placement, page orientation and the 150 dpi boundary. The
standard cross-platform suite checks rejection paths without a printer.

## Test

The suite uses the real shared library and real fixtures, and fails rather
than skips when configuration is missing:

```sh
export QUIREWISE_DLL=/path/to/quirewise.dll          # or libquirewise.so
export QUIREWISE_ABI2_LIBRARY=/path/to/old/abi2.so   # a real ABI 2 library
export QUIREWISE_EXPECT_SHA256=<hex>                 # optional identity check
dart pub get --offline
dart test
```

`test/reader_test.dart` runs the sequence at 0° and 90°, checks the annotated
PNG bytes and hash, checks ABI 2 / missing PDF / missing library failure modes
and exercises the CLI entry point.

## Integration notes

- The binding is synchronous FFI. Keep a document per isolate and move long
  renders to a helper isolate when a UI must stay responsive; operation ids are
  process-global, so cancellation can be requested from another isolate.
- A document reports print permission separately from rendering. `VIEW` is
  allowed on a user-unlocked document whose print permission is denied, while
  `PRINT` requests fail closed. On a `reducedQuality` document the binding caps
  every `PRINT` raster request at 150 dpi (`scale <= PrintPolicy.reducedQualityMaxScale`,
  `dpi = scale * 72`) and throws `QuirewiseReducedQualityPrintException` above
  that; 150 dpi itself is accepted and the owner/allowed sessions are not
  capped. The reader command renders `VIEW` pages. The print command uses
  `PRINT` exclusively and propagates the binding's refusal.
- Host system fonts are never read with the default policy. Pass an explicit
  `FontPolicy` when the reader wants user or system font directories, and do
  not copy host font files into logs or packages.
