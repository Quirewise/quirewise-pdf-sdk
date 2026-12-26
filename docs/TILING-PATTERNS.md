# Tiling patterns in the PDF SDK

This behavior applies to the development tree. The published 0.65.0
release predates this change. No public structure layout changes are required.

## Reading a display list

Check `pattern_count` before reading a fill or stroke's `pattern_index`.
When the table is empty, solid paints can carry the historical value zero.
With a table, -1 means solid paint and a nonnegative index selects a
zero-based table entry. Fill and stroke selections are independent and
follow graphics state saves and restores.

Each entry describes a cell in pattern space. Its half-open operation range
`[first_op, first_op + op_count)` is a definition in the shared operation
array. Skip it during page playback, even if no paint references it.
A selected pattern can be recorded without being supported by the CPU
rasterizer. For instance, an uncolored cell can record the caller's color.

## CPU rasterization

Page fills support colored tiling patterns (PatternType 1, PaintType 1)
with non-overlapping cells. Each cell can paint opaque, solid rectangles,
one rectangle per fill. Later rectangles cover earlier ones. The step on
each axis may be positive or negative. Its magnitude must be at least the
corresponding positive bounding box extent. Transforms must be invertible.

The rasterizer maps each device pixel center back through the paint and
pattern transforms, folds the coordinates relative to the cell origin,
and tests the bounding box and rectangles. Right and top edges are
exclusive. Gaps leave the background unchanged. The enclosing path coverage,
clip and fill opacity still apply. Cell interiors use point sampling.

Pattern strokes, uncolored fills, overlapping cells, nested patterns and
unsupported cell drawing commands such as text are outside this subset.
Unsupported playback fails without returning a partial image. A cell is
limited to 1,024 operations and 256 rectangles. Each fill charges the cell
operation count plus its device bounding area times the rectangle count
against a shared page limit of 268,435,456 work units. Resource exhaustion
and cancellation have distinct error statuses.

## Graphics / Render / Raster route

With the optional Graphics route enabled, the PDF adapter builds one
`QgrPatternResource` per `QwPdfRenderPattern`: the definition range becomes an
owned tile sub-list, page commands skip those ranges, and selected pattern
fills/strokes become `FILL_PATTERN`/`STROKE_PATTERN` commands. Render
preflights pattern descriptors, non-overlapping steps, cycles, nesting depth
and structural work before dispatching `draw_pattern` to the Raster backend.

The Raster backend supports two paths:

- Colored opaque-rectangle fills that match the legacy CPU subset use the
  same point-sampled coordinate folding, bbox gap, later-rectangle precedence,
  path coverage, clip and opacity semantics. `ocg-pattern.pdf` and the
  synthetic positive/negative-step, phase, clipping and tile-bbox cases are
  byte-identical with legacy CPU.
- Other accepted tiles (for example uncolored fills and colored strokes) render
  their tile sub-list into a transparent device layer through the same
  Render/Raster path and composite through the current fill/stroke path mask,
  clip and alpha/blend state. Tests cover uncolored fill and colored stroke.
- Legacy embedded-TrueType text in a tile is converted to a Graphics glyph run
  and replayed in the tile layer with default-on text replay; the new test
  compares every tiled cell with a legacy CPU reference page and passes.
- PDF pattern definitions may nest: the producer allows up to the pattern
  depth limit (8), outer entries own nested inner entries in their range, and
  the selected index is captured before inner definitions are appended. The
  adapter recursively builds direct-child pattern resources for each list
  and skips each child's definition range. Render/Raster replay the nested
  tiles recursively; a self-referential pattern fails closed with
  RESOURCE_LIMIT at the depth limit.
- Type3 fonts selected inside a pattern are resolved in the active resource
  scope (new `qw_pdf_view_*_in_scope` view helpers). Their CharProcs are
  interpreted directly into the pattern tile's op range, so pattern-local
  Type3 text becomes ordinary tile geometry and is accepted without depending
  on the layout/TrueType text replay switch.

Pattern work above the backend structural budget returns RESOURCE_LIMIT;
invalid/overlapping steps, unfinished borrowed content, cycles and excessive
depth return UNSUPPORTED. An UNSUPPORTED page falls back to the legacy CPU
executor as a whole; when the legacy executor also rejects it (for example a
zero or overlapping step) the page API returns UNSUPPORTED without a partial
image. Type3 CharProcs still lack a portable outline record in the display
list, but pattern-local Type3 text is emitted as direct CharProc geometry by
the producer and is covered by the product pattern test.

## Checking a build

With testing enabled, run the following from the SDK build directory.

```sh
ctest --output-on-failure -R '^quirewise_pdf_(render_pattern|raster_pattern|raster_graphics_pattern|raster_layers)_test$'
```

In a static build with the optional Graphics adapter enabled, also run
the conversion and whole-page fallback tests.

```sh
ctest --output-on-failure -R '^quirewise_pdf_(render_graphics_bridge|raster_graphics|raster_graphics_fallback_observe)_test$'
```
