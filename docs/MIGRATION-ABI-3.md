# Migrating from shared-library ABI 2 to ABI 3

ABI 3 is a **breaking** change to the `qwv` C ABI. There is no compatibility
layer: ABI 2 symbols are not exported, ABI 2 structures are rejected at the
layout gate, and the library version and capability model changed. The static
Quirewise PDF libraries remain usable directly; this document is for consumers
of the dynamic `qwv` library and for downstream bindings.

The normative reference is `docs/ABI-3.md` and the installed header
`native/include/quirewise/qwv.h`.

## 1. Version and artifact changes

| Item | ABI 2 | ABI 3 |
|---|---|---|
| `QWV_ABI_VERSION` | 2 | 3 |
| `qwv_abi_version()` | 2 | 3 |
| library version | 0.64.x | 0.65.0 |
| Windows shared library | copy of build artifact | `quirewise.dll` (import library `libquirewise.dll.a`) |
| Linux shared library | `libquirewise.so` | `libquirewise.so` |
| `QwvPageInfo` | separate fields | 120-byte gated structure |
| `QwvRasterRequest` / report | separate purpose/legacy entries | one `qwv_raster` + gated request/report |
| font policy | none | document-level `QwvFontOptions` |
| text interaction | ABI 2 page text / legacy helpers | one snapshot + cluster model |
| old-library fallback | dynamic symbol probes | **removed**: reject ABI 2 before reading structures |

Required first step for every consumer:

```c
if (qwv_abi_version() != QWV_ABI_VERSION) {
    /* Explicit incompatibility error. Do not resolve optional symbols and do
       not call an ABI 2 path. */
    return "incompatible native library (need ABI 3)";
}
if (qwv_abi_check(QWV_ABI_VERSION) != 0)
    return "incompatible native library";
```

`qwv_abi_version()` returns an ABI 2 library's version (2) and is safe to call
before any structure is touched; an ABI 2 library has no `qwv_version_string`,
`qwv_abi_check` or `qwv_capabilities`, so those are called only after the
version gate succeeds. A dynamic loader must not read `QwvOpenOptions` from
memory written by an ABI 2 caller. The packaged verification probe performs the
same rule and reports `ABI_GATE rejected_old_library=2 no_struct_read=1`.

## 2. Entry-point mapping

| ABI 2 | ABI 3 replacement |
|---|---|
| `qwv_open_file(path, password, &doc)` | `qwv_open_document(path, &QwvOpenOptions, &doc)` |
| `qwv_open_file_with_repair(path, password, level, &doc)` | `QwvOpenOptions.repair_level` + `qwv_open_document` |
| `qwv_page_info(doc, page, &w, &h, &rot)` | `qwv_page_geometry(doc, page, &QwvPageInfo)` |
| `qwv_page_info_ex(doc, page, &QwvPageInfoEx)` | `qwv_page_geometry` (raw media/crop, display width/height, rotation, user unit) |
| `qwv_page_text(doc, page, &runs, &count)` / `qwv_page_text_free` | `qwv_text_snapshot_open`, `qwv_text_info`, `qwv_text_line`, `qwv_text_cluster`, `qwv_text_source_text`, ... |
| `qwv_raster_page(doc, page, scale, max_pixels, &pixels, &dims)` | `qwv_raster(doc, page, &QwvRasterRequest, &QwvRasterReport)` |
| `qwv_raster_page_for_purpose` | `QwvRasterRequest.purpose = VIEW | PRINT` |
| `qwv_raster_page_ex` / `_report` / `_cancellable` | `QwvRasterRequest` (region, budget, truncation, operation id) + `QwvRasterReport` |
| `qwv_raster_purpose_mask` | `qwv_capabilities()` bits 0/1 |
| `qwv_cancel_capabilities` | `qwv_capabilities()` bits 4..7 |
| `qwv_raster_abi_version` / `_diagnostic_coverage` | no entry; report carries `coverage` and the ABI is global |
| `qwv_free_pixels` / `qwv_raster_report_free` | `qwv_raster_free(&report)` |
| `qwv_security_info` (ABI 2 struct) | `qwv_security_info` with `QwvSecurityInfo` (gated; 32 bytes) |
| `qwv_metadata_info` (ABI 2 struct) | `qwv_metadata_info` with `QwvMetadataInfo` (gated; 120 bytes) |
| `qwv_page_content_flags` (old fields) | `QwvPageContentFlags` (gated; tri-state fields) |
| `qwv_view_preferences` (old fields) | `QwvViewPreferences` (gated) |
| `qwv_page_labels` / `qwv_outline` | names retained; prefer gated request forms where offered; array element layout unchanged |

Deleted ABI 2 symbols: `qwv_open_file`, `qwv_open_file_with_repair`,
`qwv_page_info`, `qwv_page_info_ex`, `qwv_page_text`, `qwv_page_text_free`,
`qwv_raster_page`, `qwv_raster_page_for_purpose`, `qwv_raster_page_ex`,
`qwv_raster_page_report`, `qwv_raster_page_cancellable`,
`qwv_raster_purpose_mask`, `qwv_raster_abi_version`,
`qwv_raster_diagnostic_coverage`, `qwv_free_pixels`, `qwv_raster_report_free`,
`qwv_cancel_capabilities`. Deleted types: `QwvPageInfoEx`, `QwvTextRun`, and the
ABI 2 forms of every gated structure.

## 3. Structure gate migration

ABI 2 callers passed raw, ungated structures or separate out-parameters. In
ABI 3 every structure-taking call requires the caller to initialize the gate:

```c
QwvPageInfo page;
memset(&page, 0, sizeof(page));
page.struct_size = sizeof(page);
page.abi_version = QWV_ABI_VERSION;
int status = qwv_page_geometry(doc, 0, &page);
```

The library checks `struct_size == sizeof(the structure)`, `abi_version == 3`
and `reserved == 0` **before any other field**. Wrong size returns
`QWV_STATUS_ERR_STRUCT_SIZE` (-16); wrong version returns
`QWV_STATUS_ERR_ABI_MISMATCH` (-15); non-zero reserved returns
`QWV_STATUS_ERR_INVALID_ARGUMENT` (-1). ABI 3 has no partial-size prefix
tolerance: appending a field is an ABI change. `QwvPageLabelRange` and
`QwvOutlineEntry` arrays are unchanged.

Error reporting remains status codes; where an error structure is accepted, an
ABI 3 caller must supply either NULL or a current `QwError` — never an ABI 2
error layout.

## 4. Raster migration

ABI 2 passed purpose, scale, pixel budget, region and cancellation through
separate calls. ABI 3 uses one request and one report:

```c
QwvRasterRequest request;
memset(&request, 0, sizeof(request));
request.struct_size = sizeof(request);
request.abi_version = QWV_ABI_VERSION;
request.purpose = QWV_RASTER_PURPOSE_PRINT;
request.scale = 1.0;
request.has_region = 1;
request.region_x = 72.0;
request.region_y = 72.0;
request.region_width = 432.0;
request.region_height = 648.0;
request.flags = QWV_RASTER_FLAG_ALLOW_TRUNCATED;
request.operation_id = operation; /* 0 when not cancellable */

QwvRasterReport report;
memset(&report, 0, sizeof(report));
report.struct_size = sizeof(report);
report.abi_version = QWV_ABI_VERSION;
status = qwv_raster(doc, page, &request, &report);
/* pixels are RGBA8 top-down, no row padding; report owns them */
qwv_raster_free(&report);
```

Changes that need explicit migration:

- **purpose**: ABI 2 purpose numbers 0/1 are unchanged (`VIEW`/`PRINT`), but
  unknown or legacy purposes are rejected with `invalid_argument`.
- **print permission**: ABI 2 left print permission to the caller. ABI 3 fails
  closed: PRINT requires `ALLOWED` or `REDUCED_QUALITY`; `DENIED` or `UNKNOWN`
  returns `ERR_SECURITY` (-13). Callers must query `qwv_security_info` or handle
  the error; they must not render PRINT by bypassing the library. `VIEW` remains
  available for a user-unlocked document whose print permission is denied.
- **cancellation**: ABI 2 used a dedicated cancellable raster entry and a
  process-global cancel capability probe. ABI 3 uses
  `qwv_operation_open/cancel/state/release` and
  `QwvRasterRequest.operation_id`. A pre-cancelled operation returns
  `ERR_CANCELLED` (-12) before permission/page/budget work, including before a
  denied print permission. A running cancel may lose the race; the call then
  succeeds or returns the operation's final status. Cancelling never invalidates
  the document handle.
- **truncation**: request it explicitly with
  `QWV_RASTER_FLAG_ALLOW_TRUNCATED`; observe
  `QWV_RASTER_REPORT_FLAG_TRUNCATED`. Without it, an over-budget request fails
  with `ERR_RESOURCE_LIMIT` (-11) and allocates no pixels.
- **free**: one `qwv_raster_free(&report)` replaces `qwv_free_pixels` and the
  old report free. `qwv_raster_free(NULL)` is safe.
- **report**: `QwvRasterReport` carries `width`, `height`, `bytes`, `pixels`,
  purpose, applied/skipped operations, truncation, coverage and appearance
  diagnostics. On failure the report is zeroed and owns no pixels.

## 5. Text and interaction migration

ABI 2 page text runs are gone. ABI 3 exposes the unified snapshot model:

```c
QwvTextSnapshot *snapshot = NULL;
if (qwv_text_snapshot_open(doc, page, QWV_TEXT_SNAPSHOT_READING_ORDER,
                           &snapshot) == 0) {
    QwvTextInfo info;
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    info.abi_version = QWV_ABI_VERSION;
    qwv_text_info(snapshot, &info);
    const char *text = qwv_text_source_text(snapshot, NULL);
    /* lines, clusters, search, hit testing, selection, mapping ... */
    qwv_text_snapshot_close(snapshot);
}
```

- Default snapshot (flags 0) keeps visual lines and paint order. Use
  `QWV_TEXT_SNAPSHOT_READING_ORDER` for columns, vertical writing, RTL,
  structure trees, tables and formula lines; inspect
  `info.reading_order_mode`, `info.reading_order_flags` and `info.refinement`.
- Offsets are UTF-16 units (`*_u16`) and UTF-8 bytes (`*_byte`), half-open
  cluster ranges. Do not split surrogate pairs or ligature/combining clusters.
- A real space is U+0020; unmapped or glyphless clusters do not invent
  characters. ActualText is emitted once and is a semantic-only cluster.
- Search runs on normalized text (case folding, whitespace collapse, zero-width
  removal, diacritic folding, ligature expansion, line-break hyphen joining).
  `qwv_text_normalized_unit_span` and range conversions bridge normalized
  offsets to logical offsets. An empty query returns `found == 0` with success.
- Hit testing works in page user space (y up); blank returns `kind == NONE`
  with `cluster`/`line` == `UINT32_MAX`. Point selection starting or ending on
  blank returns `unsupported` and a NULL selection.
- `QwvTextMapping` maps user/display/device coordinates with the device center
  at `(px + 0.5, py + 0.5)`. Rebuild mapping state from `qwv_page_geometry`
  after unlock or geometry changes.
- Selections own copied text and clusters; they survive snapshot close and are
  released with `qwv_text_selection_close`.

Bindings should now model page text as snapshot + clusters and selections as
owned copies. The old page-text conversion helpers have no ABI 3 counterpart;
the cluster model already carries UTF-16/byte ranges and geometry.

## 6. Font policy migration

ABI 2 had no document font policy. ABI 3 adds gated `QwvFontOptions`:

```c
QwvFontOptions fonts;
qwv_font_options_init(&fonts);              /* default: offline deterministic */
fonts.flags = QWV_FONT_ALLOW_USER_DIRS | QWV_FONT_DETERMINISTIC;
fonts.user_dir_count = 1;
fonts.user_dirs = &dir;
qwv_set_font_options(doc, &fonts);          /* copied into the handle */
qwv_refresh_fonts(doc);                     /* drop cached selection */
```

- `qwv_font_options(doc, &out)` returns borrowed pointers valid until the next
  set/refresh/close. Copy strings that outlive that point.
- Default policy (`QWV_FONT_DEFAULT`) sets `ALLOW_USER_DIRS` but configures no
  directories and disables system discovery; it stays deterministic and offline.
  System fonts are opt-in via `ALLOW_SYSTEM` and are read-only.
- `QWV_FONT_DETERMINISTIC` ignores configured user/system directories.
- Policy and resolution state are per document handle. `qwv_set_font_options`
  copies and validates; wrong gate or unknown flags are rejected without
  modifying the current policy.
- `qwv_font_diagnostics(doc, page, &items, &count)` returns source and selection
  diagnostics. Treat token strings as stable identifiers; messages may change.
- `QwvOpenOptions.fonts` may supply the initial policy at open.

No font directory discovered on the host may be copied into a distribution,
log or cache. PDF paths in diagnostics are informational and may point to the
host font that was read.

## 7. PDF bridge and view ABI changes

| Layer | ABI 2 | ABI 3 |
|---|---|---|
| `pdf_font_render` | 1 | 2 |
| `pdf_view` | 33 | 34 |
| `pdf_layout` / `pdf_layout_extract` | 1 / 2 | 1 / 2 |
| PDF package version | 0.17.0 | 0.18.0 |
| SDK version | 0.64.x | 0.65.0 |

`pdf_font_render` adds `QwPdfFontRenderOptions`,
`qw_pdf_font_render_options_init`, `qw_pdf_font_renderer_create_ex` and
diagnostics `qw_pdf_font_renderer_diagnostics(_free)`. The legacy
`qw_pdf_font_renderer_create` remains a wrapper with default options; new code
should use `_create_ex`. `pdf_view` adds font policy, font diagnostics and
`qw_pdf_view_page_analysis`. Existing PDF/view static APIs keep their signatures
except for the ABI increments.

## 8. Removing ABI 2 fallbacks

Downstream bindings previously probed optional ABI 2 symbols and fell back to
older libraries. With ABI 3:

1. Delete dynamic probing for removed symbols and the ABI 2 call branches.
2. Load the library, call `qwv_abi_version()`, and fail explicitly unless it
   returns 3. Do not try to open a document first.
3. Replace raw page text/raster/geometry calls with the gated structures above.
4. Turn the old fallback tests into negative tests: run the consumer against an
   ABI 2 library and assert an explicit incompatibility error; run an ABI 2
   header consumer against the ABI 3 library and assert that removed symbols are
   not resolved. Do not skip those tests and do not mock the library.
5. Re-check permissions, cancellation and truncation tests against the new
   semantics (PRINT permission fails closed; pre-cancel outranks permission;
   hard budget failure allocates nothing).
6. Rebuild packages from the 0.65.0 SDK; old ABI 2 binaries are not compatible
   and must not be shipped with ABI 3 headers or bindings.

## 9. Verification after migration

Build the shared library and native tests:

```sh
SRC="$(cd .. && pwd)"
cmake -S native -B native-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DQUIREWISE_SRC_DIR="$SRC" \
  -DQUIREWISE_VIEW_BUILD_TESTS=ON
cmake --build native-build --parallel
ctest --test-dir native-build --output-on-failure
```

`QUIREWISE_SRC_DIR` points at the directory that holds the sibling Quirewise
source checkouts (`quirewise-types`, `quirewise-core`, ..., `quirewise-pdf`).
Pass an **absolute path**: the components resolve sibling checkouts relative
to their own source directories, so a bare `..` is not sufficient. Use
`"$(cd .. && pwd)"` when the SDK repository sits beside them, or an explicit
out-of-tree absolute path.

`native/sources.lock.json` pins only publicly fetchable commits for the native
CI channel. A local release candidate is built from the materialized layout
and its recorded source manifest; do not rewrite the lock to unpublished local
commits. `native/tools/build_native.py` rejects a `.native/src` checkout whose
HEAD differs from the lock, and `native/tools/clone_quirewise.py` verifies the
exact commit after fetching. Use the clone script to repin a mismatched
checkout; do not bypass the check.

The native tests link the shared library and include only the public header.
`native/tools/verify_abi.py` compares dynamic exports with `qwv.h`.
Run the gate probe against both a real ABI 3 library (expect path exercised and
exit 0) and an ABI 2 library (expect exit 42 and no structure read):

```sh
# ABI 3 library and a fixture
./qwv_abi_gate build/quirewise.dll fixture.pdf
# ABI 2 library: rejected before any structure is touched
./qwv_abi_gate old/quirewise_abi2.dll
```

The C tests cover open/close/reopen, geometry, security/permission, metadata,
labels/outline, page analysis, hidden text, UTF-8/UTF-16, search, hit
testing, selections, reading order, coordinate mapping, font policy and
diagnostics, raster modes/regions/truncation, permission enforcement,
pre-cancel, operation lifecycle, glyph-cache lifecycle/reopen isolation and
ABI/size rejection.
