# Quirewise shared-library ABI 3 (`qwv`)

This document is the reference for the dynamic library built from
`native/CMakeLists.txt` and exported by `raster/bindings/quirewise_view_shim.c`
and `raster/bindings/qwv_text.c`. The installed public header is
`native/include/quirewise/qwv.h`; it is the single source of truth for names,
types and constants. `docs/MIGRATION-ABI-3.md` describes migration from ABI 2.

The library is a thin wrapper over the static Quirewise PDF components. Only
the `qwv_*` symbols listed on the exported surface are public; everything else
is hidden by the Windows `.def` file and the Linux version script.

## 1. Version gate and layout gate

ABI 3 makes the version check independent of every structure:

1. Load the DLL/SO and call `qwv_abi_version()` before resolving or filling any
   structure. It returns `QWV_ABI_VERSION` (3).
2. If the returned value is not 3 (for example an ABI 2 library returns 2),
   reject the library explicitly. Do not probe optional symbols and do not fall
   back to an older call path.
3. `qwv_abi_check(QWV_ABI_VERSION)` is an additional scalar-only check. It must
   not be called against an ABI 2 library; step 1 comes first.
4. `qwv_version_string()` returns the library version (`0.65.0` for this
   release). `qwv_status_name()` maps a status code to a stable lower-case
   token.

Structures in ABI 3 fall into three groups:

- **Full gate (17 structures)**: `QwvFontOptions`, `QwvOpenOptions`,
  `QwvSecurityInfo`, `QwvMetadataInfo`, `QwvPageInfo`, `QwvViewPreferences`,
  `QwvPageContentFlags`, `QwvPageAnalysis`, `QwvTextInfo`, `QwvTextLine`,
  `QwvTextCluster`, `QwvImageInfo`, `QwvTextSearchResult`, `QwvTextHit`,
  `QwvTextMapping`, `QwvRasterRequest`, `QwvRasterReport`. Each starts with:

```c
size_t   struct_size;  /* exact sizeof(QwvPageInfo) for example */
uint32_t abi_version;  /* QWV_ABI_VERSION (3) */
uint32_t reserved;     /* must be 0 */
```

- **Reserved-only (2 structures)**: `QwvFontDiagnostic` and `QwvDiagnostic` are
  new in ABI 3 and carry only a `reserved` field (no `struct_size` or
  `abi_version`). Callers zero-initialise them and leave `reserved` at 0.
- **No gate (4 structures)**: `QwvRect` and `QwvQuad` are new plain value
  types; `QwvPageLabelRange` and `QwvOutlineEntry` are plain array elements
  whose layout is unchanged from ABI 2. The array-returning functions and
  their free functions remain.

The library validates `struct_size`, `abi_version` and `reserved` before
reading or writing any other field:

- wrong size: `QWV_STATUS_ERR_STRUCT_SIZE` (-16);
- wrong version: `QWV_STATUS_ERR_ABI_MISMATCH` (-15);
- non-zero reserved: `QWV_STATUS_ERR_INVALID_ARGUMENT` (-1).

Validation failures allocate nothing and leave output payloads untouched (the
gate fields of an output are preserved when the caller supplied a valid gate).
`struct_size` is exact in ABI 3; appending a field requires a new ABI. An old
ABI 2 structure handed to a new entry is rejected before its payload is read.

The six structures whose ABI 2 layout changed (`QwvSecurityInfo`,
`QwvMetadataInfo`, `QwvViewPreferences`, `QwvPageContentFlags`,
`QwvRasterRequest`, `QwvRasterReport`) all carry the full gate, so an ABI 2
caller is rejected before the payload is read. No gated structure relies on
partial-size tolerance.

## 2. Status, error and capability semantics

| Value | Name | Meaning |
|---:|---|---|
| 0 | `ok` | success |
| -1 | `invalid_argument` | null/out-of-range/unknown flag, including a rejected point selection |
| -2 | `out_of_memory` | allocation failed |
| -3 | `io` | file/path I/O failure |
| -4 | `format` | malformed input |
| -5 | `unsupported` | unsupported operation (point selection on blank space) |
| -6 | `decode` | image/stream decode failure |
| -8 | `empty` | empty input |
| -9 | `external_decoder_required` | external decoder required |
| -11 | `resource_limit` | pixel/memory budget or truncation refused |
| -12 | `cancelled` | cooperative cancellation observed |
| -13 | `security` | locked document, denied permission, or wrong password |
| -14 | `internal` | internal invariant failure |
| -15 | `abi_mismatch` | structure/request ABI version mismatch |
| -16 | `struct_size` | structure/request size mismatch |

Stable qwv-level tokens: `qwv/abi_mismatch`, `qwv/struct_size`,
`qwv/invalid_argument`, `qwv/out_of_memory`, `qwv/unsupported`,
`qwv/cancelled`, `qwv/security`. Lower layers expose stable tokens such as
`pdf/font/*`, `pdf/select/*`, `pdf/view/*` and `pdf/layout_extract/*`; those
spellings are preserved where diagnostics return them.

`qwv_capabilities()` returns one mask for the whole library:

| Bit | Capability |
|---:|---|
| 0 | raster VIEW |
| 1 | raster PRINT |
| 2 | raster region |
| 3 | raster truncation request |
| 4 | cancellation while running |
| 5 | pre-start cancellation |
| 6 | idempotent cancellation |
| 7 | operation state query |
| 8 | document-level font policy |
| 9 | font diagnostics |
| 10 | text snapshot |
| 11 | text interaction |
| 12 | reading order |
| 13 | page analysis |

The ABI 2 capability symbols (`qwv_raster_purpose_mask`,
`qwv_cancel_capabilities`, `qwv_raster_diagnostic_coverage`) are gone; the
raster report still carries its `coverage` mask.

## 3. Public structures (x64)

`sizeof`/`_Alignof` and every field offset are asserted by
`native/tests/qwv_layout_exact.h`, generated from `qwv.h`, and by static
assertions in the wrapper.

| Structure | sizeof | align |
|---|---:|---:|
| `QwvRect` | 32 | 8 |
| `QwvQuad` | 64 | 8 |
| `QwvFontOptions` | 56 | 8 |
| `QwvOpenOptions` | 40 | 8 |
| `QwvSecurityInfo` | 32 | 8 |
| `QwvMetadataInfo` | 120 | 8 |
| `QwvPageInfo` | 120 | 8 |
| `QwvViewPreferences` | 48 | 8 |
| `QwvPageLabelRange` | 24 | 8 |
| `QwvPageContentFlags` | 40 | 8 |
| `QwvOutlineEntry` | 48 | 8 |
| `QwvPageAnalysis` | 192 | 8 |
| `QwvTextInfo` | 192 | 8 |
| `QwvTextLine` | 232 | 8 |
| `QwvTextCluster` | 192 | 8 |
| `QwvImageInfo` | 272 | 8 |
| `QwvDiagnostic` | 32 | 8 |
| `QwvFontDiagnostic` | 40 | 8 |
| `QwvTextSearchResult` | 40 | 8 |
| `QwvTextHit` | 48 | 8 |
| `QwvTextMapping` | 136 | 8 |
| `QwvRasterRequest` | 88 | 8 |
| `QwvRasterReport` | 96 | 8 |

`QwvRect` is four doubles; `QwvQuad` is `double x[4]` followed by
`double y[4]` in corner order origin, origin+advance, origin+advance+up,
origin+up. `QwvPageInfo` uses `media_*`/`crop_*` for raw boxes, `width`,
`height` for display points, and `user_unit` for `/UserUnit`.
`QwvTextMapping` stores the crop box, rotation, user unit, display extents,
optional viewport, scale, mirrors and device extents.

## 4. Ownership and lifetime

| Data | Created by | Released by | Lifetime |
|---|---|---|---|
| document `void *doc` | `qwv_open_document` | `qwv_close` | borrowed by all calls; one handle per thread |
| font option query pointers | `qwv_font_options` | none | borrowed until next set/refresh/close |
| font diagnostics | `qwv_font_diagnostics` | `qwv_font_diagnostics_free` | independent of the handle |
| metadata strings | `qwv_metadata_info` | `qwv_metadata_free` | independent of the handle |
| page labels / outline | `qwv_page_labels` / `qwv_outline` | `*_free` | independent of the handle |
| text snapshot | `qwv_text_snapshot_open` | `qwv_text_snapshot_close` | all borrowed rows, clusters, text, diagnostics and image metadata expire with it |
| selection | `qwv_text_select_*` | `qwv_text_selection_close` | self-contained copy; safe after snapshot close |
| mapping / hit / analysis | value outputs | none | caller-owned values |
| raster pixels | `qwv_raster` | `qwv_raster_free` | report owns the buffer; safe after handle close |
| operation id | `qwv_operation_open` | `qwv_operation_release` | process-wide, single use |

`qwv_close`, `qwv_metadata_free`, `qwv_raster_free`, `qwv_text_snapshot_close`,
`qwv_text_selection_close`, `qwv_font_diagnostics_free`, `qwv_outline_free`,
`qwv_page_labels_free` and the operation release path accept NULL safely. A
handle must not be closed while a call using it is running; cancellation never
closes or invalidates the handle.

## 5. Strings and offsets

- All strings are UTF-8 without a BOM, except the path types where the
  filesystem layer accepts UTF-8 paths (`qwv_open_document`). Lengths exclude
  the terminating NUL.
- Text interaction offsets are UTF-16 code units; byte offsets are UTF-8
  bytes. Conversions never split a surrogate pair: an interior offset maps to
  the start of its scalar. Cluster ranges are half-open `[start, end)` and may
  be empty for glyphless or unmapped clusters.
- `qwv_text_source_text` is the logical page text: lines in reading order,
  clusters in logical order inside a line, U+000A between lines. The default
  snapshot uses visual lines (paint order); `QWV_TEXT_SNAPSHOT_READING_ORDER`
  switches to the reading-order line view.
- `qwv_text_normalized_text` applies the search normalization: compatibility
  ligature expansion; optional Latin/Greek/Cyrillic marks, Hebrew points,
  Arabic harakat and variation selectors dropped; zero-width characters
  removed; simple case folding; whitespace runs collapsed to one space and
  trimmed; line-final hyphen plus line break joined without a space.
  With the optional `QUIREWISE_PDF_SDK_USE_UNICODE=ON` build, the same
  normalized-text and query APIs instead use the standalone
  `Quirewise::Unicode` package for per-scalar Unicode NFKC case folding and
  Unicode `White_Space` classification. Compatibility ligatures, sharp-s,
  fullwidth and other compatibility forms and the full Unicode case-folding
  pairs then match; default-ignorable characters are removed. Legacy optional
  diacritic folding is retained (combining marks in the historical ignorable
  blocks are dropped, and a Latin-1 precomposed letter whose canonical
  decomposition is a starter plus those marks folds to that starter).
  Normalized spans stay attached to their source atoms, including multi-unit
  expansions. The option is OFF by default, adds no public symbols or ABI
  change, and adds `find_dependency(QuirewiseUnicode CONFIG)` to an installed
  `QuirewisePdfViewConfig.cmake` when enabled. The default OFF search form
  and its published behavior above remain unchanged.
- A real blank is U+0020; an unmapped or glyphless cluster contributes no
  invented scalar. `ActualText` is emitted once. Geometry-only formula lines
  do not contribute characters or line breaks.
- Text source bytes are valid for the snapshot lifetime; selection text is a
  malloc-owned copy owned by the selection.

## 6. Document, security and metadata

`qwv_open_document` accepts UTF-8 paths and `QwvOpenOptions`:
`password` (UTF-8, optional), `repair_level` 0..3, zero flags, and optional
`fonts`. An encrypted document opens successfully in the locked state; unlock
with `qwv_unlock`. A wrong password sets `wrong_password`, and the owner
password grants every permission. `qwv_security_info` reports encryption
(UNKNOWN/NONE/ENCRYPTED), lock state, effective print permission
(UNKNOWN/ALLOWED/REDUCED_QUALITY/DENIED) and session (UNKNOWN/NONE/USER/OWNER)
using the permissions of the current session. UNKNOWN print permission must not
be treated as ALLOWED.

`qwv_metadata_info` reports the `/Info` state and each field state; strings are
malloc-owned copies independent of the handle. A malformed or absent `/Info`
does not prevent page or text reads. `qwv_page_geometry` reports the raw media
and crop boxes (unrotated user space, before `/UserUnit`), the normalized
clockwise rotation (0/90/180/270), display width/height (rotated effective
CropBox times `/UserUnit` exactly once) and `user_unit`. `qwv_view_preferences`
and `qwv_page_content_flags` are independent of print permission; content
flags are tri-state (-1 unknown, 0 absent, 1 present).

`qwv_page_analysis` is opt-in classification over hidden text, scan/OCR,
duplicate layers, geometry visibility, structure and real images. It never
changes page geometry or content flags and never rasterizes. Hidden text that
is not OCR is counted separately from OCR text; visible, hidden, OCR, unknown,
searchable and total byte counts are reported. A page with an unreadable
content stream may still succeed as `UNRECOGNIZED` with LOW confidence.

## 7. Font policy and diagnostics

Font policy is document-level. Options are copied into the handle; handles are
independent. Changing the policy or calling `qwv_refresh_fonts` invalidates
that handle's cached font selection and diagnostics only.

- `QWV_FONT_ALLOW_USER_DIRS`: probe configured `user_dirs` in order.
- `QWV_FONT_ALLOW_SYSTEM`: probe `system_dirs`, or platform default directories
  when `system_dirs` is NULL/0. Host system fonts are read-only and never
  copied into a package, log or output.
- `QWV_FONT_DETERMINISTIC`: ignore user and system directories; use embedded
  document programs and built-in assets only.
- Default: `QWV_FONT_DEFAULT` (allow user directories, none configured, system
  off), which behaves offline and deterministically.

Resolution order: valid embedded program, configured user directories, enabled
system directories, built-in assets. `qwv_font_diagnostics` resolves the page
layout and all glyphs under the active policy and returns source and selection
events: standard-14 identification, deterministic/system-disabled notices,
directory misses/corrupt fonts, name conflicts, mapped source (embedded, user,
system, built-in, symbol), substitution/fallback flags, whitespace versus
missing glyphs, unmapped codes, and opaque embedded programs. Items and strings
are malloc-owned and released with `qwv_font_diagnostics_free`.

## 8. Text snapshot, reading order and interaction

`qwv_text_snapshot_open` accepts 0 or a combination of:

- `QWV_TEXT_SNAPSHOT_READING_ORDER`: reading-order line view and interaction
  model. Effective structure trees are verified; otherwise the geometry-based
  inference handles multi-column pages, vertical columns (right to left), RTL,
  tables, formulas, spanning elements, headers/footers/footnotes and ambiguous
  columns. Ambiguity and conflicts remain visible as flags; no text is
  invented. Default 0 keeps visual lines and paint order.
- `QWV_TEXT_SNAPSHOT_SKIP_GLYPH_IMAGES`: accepted for uniformity. Synthetic
  glyph images are never produced; real source images are metadata only.

`QwvTextInfo` carries line/cluster/char/glyph/source counts, visibility and
mapping counts, real image counts, diagnostic count, snapshot flags, refinement
(complex vs base fallback), reading-order mode and flags. `qwv_text_line` returns
the line text, bbox, ink bbox, origin, direction, counts and paint range.
`qwv_text_cluster` returns cluster/line identity, visibility, writing mode,
direction, flags (glyphless, unmapped, Type 3, semantic-only), glyph/source
counts, UTF-16 and byte ranges, origin, baseline, advance and selection quad.
`qwv_text_source_*` and `qwv_text_normalized_*` convert between UTF-8 bytes and
UTF-16 units, and map normalized units/ranges to logical ranges. `qwv_text_search`
searches the normalized text; an empty query produces `found == 0` with success.

Hit testing uses page user space (y up). A hit selects the cluster whose
selection quad contains the point; blank space returns `kind == NONE` with
`cluster` and `line` set to `UINT32_MAX`. The caret is at the cluster start for
the leading half and at the end for the trailing half; RTL mirrors the halves.
Selection expands logical or normalized ranges to whole clusters and never
splits ligatures, combining sequences, ActualText spans or surrogate pairs; a
point selection that starts or ends on blank space returns `unsupported`.
`qwv_text_selection_*` exposes clusters, quads, copied text, UTF-16 units,
anchor/focus/start/end and reversed state.

`QwvTextMapping` maps user, display and device space; the device center is
`(px + 0.5, py + 0.5)` and viewports use the `ceil()` extent contract. Mapping
is initialized from a `QwvPageInfo` and an optional display viewport, scale and
mirror flags. `qwv_text_hit_test_space` and `qwv_text_select_points_space` map
display/device points to user space before the interaction call.

## 9. Raster and cancellation

`qwv_raster` is the single raster entry. `QwvRasterRequest` selects purpose
(VIEW or PRINT), scale, pixel budget, optional display-space region,
allow-truncated and an optional cancellation operation. There is no legacy
purpose. `QwvRasterReport` owns RGBA8 top-down pixels with no row padding and
reports dimensions, bytes, applied/skipped operations, truncation, coverage
mask and appearance diagnostics. On failure the report is zeroed, no pixels are
allocated, and the caller frees the report with `qwv_raster_free`.

Permission and cancellation rules:

- PRINT requires the effective print permission to be ALLOWED or
  REDUCED_QUALITY. DENIED and UNKNOWN fail closed with `security`. VIEW is not
  restricted by print permission. `/PrintScaling /None` is a viewer preference,
  not a permission bit.
- A pre-cancelled operation returns `cancelled` before page, permission or
  budget work.
- A running cancellation is observed at raster checkpoints; it may lose the
  race and complete successfully. A cancelled call leaves the handle usable.
- Operation ids are process-unique, single-use and tracked up to 64 entries.
  Cancel is idempotent and may be called from another thread on the operation
  id; state is one of UNKNOWN/QUEUED/RUNNING/COMPLETED/CANCELLED/FAILED.
  Release returns DONE/UNKNOWN/BUSY.

## 10. Exported symbols and tooling

`native/quirewise_view.def` (Windows) and `native/quirewise_view.map` (Linux)
enumerate the public surface. `native/tools/verify_abi.py` compares the dynamic
export table with the `QWV_API` declarations in `qwv.h` and rejects unexpected
exports. `native/tests/qwv_abi_test.c`, `qwv_text_test.c`, `qwv_raster_test.c`,
`qwv_lifecycle_test.c` and `native/examples/qwv_consumer.c` are built with
`-DQUIREWISE_VIEW_BUILD_TESTS=ON`; the public-header consumer links only the
shared library.

The static PDF bridge additions are documented in the PDF package:
`QwPdfFontRenderOptions` / `qw_pdf_font_renderer_create_ex` and the diagnostic
snapshot (font-render ABI 2), plus the view font policy, font diagnostics and
page analysis entries (view ABI 34). The layout/PDF models keep their 1.0.0/ABI
1 and 2.0.0/ABI 2 contracts.
