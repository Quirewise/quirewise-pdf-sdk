# Changelog

## 0.65.0

Control per-thread image and glyph cache budgets and collect hit, eviction and memory statistics from C. Decoded JPEG, JP2 and JBIG2 images can be reused by content or confined to a document. The optional Graphics replay path is disabled by default.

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
