import 'dart:io';
import 'dart:typed_data';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

import 'region_fixtures.dart';

/// (r, g, b, a) at a pixel; bounds are asserted by the caller.
(int, int, int, int) rgbaAt(Raster raster, int x, int y) {
  final i = (y * raster.width + x) * 4;
  return (
    raster.rgba[i],
    raster.rgba[i + 1],
    raster.rgba[i + 2],
    raster.rgba[i + 3],
  );
}

bool bytesEqual(Uint8List a, Uint8List b) {
  if (a.length != b.length) return false;
  for (var i = 0; i < a.length; i++) {
    if (a[i] != b[i]) return false;
  }
  return true;
}

int diffCount(Uint8List a, Uint8List b) {
  if (a.length != b.length) return -1;
  var n = 0;
  for (var i = 0; i < a.length; i++) {
    if (a[i] != b[i]) n++;
  }
  return n;
}

/// Crop of [full] at (left, top) with the dimensions of [region].
bool regionEqualsCrop(Raster region, Raster full, int left, int top) {
  if (left < 0 ||
      top < 0 ||
      left + region.width > full.width ||
      top + region.height > full.height) {
    return false;
  }
  for (var row = 0; row < region.height; row++) {
    final a = row * region.width * 4;
    final b = ((top + row) * full.width + left) * 4;
    for (var i = 0; i < region.width * 4; i++) {
      if (region.rgba[a + i] != full.rgba[b + i]) return false;
    }
  }
  return true;
}

void expectColour(
  Raster raster,
  int x,
  int y,
  double r,
  double g,
  double b, {
  String? reason,
}) {
  final p = rgbaAt(raster, x, y);
  expect(p.$4, 255, reason: '${reason ?? ''} alpha at ($x,$y)');
  expect(
    (p.$1 - r * 255).abs(),
    lessThanOrEqualTo(40),
    reason: '${reason ?? ''} red at ($x,$y): $p',
  );
  expect(
    (p.$2 - g * 255).abs(),
    lessThanOrEqualTo(40),
    reason: '${reason ?? ''} green at ($x,$y): $p',
  );
  expect(
    (p.$3 - b * 255).abs(),
    lessThanOrEqualTo(40),
    reason: '${reason ?? ''} blue at ($x,$y): $p',
  );
}

void main() {
  final bindings = QuirewiseBindings.tryLoad();
  final supported = bindings != null && bindings.supportsRasterRegion;
  final skipReason = bindings == null
      ? 'needs quirewise DLL (QUIREWISE_DLL)'
      : 'needs quirewise DLL with qwv_raster_page_ex';

  late Directory dir;
  late Map<String, String> fixtures;

  setUpAll(() {
    dir = Directory.systemTemp.createTempSync('qw-u04-region-');
    fixtures = writeFixtures(dir);
  });

  tearDownAll(() {
    if (dir.existsSync()) dir.deleteSync(recursive: true);
  });

  /// Stitches top-down display bands and returns the concatenated RGBA bytes.
  Future<Uint8List> stitchBands(
    QuirewiseDocumentSource source,
    List<List<double>> bands, {
    required double scale,
  }) async {
    final parts = <Uint8List>[];
    var total = 0;
    for (final band in bands) {
      final w = (band[2] * scale).round();
      final h = (band[3] * scale).round();
      final raster = await source.rasterize(
        RasterRequest(
          page: 0,
          scale: 1, // output box wins; must be ignored
          outWidth: w,
          outHeight: h,
          x: band[0],
          y: band[1],
          width: band[2],
          height: band[3],
        ),
      );
      expect(raster.width, w, reason: 'band ${band[0]},${band[1]} width');
      expect(raster.height, h, reason: 'band ${band[0]},${band[1]} height');
      parts.add(raster.rgba);
      total += raster.rgba.length;
    }
    final stitched = Uint8List(total);
    var offset = 0;
    for (final part in parts) {
      stitched.setRange(offset, offset + part.length, part);
      offset += part.length;
    }
    return stitched;
  }

  group('U04 区域渲染与分带', () {
    test(
      'capability probe keeps ABI 2 and advertises raster ABI >= 3',
      () {
        expect(bindings, isNotNull);
        expect(bindings!.abiVersion(), 2);
        expect(bindings.rasterAbiVersion, greaterThanOrEqualTo(3));
        expect(bindings.supportsRasterRegion, isTrue);
      },
      skip: supported ? false : skipReason,
    );

    test(
      'page geometry: CropBox offset, rotation and UserUnit scaled once',
      () async {
        final source = QuirewiseDocumentSource();
        try {
          await source.open(fixtures['userunit2-rot0.pdf']!);
          var page = await source.pageInfo(0);
          expect(page.width, 200);
          expect(page.height, 100);
          expect(page.rotation, 0);
          await source.close();

          await source.open(fixtures['userunit2-rot90.pdf']!);
          page = await source.pageInfo(0);
          expect(page.width, 100);
          expect(page.height, 200);
          expect(page.rotation, 90);
          await source.close();

          await source.open(fixtures['coords-rot180.pdf']!);
          page = await source.pageInfo(0);
          expect(page.width, 200);
          expect(page.height, 300);
          expect(page.rotation, 180);
          await source.close();

          await source.open(fixtures['coords-rot270.pdf']!);
          page = await source.pageInfo(0);
          expect(page.width, 300);
          expect(page.height, 200);
          expect(page.rotation, 270);
        } finally {
          await source.close();
        }
      },
      skip: supported ? false : skipReason,
    );

    test(
      'full page maps blocks for all rotations and both UserUnits',
      () async {
        final source = QuirewiseDocumentSource();
        try {
          for (final rotate in [0, 90, 180, 270]) {
            await source.open(fixtures['coords-rot$rotate.pdf']!);
            final info = await source.pageInfo(0);
            final full = await source.rasterize(
              RasterRequest(
                page: 0,
                scale: 2.0,
                outWidth: (info.width * 2).round(),
                outHeight: (info.height * 2).round(),
              ),
            );
            expect(full.width, (info.width * 2).round());
            expect(full.height, (info.height * 2).round());
            expect(full.truncated, isFalse);
            for (final block in coordsBlocks) {
              final rect = displayRect(
                crop: [20, 30, 220, 330],
                rotate: rotate,
                userRect: [block.$5, block.$6, block.$7, block.$8],
              );
              final x = ((rect[0] + rect[2]) * 1.0).round();
              final y = ((rect[1] + rect[3]) * 1.0).round();
              expectColour(
                full,
                x,
                y,
                block.$2,
                block.$3,
                block.$4,
                reason: 'coords rot$rotate ${block.$1}',
              );
            }
            await source.close();
          }

          for (final rotate in [0, 90, 180, 270]) {
            await source.open(fixtures['userunit2-rot$rotate.pdf']!);
            final info = await source.pageInfo(0);
            expect(info.width, rotate == 90 || rotate == 270 ? 100 : 200);
            expect(info.height, rotate == 90 || rotate == 270 ? 200 : 100);
            final full = await source.rasterize(
              RasterRequest(
                page: 0,
                scale: 2.0,
                outWidth: (info.width * 2).round(),
                outHeight: (info.height * 2).round(),
              ),
            );
            expect(full.width, (info.width * 2).round());
            expect(full.height, (info.height * 2).round());
            for (final block in userUnit2Blocks) {
              final rect = displayRect(
                crop: [10, 20, 110, 70],
                rotate: rotate,
                userUnit: 2,
                userRect: [block.$5, block.$6, block.$7, block.$8],
              );
              final x = ((rect[0] + rect[2]) * 1.0).round();
              final y = ((rect[1] + rect[3]) * 1.0).round();
              expectColour(
                full,
                x,
                y,
                block.$2,
                block.$3,
                block.$4,
                reason: 'userunit2 rot$rotate ${block.$1}',
              );
            }
            await source.close();
          }
        } finally {
          await source.close();
        }
      },
      skip: supported ? false : skipReason,
    );

    test(
      'display quadrants stitch to the full page for all rotations and UserUnit',
      () async {
        final source = QuirewiseDocumentSource();
        try {
          final cases = <(String, List<double>, double)>[
            for (final rotate in [0, 90, 180, 270])
              ('coords-rot$rotate.pdf', [20, 30, 220, 330], 1),
            for (final rotate in [0, 90, 180, 270])
              ('userunit2-rot$rotate.pdf', [10, 20, 110, 70], 2),
          ];
          for (final c in cases) {
            final name = c.$1;
            await source.open(fixtures[name]!);
            final info = await source.pageInfo(0);
            final full = await source.rasterize(
              RasterRequest(
                page: 0,
                scale: 1,
                outWidth: (info.width * 2).round(),
                outHeight: (info.height * 2).round(),
              ),
            );
            final halfW = info.width / 2;
            final halfH = info.height / 2;
            final stitched = Uint8List(full.rgba.length);
            final quads = <List<Raster>>[];
            for (var qy = 0; qy < 2; qy++) {
              quads.add(<Raster>[]);
              for (var qx = 0; qx < 2; qx++) {
                final region = await source.rasterize(
                  RasterRequest(
                    page: 0,
                    scale: 1, // ignored: the output box wins
                    outWidth: (halfW * 2).round(),
                    outHeight: (halfH * 2).round(),
                    x: qx * halfW,
                    y: qy * halfH,
                    width: halfW,
                    height: halfH,
                  ),
                );
                expect(region.width, (halfW * 2).round());
                expect(region.height, (halfH * 2).round());
                expect(
                  regionEqualsCrop(
                    region,
                    full,
                    (qx * halfW * 2).round(),
                    (qy * halfH * 2).round(),
                  ),
                  isTrue,
                  reason: '$name quadrant $qx,$qy equals the full crop',
                );
                quads[qy].add(region);
              }
            }
            // Assemble row by row: each output row is the left quadrant row
            // followed by the right quadrant row, then the next quadrant row.
            final fullRowBytes = full.width * 4;
            for (var qy = 0; qy < 2; qy++) {
              for (var row = 0; row < quads[qy][0].height; row++) {
                final dstRow = qy * quads[qy][0].height + row;
                for (var qx = 0; qx < 2; qx++) {
                  final src = quads[qy][qx].rgba;
                  final srcRow = row * quads[qy][qx].width * 4;
                  final dst =
                      dstRow * fullRowBytes + qx * quads[qy][qx].width * 4;
                  stitched.setRange(
                    dst,
                    dst + quads[qy][qx].width * 4,
                    src,
                    srcRow,
                  );
                }
              }
            }
            expect(
              diffCount(stitched, full.rgba),
              0,
              reason: '$name quadrants stitch without missing/duplicate rows',
            );
            await source.close();
          }
        } finally {
          await source.close();
        }
      },
      skip: supported ? false : skipReason,
    );

    test(
      'thin rules on band boundaries, narrow bands and fractional scale',
      () async {
        final source = QuirewiseDocumentSource();
        try {
          await source.open(fixtures['cross-band.pdf']!);
          final info = await source.pageInfo(0);
          expect(info.width, 120);
          expect(info.height, 90);

          final full = await source.rasterize(
            RasterRequest(page: 0, scale: 2.0, outWidth: 240, outHeight: 180),
          );
          expect(full.width, 240);
          expect(full.height, 180);
          // Thin rules were not rounded away.
          for (final row in [60, 61, 120, 121]) {
            expectColour(full, 10, row, 0, 0, 0, reason: 'rule row $row');
          }
          for (final row in [59, 62, 119, 122]) {
            expectColour(full, 10, row, 1, 1, 1, reason: 'white row $row');
          }
          for (final col in [80, 81]) {
            expectColour(full, col, 5, 0, 0, 0, reason: 'rule col $col');
          }
          for (final col in [79, 82]) {
            expectColour(full, col, 5, 1, 1, 1, reason: 'white col $col');
          }

          // Three 30 pt bands: boundaries land on rules y=30 and y=60.
          final three = await stitchBands(source, [
            [0, 0, 120, 30],
            [0, 30, 120, 30],
            [0, 60, 120, 30],
          ], scale: 2);
          expect(diffCount(three, full.rgba), 0, reason: '3 bands == full');

          // Uneven bands: 30, 6, 24, 30 pt; the 1 pt rules are in the middle.
          final uneven = await stitchBands(source, [
            [0, 0, 120, 30],
            [0, 30, 120, 6],
            [0, 36, 120, 24],
            [0, 60, 120, 30],
          ], scale: 2);
          expect(
            diffCount(uneven, full.rgba),
            0,
            reason: '4 uneven bands == full',
          );

          // 1-row leading band (0.5 pt at 2x) followed by a boundary on a rule.
          final leading = await stitchBands(source, [
            [0, 0, 120, 0.5],
            [0, 0.5, 120, 29.5],
            [0, 30, 120, 30],
            [0, 60, 120, 30],
          ], scale: 2);
          expect(
            diffCount(leading, full.rgba),
            0,
            reason: '1-row top band == full',
          );

          // Single-row bottom band.
          final bottom = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 240,
              outHeight: 1,
              x: 0,
              y: 89.5,
              width: 120,
              height: 0.5,
            ),
          );
          expect(bottom.width, 240);
          expect(bottom.height, 1);
          expect(
            regionEqualsCrop(bottom, full, 0, 179),
            isTrue,
            reason: 'bottom row equals full last row',
          );

          // Single-column left and right bands.
          final left = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 1,
              outHeight: 180,
              x: 0,
              y: 0,
              width: 0.5,
              height: 90,
            ),
          );
          expect(left.width, 1);
          expect(left.height, 180);
          expect(
            regionEqualsCrop(left, full, 0, 0),
            isTrue,
            reason: 'left column equals full first column',
          );

          final right = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 1,
              outHeight: 180,
              x: 119.5,
              y: 0,
              width: 0.5,
              height: 90,
            ),
          );
          expect(right.width, 1);
          expect(right.height, 180);
          expect(
            regionEqualsCrop(right, full, 239, 0),
            isTrue,
            reason: 'right column equals full last column',
          );

          // Fractional 1.5x scale: 180x135 full, bands of 45 rows.
          final scaled = await source.rasterize(
            RasterRequest(page: 0, scale: 1, outWidth: 180, outHeight: 135),
          );
          expect(scaled.width, 180);
          expect(scaled.height, 135);
          final fractional = await stitchBands(source, [
            [0, 0, 120, 30],
            [0, 30, 120, 30],
            [0, 60, 120, 30],
          ], scale: 1.5);
          expect(
            diffCount(fractional, scaled.rgba),
            0,
            reason: 'fractional-scale bands == full',
          );
          await source.close();
        } finally {
          await source.close();
        }
      },
      skip: supported ? false : skipReason,
    );

    test(
      'empty page, zero area, out-of-bounds and clipping',
      () async {
        final source = QuirewiseDocumentSource();
        try {
          await source.open(fixtures['empty-100x60.pdf']!);
          final blank = await source.rasterize(
            RasterRequest(page: 0, scale: 1, outWidth: 100, outHeight: 60),
          );
          expect(blank.width, 100);
          expect(blank.height, 60);
          for (var y = 0; y < blank.height; y++) {
            for (var x = 0; x < blank.width; x++) {
              final p = rgbaAt(blank, x, y);
              expect(p, (255, 255, 255, 255), reason: 'blank at ($x,$y)');
            }
          }
          await source.close();

          await source.open(fixtures['cross-band.pdf']!);
          final full = await source.rasterize(
            RasterRequest(page: 0, scale: 2.0, outWidth: 240, outHeight: 180),
          );
          // Partial out-of-bounds is clipped to the page and matches the crop.
          final clipped = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 2.0,
              outWidth: 20,
              outHeight: 20,
              x: -10,
              y: -10,
              width: 20,
              height: 20,
            ),
          );
          expect(clipped.width, 20);
          expect(clipped.height, 20);
          expect(
            regionEqualsCrop(clipped, full, 0, 0),
            isTrue,
            reason: 'partially outside region is clipped to (0,0)',
          );

          // Negative origin with a larger region than the page clips both ends.
          final clipped2 = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 2.0,
              outWidth: 240,
              outHeight: 180,
              x: -50,
              y: -30,
              width: 400,
              height: 300,
            ),
          );
          expect(clipped2.width, 240);
          expect(clipped2.height, 180);
          expect(
            diffCount(clipped2.rgba, full.rgba),
            0,
            reason: 'oversized region clips to the full page',
          );

          Future<void> expectArgument(RasterRequest request, String why) async {
            await expectLater(
              source.rasterize(request),
              throwsA(
                isA<EngineException>().having(
                  (e) => e.code,
                  'code',
                  EngineErrorCode.argument,
                ),
              ),
              reason: why,
            );
          }

          // Zero area, single-sided sizes and a stray origin on a full page.
          await expectArgument(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 10,
              outHeight: 10,
              x: 5,
              y: 0,
              width: 0,
              height: 10,
            ),
            'zero width region',
          );
          await expectArgument(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 10,
              outHeight: 10,
              x: 0,
              y: 5,
              width: 10,
              height: 0,
            ),
            'zero height region',
          );
          await expectArgument(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 10,
              outHeight: 10,
              x: 0,
              y: 0,
              width: -1,
              height: 10,
            ),
            'negative region width',
          );
          await expectArgument(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 10,
              outHeight: 10,
              x: 5,
              y: 0,
            ),
            'full-page request with non-zero origin',
          );
          // Completely disjoint requests are errors, never an empty image.
          await expectArgument(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 10,
              outHeight: 10,
              x: -100,
              y: 0,
              width: 50,
              height: 10,
            ),
            'fully left of the page',
          );
          await expectArgument(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 10,
              outHeight: 10,
              x: 120,
              y: 0,
              width: 10,
              height: 10,
            ),
            'fully right of the page',
          );
          await expectArgument(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 10,
              outHeight: 10,
              x: 0,
              y: 90,
              width: 10,
              height: 10,
            ),
            'fully below the page',
          );
          await expectArgument(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 10,
              outHeight: 10,
              x: 0,
              y: -20,
              width: 10,
              height: 10,
            ),
            'fully above the page',
          );
          await source.close();
        } finally {
          await source.close();
        }
      },
      skip: supported ? false : skipReason,
    );

    test(
      'scale/output priority, explicit budget, truncation and exact limits',
      () async {
        final source = QuirewiseDocumentSource();
        try {
          await source.open(fixtures['cross-band.pdf']!);

          // Both output dimensions: fit inside the box; scale is ignored.
          final box = await source.rasterize(
            RasterRequest(page: 0, scale: 9.0, outWidth: 240, outHeight: 90),
          );
          expect(box.width, 120);
          expect(box.height, 90);

          // A too-small outHeight shrinks both axes to preserve aspect ratio.
          final narrow = await source.rasterize(
            RasterRequest(page: 0, scale: 1, outWidth: 240, outHeight: 45),
          );
          expect(narrow.width, 60);
          expect(narrow.height, 45);

          // Width only / height only.
          final widthOnly = await source.rasterize(
            RasterRequest(page: 0, scale: 9, outWidth: 240, outHeight: 0),
          );
          expect(widthOnly.width, 240);
          expect(widthOnly.height, 180);
          final heightOnly = await source.rasterize(
            RasterRequest(page: 0, scale: 9, outWidth: 0, outHeight: 90),
          );
          expect(heightOnly.width, 120);
          expect(heightOnly.height, 90);

          // No output box: caller scale is the fallback.
          final byScale = await source.rasterize(
            RasterRequest(page: 0, scale: 2.0, outWidth: 0, outHeight: 0),
          );
          expect(byScale.width, 240);
          expect(byScale.height, 180);

          Future<void> expectArgument(RasterRequest request, String why) async {
            await expectLater(
              source.rasterize(request),
              throwsA(
                isA<EngineException>().having(
                  (e) => e.code,
                  'code',
                  EngineErrorCode.argument,
                ),
              ),
              reason: why,
            );
          }

          await expectArgument(
            RasterRequest(page: 0, scale: 1, outWidth: -1, outHeight: 10),
            'negative outWidth',
          );
          await expectArgument(
            RasterRequest(page: 0, scale: 1, outWidth: 10, outHeight: -1),
            'negative outHeight',
          );
          await expectArgument(
            RasterRequest(page: 0, scale: 0, outWidth: 0, outHeight: 0),
            'non-positive fallback scale',
          );
          await expectArgument(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 10,
              outHeight: 10,
              maxPixels: 0,
            ),
            'zero explicit budget',
          );

          final full = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 240,
              outHeight: 180,
              maxPixels: 43200,
            ),
          );
          expect(full.width, 240);
          expect(full.height, 180);
          expect(full.truncated, isFalse);

          Future<void> expectLimit(RasterRequest request, String why) async {
            await expectLater(
              source.rasterize(request),
              throwsA(
                isA<EngineException>().having(
                  (e) => e.code,
                  'code',
                  EngineErrorCode.limit,
                ),
              ),
              reason: why,
            );
          }

          // One pixel short of the exact output is refused.
          await expectLimit(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 240,
              outHeight: 180,
              maxPixels: 43199,
            ),
            'budget one pixel short',
          );
          await expectLimit(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 240,
              outHeight: 180,
              maxPixels: 10000,
            ),
            'budget below the full page',
          );

          // Allow truncation: keep whole top rows and stay within budget.
          final cut = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 240,
              outHeight: 180,
              maxPixels: 10000,
              allowTruncated: true,
            ),
          );
          expect(cut.width, 240);
          expect(cut.height, 41); // floor(10000 / 240)
          expect(cut.truncated, isTrue);
          expect(cut.rgba.length, lessThanOrEqualTo(10000 * 4));
          expect(cut.rgba.length, 240 * 41 * 4);
          expect(
            regionEqualsCrop(cut, full, 0, 0),
            isTrue,
            reason: 'truncated output is the top of the full page',
          );

          // Below one full row: refuse instead of allocating past the budget.
          await expectLimit(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 240,
              outHeight: 180,
              maxPixels: 100,
              allowTruncated: true,
            ),
            'budget below one row',
          );

          // The same rules apply to a region allocation.
          await expectLimit(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 240,
              outHeight: 60,
              x: 0,
              y: 0,
              width: 120,
              height: 30,
              maxPixels: 1000,
            ),
            'region over budget',
          );
          final cutRegion = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 240,
              outHeight: 60,
              x: 0,
              y: 0,
              width: 120,
              height: 30,
              maxPixels: 1000,
              allowTruncated: true,
            ),
          );
          expect(cutRegion.width, 240);
          expect(cutRegion.height, 4); // floor(1000 / 240)
          expect(cutRegion.truncated, isTrue);
          expect(cutRegion.rgba.length, lessThanOrEqualTo(1000 * 4));
          expect(
            regionEqualsCrop(cutRegion, full, 0, 0),
            isTrue,
            reason: 'truncated region is the top of the page',
          );

          // Per-band budgets: a band exactly at its pixel count still fits.
          final band = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 240,
              outHeight: 60,
              x: 0,
              y: 30,
              width: 120,
              height: 30,
              maxPixels: 14400,
            ),
          );
          expect(band.width, 240);
          expect(band.height, 60);
          expect(band.truncated, isFalse);
          expect(
            regionEqualsCrop(band, full, 0, 60),
            isTrue,
            reason: 'band at y=30 equals full rows 60..119',
          );
          await source.close();
        } finally {
          await source.close();
        }
      },
      skip: supported ? false : skipReason,
    );
  });
}
