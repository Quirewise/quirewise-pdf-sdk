# Changelog

## Unreleased - document-bound image cache lifetime

- Final view release frees bound image stores across threads before returning.
  The default content-addressed mode still reuses entries across documents.
  If the view cannot track a binding, Raster decodes once without caching.
  The per-thread counters and public statistics layout are unchanged.

## Unreleased - default generic text replay

- The Raster Graphics route now enables generic text replay by default. Supported
  layout text pages execute through Graphics/Render/Raster with byte-exact
  legacy-CPU pixels; unsupported pages still fall back whole-page. The
  fallback observation test explicitly disables the private switch for its
  fallback cases and also checks default-on `clip-runs.pdf` acceptance.
  Windows all-ON static 136/136 and shared 108/108 pass.
- Historical notes below that mention "7 rejected pages" predate the current
  51-sample route matrix; the current route result is 48 accepted / 3 fallback.
- `fallbacks` now increments only when the Graphics attempt returns
  `UNSUPPORTED` (including attach unsupported), matching the public contract
  that counts pages entering the legacy whole-page retry. Adapter/preflight
  OOM, cancellation and other errors no longer inflate it.
- Document-bound image cache entries and the document-scoped glyph cache now
  also record the monotonic view handle serial (`qw_pdf_view_document_serial`),
  so closing and reopening a document cannot reuse entries through an
  allocator-reused address. Both API tests cover distinct serials and a
  reopened-handle `document_changes` increment.

## Unreleased - native Graphics tiling-pattern replay

- The PDF->Graphics adapter now converts pattern definition ranges into owned
  `QgrPatternResource` tile sub-lists and emits `FILL_PATTERN`/
  `STROKE_PATTERN` for page paints instead of rejecting every page with a
  nonempty pattern table. Page command loops skip definition ranges.
- The Raster Render backend is now a pattern-capable ABI 3 backend
  (`max_pattern_depth=8`, structural work budget 1,048,576 commands). It
  replays colored opaque-rectangle fills through a point-sampled fast path
  matching legacy CPU semantics (including bbox gaps, later-rectangle
  precedence, positive/negative steps, transforms, clipping and opacity).
  Other accepted tiles replay into a transparent layer through the same
  Render/Raster path and composite through the current fill/stroke path mask,
  parent clip/mask and alpha/blend state.
- `ocg-pattern.pdf` is accepted on the Graphics route with identical pixels and
  ops to legacy CPU. Pattern tests now verify route acceptance for phase,
  positive/negative steps, clipping, tile-bbox and recovery; overlap is
  rejected in Render preflight and falls back transactionally. New tests cover
  uncolored fill and colored stroke patterns, which legacy CPU does not
  support.
- Embedded TrueType text in a pattern tile converts to a legacy Graphics
  glyph run and replays inside the transparent tile layer with default-on
  text replay. The product pattern test builds a TrueType fixture at runtime
  and compares all four 10x10 tile cells against a legacy CPU reference page
  with zero mismatches.
- Pattern-local Type3 fonts are now detected through scope-aware view
  helpers; CharProcs are interpreted directly into the pattern tile sub-list
  as geometry, so Type3 text is accepted without depending on the text replay
  switch. The product test checks the expected blue 8x8 glyph blocks across
  four 10x10 tiles (19 checks total).
- Nested PDF tiling patterns now convert and replay through Graphics/Render/
  Raster up to the pattern depth limit (8). The product pattern test adds a
  2-level nested fixture (outer 10x10 selecting an inner 5x5 red-rectangle
  pattern) and verifies the expected 2x2 red blocks at the inner step with
  accepted=1/fallbacks=0; self-reference is rejected at the producer depth
  limit with RESOURCE_LIMIT and no partial list.
- `pdf_raster_graphics_stats_get` counts a post-attach Render rejection as a
  fallback only when the page can be retried by the legacy executor.
  `account_pdf_ops` now skips pattern definition ranges like the legacy
  executor.

## Unreleased - text replay diagnostics and caching

- The optional Graphics text route caches normalized layout outlines before
  decoding the font again. It uses the same document lifetime and memory
  budget as legacy paths. Stroke-only coverage keys include stroke width,
  and hits use the current stroke color and opacity.
- Draw and substitution counts now track completed glyphs. Missing and
  unknown records are reported separately. Successful replay publishes the
  counts once. The legacy layout executor no longer counts an empty outline
  as painted. This diagnostic correction also applies with Graphics off.
- The text route was previously staged behind a private off-by-default gate;
  it is now default-on (see top section). Use matching PDF Render and Graphics
  libraries for this configuration.

## Unreleased - revert raw-unit cold coverage experiment

- Generic coverage miss now records outline miss/parse once via shared glyph
  counters (hit path does not). Default-on trial: public
  `pdf_raster_glyph_cache_api_test` now passes; `pdf_raster_cache_test`
  6 failures -> 4 (text-repeated cold parse/hit accounting works; remaining:
  stroke-only cache hits, CFF boundary reparse cap). Layout/font diagnostics
  still pending. Gate restored OFF for commit; gate-off regression to verify.

- Scale-1.0 hinted generic fill now paints: generic cache hits initialize the
  gamma table via `qw_glyph_hint(identity)` before applying cached coverage;
  cold fills apply `qw_glyph_hint` with the combined matrix before rasterizing.
  Fresh-process generic-first glyph-long at scale1.0 now matches legacy hash
  `11896624096110736899` (38400 bytes) and route asserts it (**345 checks**).
  A default-on full trial improved to **126/130**; golden/raster pass, while
  cache/diagnostic counter expectations in four suites still need alignment.
  Production gate stays OFF pending those and independent review.

- Added a permanent **generic-first** regression at the start of the route
  test, before any legacy render in the process: glyph-long renders accepted
  directly with hash `11829768667829894403` and full 60000 bytes. Route total
  is **344 checks passed**. Note: production static default gate=1 still makes
  the standalone golden tool report glyph-long blank and diagnostic suites
  mismatch; the route's explicit `qw_raster_graphics_set_text_enabled(1)` path
  differs from production default initialization and remains under
  investigation. Gate stays OFF.

- TrueType normalization now multiplies raw controls and raw-unit midpoints
  by the precomputed `1/upem` (legacy scale order) instead of dividing each
  coordinate by upem. The route post-legacy cache-release glyph-long check is
  restored and passes byte-exact (**343 checks**, hash
  `11829768667829894403`). A default-on trial still shows glyph-long blank in
  a true fresh process, so this improves rounding parity but is not a complete
  cold fix; production gate remains OFF.

- Reverted the `units_per_em` raw path/fill-matrix change after default-gate
  fresh-process testing showed broad wrong rendering on other TrueType pages
  (form-text-truetype, text-truetype/lines/modes, simple-tounicode, annotations).
  The route cache-release glyph-long check was too narrow and is withdrawn.
  Warm cache-hit parity (343 checks) and all default-off suites remain; cold
  generic parity and production gate remain open/NOT READY.

## Unreleased - real layout TrueType fill through generic glyph runs

- First real PDF text slice: the Graphics-enabled adapter now converts short
  legacy layout TrueType fill runs (`QW_PDF_FONT_DRAW_FACE`, TrueType program,
  mode 0, visible glyphs) into generic em-space
  `QgrGlyphSegment`s plus placed glyphs with matrix, cluster, glyph id and
  advance metadata. No PDF/font pointers enter Graphics or Render. Hidden,
  missing/whitespace and non-drawing layout kinds are skipped like the legacy
  executor; unsupported font kinds and modes are rejected before a
  partial page can be returned.
- Raster backend opt-in legacy quadratic subdivision reproduces the legacy
  TrueType error-bounded flattening for marked runs; default generic glyph
  runs keep exact cubic elevation (existing dispatch test unchanged). Light
  hint gamma mapping is applied for eligible fills. `advance_1000` feeds the
  same ppem window as legacy `qw_glyph_placement`.
- Route test (private text rollout switch enabled only for this test) now
  accepts `form-text-truetype.pdf`, `glyph-position.pdf`, `text-repeated.pdf`,
  `text-truetype.pdf`, `text-lines.pdf` with byte-identical pixels/ops and no
  images. Later shared-cache parity also accepts long `glyph-long.pdf`;
  `clip-runs.pdf`, semantic/vertical variants and `glyph-winding` remain observable
  whole-page fallback. Public adapter bridge test checks a real text page
  produces `DRAW_GLYPHS`. Full Windows static CTest: **130/130**.
- Production PDF Raster text rollout is gated off by a private switch until
  shared glyph-cache keys/hit diagnostics and remaining modes are complete;
  this is a staged slice, not B2 completion.

## Unreleased - resolved glyph fills through Render

- The Graphics-enabled Raster backend now advertises the Render glyph
  extension. It fills placed quadratic and cubic outlines at the requested
  device scale, preserving any pending path. Use matching Graphics and Render
  headers and libraries. The direct reference painter remains unchanged.
- Only nonzero outline fills are supported. Other text modes fail explicitly.
  The PDF adapter's first short-TrueType slice is described above; production
  Raster routes text to the legacy executor by default until its rollout gate
  is enabled after the remaining glyph stages land.
- The 2a slice records a stable FNV-1a identity and byte size of the resolved
  TrueType program (bytes, size, is_cff, units_per_em) on each generic run; a
  run that mixes distinct resolved face programs is rejected. Raster's generic
  glyph fill now builds the same `GlyphPlacement`/`GlyphKey` as legacy layout
  text from the identity, combined matrix, glyph id/advance and target scale.
  It probes and stores Coverage in the existing document-token-bound 4 MiB
  measure, shares mask hit/miss/build/replacement counters, and directly
  blends cached coverage on a hit without perturbing the interrupted path.
  Route test proves a second scale (2.0x) is byte-identical and asserts that
  generic fills actually hit masks populated by the legacy executor
  (`mask_hits` increased). Scaling coverage was later extended to 0.75x/2.0x
  for `text-truetype.pdf` and 2.0x for long `glyph-long.pdf`, all byte-exact
  (**253 route checks**), full Windows static CTest **130/130**.
  Mode 3 (invisible text) now produces no command/paint and `glyph-state.pdf`
  (Tr 3 then Tr 0 fill under changed graphics state) is accepted byte-exact.
  Stroke-only text (Tr 1) is now accepted: the adapter snapshots stroke
  color/width around the glyph run, and the backend strokes the real em-space
  outline after mapping it to user space with the glyph matrix (identity
  stroke transform, no pen-width rescale). Real `glyph-stroke.pdf`
  (Tr 1, stroke width 2) passes byte-exact. Tr 2 fill-stroke now paints the
  outline fill (including cache store) then maps the same path to user space
  for the identity-transform stroke; a derived real TrueType fixture
  `text-fill-stroke.pdf` (the existing text-modes bytes with its trailing
  `4 Tr` changed to `0 Tr`, same length) passes byte-exact at **245 route
  checks**. Tr 4 fill-clip is now accepted: a generic fill-clip run allocates
  the Raster text-clip accumulator, accumulates real glyph coverage while also
  painting the glyph, then intersects the target clip with the union mask.
  The full original `text-modes.pdf` (Tr2/Tr1/Tr0/Tr4) now passes byte-exact,
  keeping route **245 checks**. Stroke-clip and clip-only modes 5-7 remain
  gated/fallback.
- CFF/CFF2 layout FACE programs are now converted to generic MOVE/LINE/CLOSE
  segments using the existing `qw_pdf_cff_glyph_outline` and
  `qw_pdf_cff_font_transform` APIs (is_cff=1 in the stable identity), skipping
  one-point degenerate contours and empty glyphs like the legacy builder.
  Real Type0 CFF `text-type0-cff.pdf` now passes byte-exact with
  `accepted=1 fallbacks=0 commands=1 images=0 hash=6074690715567135897`;
  route **259 checks passed**. Simple CFF faces with `units_per_em == 0` are
  now allowed through the CFF transform path (the legacy CFF builder also
  ignores units_per_em); `glyph-cff-scale.pdf`, `glyph-cff-skew.pdf` and
  `cff-text.pdf` also pass byte-exact, bringing route coverage to **289
  checks passed** with all four real CFF fixtures accepted and zero image
  fallbacks.
- Real text scaling coverage was extended at **2.0x** for Type0 CFF,
  stroke-only (Tr1) and the original mixed-mode Tr2/Tr1/Tr0/Tr4 page, all
  byte-exact; route **271 checks passed** before the simple-CFF upem=0 fix
  raised the suite to **289 checks passed**.
- Additional CFF scaling parity: `glyph-cff-scale.pdf` and
  `glyph-cff-skew.pdf` at 2.0x, `text-type0-cff.pdf` at 0.75x; all byte-exact
  against the legacy executor, route **301 checks passed**.
- Broadened real-text route coverage with seven fixtures already accepted by
  existing paths: inlined Type3 `text-type3.pdf`, stateful
  `glyph-type3-state.pdf`, invisible `text-type3-invisible.pdf`
  (accepted with zero commands as a true no-op), `text-type0.pdf`,
  `text-differences.pdf`, `glyph-forms.pdf` and `glyph-signed.pdf`. All match
  legacy pixels/ops byte-for-byte; route **343 checks passed**.
- TrueType consecutive off-curve points now compute their implicit midpoint
  in raw font units before em normalization, matching legacy rounding order.
  Cold generic long-run parity is fixed too: fill-only runs carry
  `units_per_em`; the backend recovers raw integer/half-unit controls,
  interpolates quads in raw units and scales each emitted coordinate as
  `raw * (1/upem)` before the text matrix (legacy arithmetic order), rather
  than pre-normalizing controls / pre-scaling the matrix. Cold
  `glyph-long.pdf` matches the 50% coverage at x=17 rows 27-35/77-85 and
  legacy hash `11829768667829894403` in the route's post-legacy cache-release
  regression. All **343 checks passed**, including that path. Full Windows
  static CTest **130/130**. True fresh-process generic-first rendering still
  fails default-gate golden/diagnostic tests, so the production gate stays off.

## Unreleased - soft-mask skip accounting through generic Render

- Fixed a regression found by the full Linux all-ON static CTest after PDF
  accepted pages moved to `qwrender_graphics_existing`: a corrupt JPEG inside
  a soft-mask group no longer reached `QwPdfRasterImage.ops_skipped` because
  the Render backend child mask context's skip count was dropped. The backend
  now folds `child->raster.skipped` into the parent on `mask_commit`, matching
  the legacy replay, and reports the parent's skipped count through
  `QwRenderFrame.ops_skipped` (Render no longer forces that field to zero).
  The page diagnostics test passes again; completed valid pages still report
  zero.
- `pdf_raster_graphics_render_lifecycle_test` grew 55 -> **58 checks**: a
  corrupt real JPEG bytes resource inside a luminosity soft mask through
  generic Render reports `ops_skipped > 0` and preserves pixels equal to the
  direct Raster reference. Static full CTest after fix: Linux **130/130**,
  Windows **130/130**; targeted static/shared Graphics tests rechecked.
- Direct `qw_pdf_raster_graphics_display()` now keeps its Raster context's
  actual skipped-operation count instead of zeroing it on success, so the
  reference entry and generic Render report the same mask skip count on
  successful pages with recoverable decode failures. Complete valid pages
  remain zero; lifecycle test still 58 checks and now compares both counts.
- Public `QwPdfRasterGraphicsStats` accepted/commands/images/borrowed_images
  and page `applied` are now committed only after the generic Render replay
  succeeds. A backend attach/Render failure (e.g. out of memory or cancel)
  no longer reports `accepted=1` with `fallbacks=0` while rendering did not
  complete; attempts still counts the attempt and fallbacks counts only a
  rejected page handed to the legacy CPU executor.

## Unreleased - product PDF Graphics route uses generic Render

- Accepted PDF pages on `qw_pdf_raster_page*` now replay through the B1
  `Quirewise::Render` scheduler: `qw_raster_graphics_attempt` wraps the
  existing page `RasterCtx` via the Raster backend's private attach/detach,
  then calls `qwrender_graphics_existing()`. Render owns preflight, command
  ordering, deferred clipping and soft-mask recursion; Raster only executes
  pixel primitives. The wrapper borrows the page context/pixels, writes the
  mutated `RasterCtx` back on detach and never releases caller-owned storage.
  Direct `qw_pdf_raster_graphics_display()` keeps its previous replay as the
  reference/comparison entry.
- Text/pattern and other rejected pages still fail conversion before any
  generic Render replay; the legacy CPU executor renders the whole page and
  the public `QwPdfRasterGraphicsStats` observes one fallback.
- Static CTest: internal route test still 180 checks (24 supported pages
  accepted and byte-identical to legacy CPU, 7 rejected pages whole-page
  fallback byte-identical); all 7 Graphics/Render/Raster tests pass.

## Unreleased - observable whole-page fallback diagnostics (B2 slice)

- With `QUIREWISE_PDF_SDK_USE_GRAPHICS=ON`, added public
  `QwPdfRasterGraphicsStats` and
  `qw_pdf_raster_graphics_stats_get()`/`qw_pdf_raster_graphics_reset_stats()`
  (headers `pdf_raster_graphics.h`; shared export generation updated for the
  two new names). Per-thread observations expose attempts, accepted pages,
  whole-page fallbacks, accepted command/image/borrow counts and enabled
  state. Reset keeps the enabled state and never changes pixels.
- Added `pdf_raster_graphics_fallback_observe_test` (25 checks, public
  headers only): an accepted `fill-rect.pdf` page reports one accepted route
  with commands and zero fallbacks; text pages `clip-runs.pdf`/`glyph-long.pdf`
  and pattern page `ocg-pattern.pdf` return `UNSUPPORTED` from the
  PDF-to-Graphics producer with a NULL list, while `qw_pdf_raster_page`
  returns a complete non-truncated page image and reports exactly one
  attempt, zero accepted, one fallback and zero accepted commands/images.
  Stats argument validation and reset behavior are also checked.
- `pdf_raster_graphics_test` now includes `ocg-pattern.pdf` in its rejected
  sample list; the internal route test grew to 180 checks and still proves
  fallback pixels equal the legacy CPU output. Text/pattern replay through
  the generic Render scheduler remains unimplemented; only the observable
  whole-page fallback path is covered here.

## Unreleased - generic Render lifecycle hardening (B2 slice)

- Fixed the Raster Render backend's missing default pixel budget: when a
  `QwRenderRequest.max_pixels` is zero, `render_open` now rejects more than
  the 4096x4096 Raster default before allocating the RGBA buffer. Explicit
  nonzero Render budgets were already rejected by the generic entry before
  backend open.
- Added `pdf_raster_graphics_render_lifecycle_test` (55 checks) through the
  same `qwrender_graphics` -> Raster backend path: 50% red on a transparent
  target gives premultiplied half-alpha bytes; an owned 2x2 image at a
  fractional placement under scale 1.37 matches direct Raster byte-for-byte
  after the caller source is cleared; borrowed image pixels, borrowed
  gradient stops and borrowed Gouraud vertices track caller mutation while
  matching direct Raster on each render; explicit and default pixel budgets
  clear rejected frames; real JPEG pages exercise Raster's public image
  decode-cache budget with LRU eviction, a fresh decode after eviction and
  identical replayed pixels; mid-render cancellation returns
  `ERR_CANCELLED` with zeroed/released output; two concurrent generic Render
  calls on one frozen list agree pixel-for-pixel.

## Unreleased - generic Render dispatch backend

- Added the installed `quirewise-render` scheduler contract
  (`qwrender_graphics`, `QwRenderBackend`, `QwRenderFrame`, per-thread
  `QwRenderStats`). Render owns the Graphics command walk, deferred clip
  ordering, soft-mask recursion and preflight without any PDF type or link.
- With `QUIREWISE_PDF_SDK_USE_GRAPHICS=ON`, added public
  `qw_pdf_raster_graphics_backend()`; register it with
  `qwrender_backend_register` to dispatch finished Graphics lists through
  Render to Raster. The shared export list adds that one symbol only in
  Graphics-ON builds; the Raster CMake package depends on
  `QuirewiseRender` and `QuirewiseGraphics`.
- `pdf_raster_graphics_render_dispatch_test` covers a real PDF set and the
  interlaced PNG page through the generic entry: PDF pixels equal both the
  legacy CPU renderer and the direct Raster reference (including rotated
  content, images, axial shading, Gouraud mesh, soft masks and nested
  transparency groups); PNG equals all 384 decoded RGBA pixels. A removed
  backend returns `ERR_BACKEND_UNAVAILABLE` with a cleared frame, and
  re-registration renders a fresh identical frame. Direct
  `qw_pdf_raster_graphics_display` remains the comparison/reference entry.

## Unreleased - standalone Graphics display-list consumer

- With `QUIREWISE_PDF_SDK_USE_GRAPHICS=ON`, added public
  `quirewise/pdf_raster/pdf_raster_graphics.h`:
  `qw_pdf_raster_graphics_target_init()` and
  `qw_pdf_raster_graphics_display()`. A finished `QgrDisplayList` can be
  rendered to a caller-sized top-down RGBA8 image without a PDF view,
  document or PDF display list; the caller supplies scale/origin/background/
  pixel budget. This reuses the existing Graphics replay primitives, while
  the PDF route keeps its legacy op accounting/fallback. Shared export
  lists are generated with the two names only when Graphics is ON.
- `pdf_raster_graphics_standalone_test` (347 checks) covers direct Graphics
  construction, exact pixels, applied command count, caller ownership after
  source destruction, an owned RGB image resource rendering exact pixels
  after its Graphics owner is destroyed, 50% alpha compositing, clipping in
  caller coordinates, requested cancellation releasing allocation with
  zeroed output, budget/argument rejection and zeroed failure output. It also
  takes a real PDF-produced Graphics list through the public standalone entry
  and compares its pixels byte-for-byte with the legacy PDF Raster route.
  An independently built axial red-to-blue gradient resource is also rendered
  through a clip, checking the sampled endpoint colors on both sides. A radial
  red-to-blue gradient checks a near-center warm pixel and an extended blue
  corner through the same caller-coordinate path. A multiply blend state
  snapshots red background plus green rectangle to opaque black. A luminosity
  soft-mask scope with a black left-half mask preserves blue there while red
  paint remains on the unmasked right half. A 50% fill-alpha isolated group
  containing opaque red composites over blue to purple using its snapshotted
  starting alpha. A transparent caller background exposes premultiplied RGBA:
  50% red yields approximately `128,0,0,128`; the new public header documents
  this buffer convention. Oversized paint (-10,-10,40,40) and a rectangle
  extending beyond the target edge stay within bounds; a 2x1 red/blue RGB
  image stretched to 8x8 uses integer nearest-neighbour replication (4 red
  columns followed by 4 blue columns), with no interpolated midpoint. A
  two-triangle Gouraud mesh with red left and blue right vertices produces
  red/blue edges and a purple interior through the same standalone entry.
  Opaque pure-channel red-backdrop/green-source pairs cover screen, darken,
  lighten, hard-light, overlay, soft-light, difference and exclusion in
  addition to normal, multiply, color-dodge and color-burn (all 12
  separable modes). Dodge returns zero when the backdrop channel is zero;
  burn returns one when the backdrop channel is one. Quirewise::Color now
  implements those PDF/W3C endpoint branches (fixing `0/(0)` leakage) and
  the non-Color Raster fallback mirrors them without changing midtones.
  Non-separable probes now cover hue, saturation, color and luminosity too
  (all 16 modes). They exposed a wrong minimum-channel index in `SetSat`
  when red exceeded green; initializing from all three channels fixes hue
  green=(0,130,0), saturation red=(255,0,0), color green=(0,130,0) and
  luminosity pink=(255,106,106) on a red/green opaque pair.
  A second mixed-midtone backdrop/source pair `(0.8,0.4,0.2)` /
  `(0.1,0.7,0.6)` checks the quantized opaque RGBA pixel for all 16 modes
  against the independent Python W3C/PDF reference, through the public
  standalone entry. The complete 347-check suite also passes in a Windows
  `QUIREWISE_PDF_SDK_USE_COLOR=OFF` build, exercising Raster's internal
  blend/quantisation fallback rather than `Quirewise::Color` (the extended
  scope/group tests are independent of the blend backend). The mid-render
  cancellation test also passes in that configuration.
  Two nested isolated groups with saved alpha 0.5 each composite opaque red
  over blue to an effective quarter-strength red, verifying group-stack
  alpha multiplication without blending recursion. Explicit save/green/
  restore/fill recovers red state, and a closed move/line/close path triangle
  fills its interior red while leaving the exterior white. A 2-unit red line
  stroke renders opaque at its centre with distant pixels white, and a
  closed cubic-curve boundary fills opaque blue inside with white exterior.
  A non-isolated knockout group with translucent red then green overlapping
  paints discards the earlier red contribution and leaves half-green over
  the blue page (teal), distinguishing knockout from normal accumulation.
  Alpha-mode soft masks start fully transparent; painting white only the
  right half enables red paint there while the unpainted left stays blue.
  Nested luminosity soft masks create a centre window: the inner mask blocks
  only the centre when the outer mask is blackened, leaving red paint visible
  in the window while the surrounding blue page remains masked.
  A mixed-colour source at 50% alpha over opaque white checks the quantized
  premultiplied composite for all 16 blend modes (normal uses the existing
  normal fast-path quantization, yielding (140,216,203); other modes match
  the reference (140,217,204) and higher-luminance values exactly).
  The same translucent source over opaque black adds low-end coverage for
  every mode; normal fast path yields (13,89,76) versus continuous
  (13,90,77), while all other modes match their reference bytes exactly.
  Admission limits are inclusive: max_pixels=64 accepts the 8x8 target and
  yields 256 bytes, while a malformed target struct_size is rejected without
  producing output.
  The same 50% mixed-colour source over a fully transparent target checks
  premultiplied RGB and alpha=128 for all 16 modes; resulting RGB bytes match
  the opaque-black-backdrop matrix while alpha remains the source coverage.
  Borrowed axial-gradient resource metadata uses the same public replay and
  preserves red-to-blue endpoint pixels.
  A caller-owned three-stop array (red/green/blue) borrowed into the list
  drives interpolation: sampled left/middle/right pixels are approximately
  (223,32,0), (0,223,32), (0,32,223), proving the backing stop array is read
  through the render lifetime rather than copied at admission.
  Borrowed Gouraud vertex/triangle arrays likewise render through the public
  entry with red/blue edges and purple interior interpolation.
  A finished command-less Graphics list succeeds and fills the whole 8x8
  target with the caller background (opaque white), with zero applied ops.
  A finite negative origin `origin_x=-2, origin_y=2` pans a caller rectangle
  into the 4x4 target: outside stays white and the visible red area maps to
  the expected top-right pixels.
- `pdf_raster_graphics_png_source_test` (10 checks) adds a second real page
  source: Quirewise::Png decodes a real 24x16 interlaced PNG, the test
  borrows its RGB samples into the same `QgrDisplayList` type produced by PDF
  Render, and the public standalone Raster entry renders it at 1:1. All 384
  output RGBA pixels equal the decoded RGB page with opaque alpha. This is a
  real image-page producer, not a Render-owned dispatcher or performance
  claim. The test also builds/runs against the Linux shared Raster library
  (resolving `Quirewise::Png` explicitly when not already a target).
  A scale-2 target renders the same real PNG page to 48x32 and checks all
  1536 output pixels against nearest-neighbour 2x2 replication of the RGB
  samples.
  Existing 24-fixture PDF Graphics route test remains passing. Scope is a
  standalone Graphics consumer, not a second non-PDF page producer or a
  Render-owned dispatcher; text/pattern/eviction remain open.
- `pdf_raster_graphics_cancel_test` (11 checks) starts a worker rendering
  3000 full-page 1024x1024 fills, waits until the worker entered the
  cancellation scope, then requests cancellation from the controlling thread.
  The worker returns `ERR_CANCELLED` and releases its allocation with a
  zeroed output image. The same test builds with Win32 threads on MinGW and
  pthreads on Linux. It also renders one immutable 128x128 Graphics list on
  two concurrent threads and compares both owned outputs pixel-for-pixel.

## Unreleased - optional document scope for the decoded-image cache

- Added `qw_pdf_raster_image_cache_set_document_bound(int enabled)` (Raster
  shared exports 20→21; `.map`/`.def` updated) and two trailing fields in
  `QwPdfRasterImageCacheStats`: `uint64_t document_changes` (document-bound
  mode: drops caused by a document change) and `int document_bound`.
  Default (0) keeps content-addressed entries reusable across documents on
  the same thread. With 1, entries belong to the document that stored them:
  `qw_image_decode_acquire` passes `ctx->doc` and the store observes the
  handle, page count, arena high-water mark and lock state exactly like the
  glyph cache; a different/changed document clears the store and counts
  `document_changes`. Toggling the mode calls the existing release path
  (drops this thread's store, counts `clears`). `reset_stats` preserves the
  mode. `QwImageDecodeStats` gained the matching internal fields; pixels,
  codec handling, LRU/budget behaviour and thread-local ownership unchanged.
- Tests: `pdf_raster_image_cache_api_test` 15→26 checks (+11: fresh mode is
  off; enabling reports it after reset with zero entries; first bounded
  render stores for its document; same document hits; second handle to the
  same fixture opens; rendering it drops entries with
  `document_changes==1` and decodes/stores once more; its repeat hits;
  switching back is `document_changes==2`; disabling clears and reports 0;
  content-addressed mode stores without binding; then the other document
  hits that entry with `document_changes` still 2). Linux all-on static
  83/83, all-on shared 66/66, default-off 81/81; ASan+UBSan+LSan selected
  6/6; nm shows 21 `qw_pdf_raster_*` exports; Windows SDK all-on 124/124,
  default 122/122, all-on shared 100/100, DLL export confirmed; no build
  warnings.

## Unreleased - configurable glyph-cache budget

- Added `qw_pdf_raster_glyph_cache_set_budget(size_t)` (Raster shared
  exports 19→20; `.map`/`.def` updated): per-thread glyph-cache payload
  budget. Zero restores the default 4 MiB; any other value is reported by
  `QwPdfRasterGlyphCacheStats.budget_bytes` and applied immediately.
  Shrinking evicts cached outline/mask blocks in slot order until
  `sizeof(store)+bytes <= budget`, counted as evictions; a budget below the
  store bookkeeping makes later stores fail as budget denials while
  rendering continues. `reset_stats` now preserves the configured budget.
  Pixels, cache lifetime and glyph selection are unchanged.
- Tests: `pdf_raster_glyph_cache_api_test` 15→20 checks (default budget
  after reset_stats, `set_budget(1)` reports the budget and evicts entries,
  a one-byte budget still renders identical pixels and increments
  `budget_denials`, zero restores 4 MiB, the restored budget caches glyphs
  again). SDK suites 83/83, 66/66, 81/81; ASan+UBSan+LSan selected 6/6; no
  build warnings.

## Unreleased - public glyph-cache controls

- Added public per-thread glyph outline/coverage cache observation and
  controls: `QwPdfRasterGlyphCacheStats` and
  `qw_pdf_raster_glyph_cache_set_enabled`, `_enabled`, `_clear`,
  `_reset_stats`, `_stats` (5 new shared exports, total 19). The cache is
  still fixed at a 4 MiB payload budget and scoped to the current document
  and thread; reset_stats keeps enabled state and entries; no pixels change.
- New public-header-only test `pdf_raster_glyph_cache_api_test` (15 checks):
  default stats/budget, bad output pointers, cold/warm parse and hit
  counters, document switch invalidation counter, clear, disabled mode
  (per-draw parses, no hits/stores, identical pixels), reset_stats keeping
  state. Added to static/shared/default suites (83/83, 66/66, 81/81) and
  run under ASan+UBSan+LSan.

## 0.56.0 - 2026-12-11

- Deterministic mutation fuzz smoke test (pdf_raster_fuzz_smoke): 60 runs
  per seed for alpha-fill/bezier-circle/image-icc-mab, driving open,
  bounded rasterization and thumbnailing. Passes after the view-side
  image-size guard (0.58.0); counts are printed per seed.


## 0.55.0 - 2026-12-11

- ICC mBA A-curve fixture: the inverted input tables swap the CMYK 0/255
  corners (black/green), proving the lut8Type input-curve path
  (61 raster fixtures).


## 0.54.0 - 2026-12-11

- ICC RGB mAB fixture: white maps to black through the CLUT and the 3x3
  matrix rotates the green PCS corner into red (60 raster fixtures).


## 0.52.0 - 2026-12-11

- ICC mAB/mBA fixtures now use a green CLUT corner (proving the colour
  conversion) and add an A-curve fixture whose CMYK 0/255 swap corners
  (58 raster fixtures).


## 0.51.0 - 2026-12-11

- ICC mBA coverage: image-icc-mba maps the white CLUT corner to white
  and the rest to black through a lut8Type CMYK profile (57 raster
  fixtures).


## 0.50.0 - 2026-12-11

- ICC mAB coverage: image-icc-mab maps the white CLUT corner to white
  and the rest to black through a lut16Type CMYK profile (56 raster
  fixtures).


## 0.49.0 - 2026-12-11

- ICC mft1 coverage: image-icc-mft1 maps a CMYK LUT8 white corner to
  white and the rest to black (55 raster fixtures).


## 0.48.0 - 2026-12-11

- CalGray coverage: image-calgray maps 0 to black, 128 to ~219 with
  gamma 0.5 and 255 to white (54 raster fixtures).


## 0.47.0 - 2026-12-11

- ICC Lab coverage: image-icc-lab maps CMYK 0 to white and CMYK 255 to
  black through a PCS-Lab mft2 A2B0 table (53 raster fixtures).


## 0.46.0 - 2026-12-11

- CalRGB coverage: image-calrgb checks a saturated red stays red and neutral 128 becomes 188 (52 raster fixtures).


## 0.45.0 - 2026-12-11

- ICC gray coverage: image-icc-gray maps 0 to black, 128 to ~187 and 255 to white through a gamma-1 kTRC (51 raster fixtures).


## 0.44.0 - 2026-12-11

- ICC CMYK coverage: the image-icc-cmyk fixture maps CMYK 0 to white and CMYK 255 to black through an mft2 A2B0 CLUT (50 raster fixtures).


## 0.43.0 - 2026-12-11

- Lab colour space coverage: neutral L=50 renders as mid grey and L=100
  as white via the image-lab fixture (49 raster fixtures).


## 0.42.0 - 2026-12-11

- OCG inside soft-mask groups and tiling patterns: hidden BDC content is
  suppressed there too. Adds ocg-softmask and ocg-pattern fixtures
  (48 raster fixtures).


## 0.41.0 - 2026-12-11

- OCG object coverage.

- Adds an ocg-objects fixture: an OFF image XObject is skipped while the
  visible one paints (46 raster fixtures).

## 0.40.0 - 2026-12-11

- OCG coverage.

- Adds an ocg-hidden fixture: an OFF layer is not painted while the rest of
  the page still renders (45 raster fixtures).

## 0.39.0 - 2026-12-11

- Image /Decode and mirroring.

- Sampling applies entry->decode per component and mirrors x/y for negative
  placement CTMs. Adds an image-decode-flip fixture (44 raster fixtures).

## 0.38.0 - 2026-12-11

- JP2 alpha with /SMask: an RGBA JPX image whose stream also carries a
  soft mask combines both alphas in the render path. Adds a fixture whose
  quadrants cover opaque/translucent x masked/unmasked (43 raster
  fixtures). /Decode and flip remain extraction-side only for now.


## 0.37.0 - 2026-12-11

- R5 text layer coverage: text-lines fixture asserts combined text runs plus
  per-character quad runs and distinct visual line ids (view test), with raster
  and render goldens.

## 0.36.0 - 2026-12-10

- Rotated pages: extents follow the rotated page and the viewport is
  rotated with it. Tests check a 90 degree page moves its top-left square
  to the top-right, and annotations with /Matrix keep their placement on
  rotated pages (41 raster fixtures).


## 0.35.0 - 2026-12-10

- R13 annotation subtype coverage: adds Text, FreeText (embedded font),
  Highlight (multiply blend) and Ink appearances; tests assert icon colour,
  multiply highlight, glyph pixels and ink strokes (38 raster fixtures).


## 0.34.0 - 2026-12-10

- R17 combination coverage: a crop-box page with an isolated transparency
  group, a luminosity soft mask and a viewport is rendered three ways.
  Tests assert the viewport equals the corresponding full-page crop, the
  thumbnail keeps the 16:10 aspect, and allow_truncated stops at the
  pixel budget (37 raster fixtures).


## 0.33.0 - 2026-12-10

- R16 thumbnail entry point: qw_pdf_raster_thumbnail() fits a page inside
  max_width x max_height device pixels, never upscaling beyond the
  configured scale (ABI 3). Test covers a 10x10 box and a large box.


## 0.32.0 - 2026-12-10

- JP2 alpha: RGBA32 JPX images sample their alpha byte into coverage, so
  translucent JPEG 2000 images composite over the backdrop. Adds an
  image-jpx-alpha fixture (opaque red, half-alpha red, opaque black,
  half-alpha black quadrants; 36 raster fixtures).


## 0.31.0 - 2026-12-10

- Type3 invisible-mode coverage: adds a Tr 3 Type3 fixture whose glyph is
  not painted; test and golden verify a blank page (35 raster fixtures).


## 0.30.0 - 2026-12-10

- Knockout groups (/K true): each top-level paint operation (fill,
  stroke, image, text) is drawn into a cleared layer and then composited
  over the group's backdrop, replacing earlier elements where it paints.
  Adds a knockout fixture whose red element is removed by the later blue
  one (34 raster fixtures).


## 0.29.0 - 2026-12-10

- Transparency groups: GROUP_BEGIN redirects drawing into an RGBA buffer
  (transparent when isolated, a copy of the backdrop otherwise) and
  GROUP_END composites it with source-over. Adds isolated and plain group
  fixtures whose composites differ; /K knockout is parsed but not yet
  honoured (33 raster fixtures).


## 0.28.0 - 2026-12-10

- Adds an /ICCBased RGB fixture with a generated matrix/TRC profile: a
  linear (gamma 1.0) sRGB-primaries profile converts (128,64,32) to
  (188,137,99); test asserts the converted channels. Adds a form-image
  fixture confirming scope images already resolve (31 raster fixtures).


## 0.27.0 - 2026-12-10

- Soft-mask scope coverage: adds a form-softmask fixture whose form applies
  a luminosity mask to a red fill; test and golden verify the 50% blend
  (29 raster fixtures).


## 0.26.0 - 2026-12-10

- Text rendering modes: fill (0/4), stroke (1/5), fill+stroke (2/6),
  invisible (3) and clip (4/5/6/7). Clip modes accumulate a union mask
  over the glyphs and intersect the current clip once (coverage 255).
  Adds a text-modes fixture, test and golden (28 raster fixtures).


## 0.25.0 - 2026-12-10

- Annotation appearance coverage: adds an /AP fixture with a red border and
  embedded-font text; test and golden verify the appearance pipeline and
  its /BBox clip (27 raster fixtures).


## 0.24.0 - 2026-12-10

- Text drawing consumes the display-list font and glyph tables: one code
  path for TrueType/CFF/Type0, no page-resource lookups, and text inside
  form XObjects with embedded fonts now renders. The text code shrinks by
  ~460 lines. Adds a form-text fixture, test and golden (26 raster
  fixtures).


## 0.23.0 - 2026-12-10

- Type3 glyph coverage: adds a Type3 fixture whose CharProc paints a unit
  square; test and golden verify placement (25 raster fixtures).


## 0.22.0 - 2026-12-10

- Coverage for expanded /Indexed palettes and raw CMYK images: adds the
  image-indexed8, image-raw-cmyk and image-cmyk-jpeg fixtures with tests and
  goldens (24 raster fixtures).


## 0.21.0 - 2026-12-10

- Text masks are bounded: each glyph reuses one page-sized mask buffer and
  only clears, rasterises and blends the rows inside the glyph's device
  bounding box. A 595x842 page with 400 glyphs rasterises in ~17 ms warm
  with unchanged goldens.


## 0.20.0 - 2026-12-10

- Performance: page fonts are fetched once per page (cached decoded
  FontFile programs, up to 8 fonts, with slot reuse beyond that). A 400
  text-run TrueType page drops from ~540 ms to ~20 ms (warm) on the
  development machine, with unchanged output. Adds a repeated-text
  fixture, test and golden (21 raster fixtures).


## 0.19.0 - 2026-12-10

- Image /SMask is sampled together with the image and scales coverage, so
  masked images no longer paint their transparent areas. Adds an image
  mask fixture, test and golden (20 raster fixtures).


## 0.18.0 - 2026-12-10

- Type0 + CFF: CIDFontType0C descendants resolve two-byte codes through
  the CFF charset (CID -> GID) and fill the flattened charstring. Adds a
  Type0/CFF fixture, test and golden (19 raster fixtures).


## 0.17.0 - 2026-12-10

- CFF text resolves glyphs by the PDF encoding's glyph name (the
  /Differences name or the base encoding's Adobe name) before falling
  back to the ASCII-name table. Goldens unchanged (18 raster fixtures).


## 0.16.0 - 2026-12-10

- Simple-font text now maps codes through the PDF encoding before the
  cmap lookup, so /Differences and WinAnsi/MacRoman high codes select the
  right glyphs. Adds a /Differences fixture, test and golden (18 raster
  fixtures).


## 0.15.0 - 2026-12-10

- Soft masks now participate in the graphics state: q/Q keeps a
  reference-counted mask and restores it, so painting after Q is no
  longer masked. Blend coverage also accumulates into the alpha channel,
  which Alpha masks read. The soft-mask fixture exercises the Q restore;
  goldens updated.


## 0.14.0 - 2026-12-10

- Soft masks: mask op ranges render into a separate luminance/alpha
  buffer and scale subsequent coverage. Adds a soft-mask fixture, test and
  golden (17 raster fixtures).


## 0.13.0 - 2026-12-10

- Type0/Identity-H text: raw two-byte codes map through CIDToGIDMap to
  TrueType glyphs and advance from /W//DW. Adds a Type0 fixture, test and
  golden (16 raster fixtures).


## 0.12.0 - 2026-12-10

- Text advances now come from the PDF font widths through
  qw_pdf_view_font_advance() (simple /Widths and Type0 /W//DW), with
  hmtx as the fallback for TrueType and 0.5 em for CFF. Goldens updated.


## 0.11.0 - 2026-12-09

- CFF text: when the page font is CFF, TEXT maps ASCII codes to glyph
  names, resolves them through the CFF charset, takes the flattened
  charstring outline and fills it with the font matrix scale. Adds a CFF
  fixture, test and golden (15 raster fixtures).


## 0.10.0 - 2026-12-09

- TrueType text: TEXT ops now fill glyph outlines (quadratic curves
  flattened, text and CTM matrices applied, cmap code->GID, hmtx
  advances) in the text colour. CFF outlines remain skipped. Adds a
  TrueType fixture, test and golden (14 raster fixtures).


## 0.9.0 - 2026-12-09

- Blend modes are applied: Normal/Multiply/Screen/Overlay/Darken/Lighten/
  ColorDodge/ColorBurn/HardLight/SoftLight/Difference/Exclusion plus the
  non-separable Hue/Saturation/Color/Luminosity, composited with constant
  alpha. Adds a multiply fixture, test and golden (12 raster fixtures).


## 0.8.0 - 2026-12-09

- Constant transparency: fill/stroke alpha ops blend with the background
  (fills, images, shading, strokes), saved/restored with q/Q; blend mode
  is tracked but not applied yet. Adds an alpha fixture, tests and
  goldens (11 raster fixtures).


## 0.7.0 - 2026-12-09

- Viewport rendering (R17): options.has_viewport + viewport_* render exactly
  a page-space rectangle, which also covers low-DPI thumbnails (R16).
- Budget truncation: with allow_truncated the extent keeps the full width and
  clips rows to the budget, and QwPdfRasterImage.truncated reports it. ABI 2
  (options/image structs grew).


## 0.6.0 - 2026-12-09

- Strokes: STROKE draws every path segment with the current line width
  (distance field, round caps/joins via segment endpoints) and stroke colour.
  Adds a stroke fixture, test and golden (10 raster fixtures).


## 0.5.0 - 2026-12-09

- JPEG 2000 images: image/jp2 payloads are decoded with quirewise-jp2
  (RGB24 or GRAY8) and sampled like other images. Adds a JPX fixture, test
  and golden (9 raster fixtures).


## 0.4.0 - 2026-12-09

- Radial shadings (SHADING_RADIAL) are filled by solving the two-circle
  parameter per pixel, honouring extend flags and the ramp stops.
- Gouraud meshes (MESH_GOURAUD) are filled triangle by triangle with
  barycentric colour interpolation and clip coverage. Adds fixtures, tests
  and goldens (8 raster fixtures).


## 0.3.0 - 2026-12-09

- JPEG images: `image/jpeg` payloads are decoded with quirewise-jpeg and
  sampled like raw images, so DCT images from real PDFs now render. Adds a
  fixture, unit test and golden.


## 0.2.0 - 2026-12-09

- Image drawing for raw samples: 8-bit gray/RGB/CMYK Image XObjects and
  inline images are placed through the unit-square CTM with nearest sampling
  and clip coverage. Encoded JPEG/JP2 payloads still count as skipped.


## 0.1.1 - 2026-12-09

- Structural pixel golden: pdfrasterdump + pdf_raster_golden.py with tolerant
  comparison; SET_TRANSFORM counts as applied rather than skipped.

## 0.1.0 - 2026-12-09

- First cut of the RGBA8 rasterizer: path fills (non-zero / even-odd), adaptive
  curve flattening, rectangular clip masks, graphics state (q/Q, fill colour),
  axial gradients with ramp stops, CropBox extent, pixel budget and the locked
  document error. Text, images, strokes, radial/mesh shadings are counted as
  skipped for now. ABI 1.
