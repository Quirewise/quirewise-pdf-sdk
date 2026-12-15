import 'dart:io';
import 'dart:typed_data';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

import 'raster_fixtures.dart';

void main() {
  final library = QuirewiseBindings.tryLoad();
  final reportReady = library?.supportsRasterReport == true;

  group('raster completeness diagnostics', () {
    late Directory dir;
    setUp(() {
      dir = Directory.systemTemp.createTempSync('quirewise-raster-report-');
      addTearDown(() => dir.deleteSync(recursive: true));
    });

    Future<QuirewiseDocumentSource> openPdf(List<int> bytes) async {
      final pdf = File('${dir.path}/page.pdf')..writeAsBytesSync(bytes);
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      await source.open(pdf.path);
      return source;
    }

    test(
      'normal page is complete only when the library attests its accounting',
      () async {
        final source = await openPdf(normalPagePdf());
        final raster = await source.rasterize(
          const RasterRequest(page: 0, scale: 1, outWidth: 200, outHeight: 300),
        );
        expect(raster.opsSkipped, 0);
        expect(raster.truncated, isFalse);
        expect(raster.diagnostics, isNotNull);
        if (reportReady) {
          expect(raster.completeness, RasterCompleteness.complete);
          expect(raster.isComplete, isTrue);
          expect(raster.diagnostics!.coverage.coversRasterAccounting, isTrue);
        } else {
          expect(raster.completeness, RasterCompleteness.unknown);
          expect(raster.isComplete, isFalse);
          expect(raster.diagnostics!.coverage.coversRasterAccounting, isFalse);
        }
      },
      skip: library == null ? '需要 quirewise 动态库' : false,
    );

    test(
      'a PDF that opens but has a corrupt image reports an explicit gap',
      () async {
        final source = await openPdf(corruptJpegPagePdf());
        final raster = await source.rasterize(
          const RasterRequest(page: 0, scale: 1, outWidth: 200, outHeight: 300),
        );
        expect(raster.width, 200);
        expect(raster.height, 300);
        expect(raster.opsSkipped, greaterThan(0));
        expect(raster.truncated, isFalse);
        expect(raster.completeness, RasterCompleteness.incomplete);
        expect(raster.diagnostics!.gaps, contains(RasterGap.skippedOperations));
      },
      skip: library == null ? '需要 quirewise 动态库' : false,
    );

    test(
      'over-budget page fails with the limit error and the handle still works',
      () async {
        final source = await openPdf(normalPagePdf());
        await expectLater(
          source.rasterize(
            const RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 200,
              outHeight: 300,
              maxPixels: 10000,
            ),
          ),
          throwsA(
            isA<EngineException>().having(
              (error) => error.code,
              'code',
              EngineErrorCode.limit,
            ),
          ),
        );
        final following = await source.rasterize(
          const RasterRequest(page: 0, scale: 1, outWidth: 200, outHeight: 300),
        );
        expect(following.width, 200);
        expect(following.height, 300);
      },
      skip: library == null ? '需要 quirewise 动态库' : false,
    );

    test(
      'allowing truncation returns the clipped rows or reports an old library',
      () async {
        final source = await openPdf(normalPagePdf());
        if (!reportReady) {
          await expectLater(
            source.rasterize(
              const RasterRequest(
                page: 0,
                scale: 1,
                outWidth: 200,
                outHeight: 300,
                maxPixels: 10000,
                allowTruncated: true,
              ),
            ),
            throwsA(
              isA<EngineException>().having(
                (error) => error.code,
                'code',
                EngineErrorCode.unsupported,
              ),
            ),
          );
          return;
        }
        final raster = await source.rasterize(
          const RasterRequest(
            page: 0,
            scale: 1,
            outWidth: 200,
            outHeight: 300,
            maxPixels: 10000,
            allowTruncated: true,
          ),
        );
        expect(raster.width, 200);
        expect(raster.height, 50);
        expect(raster.truncated, isTrue);
        expect(raster.opsSkipped, 0);
        expect(raster.rgba.length, 200 * 50 * 4);
        expect(raster.completeness, RasterCompleteness.incomplete);
        expect(raster.diagnostics!.gaps, contains(RasterGap.truncated));
        expect(raster.diagnostics!.coverage.truncation, isTrue);
      },
      skip: library == null ? '需要 quirewise 动态库' : false,
    );

    test(
      'a non-positive explicit pixel budget is rejected before the call',
      () async {
        final source = await openPdf(normalPagePdf());
        await expectLater(
          source.rasterize(
            const RasterRequest(
              page: 0,
              scale: 1,
              outWidth: 200,
              outHeight: 300,
              maxPixels: 0,
            ),
          ),
          throwsA(
            isA<EngineException>().having(
              (error) => error.code,
              'code',
              EngineErrorCode.argument,
            ),
          ),
        );
      },
      skip: library == null ? '需要 quirewise 动态库' : false,
    );
  });

  test('native raster statuses keep their Dart error mapping', () {
    expect(mapStatus(-1), EngineErrorCode.argument);
    expect(mapStatus(-11), EngineErrorCode.limit);
    expect(mapStatus(-2), EngineErrorCode.limit);
    expect(mapStatus(-3), EngineErrorCode.io);
    expect(mapStatus(-4), EngineErrorCode.format);
    expect(mapStatus(-6), EngineErrorCode.format);
    expect(mapStatus(-8), EngineErrorCode.format);
    expect(mapStatus(-12), EngineErrorCode.canceled);
    expect(mapStatus(-5), EngineErrorCode.unsupported);
    expect(mapStatus(-9), EngineErrorCode.unsupported);
    expect(mapStatus(-13), EngineErrorCode.locked);
    expect(mapStatus(-14), EngineErrorCode.internal);
    expect(mapStatus(-999), EngineErrorCode.internal);
  });

  test('a hand-built Raster never claims completeness from zero skipped', () {
    final raster = Raster(
      width: 1,
      height: 1,
      rgba: Uint8List(4),
      opsSkipped: 0,
    );
    expect(raster.completeness, RasterCompleteness.unknown);
    expect(raster.isComplete, isFalse);
    final incomplete = Raster(
      width: 1,
      height: 1,
      rgba: Uint8List(4),
      opsSkipped: 3,
    );
    expect(incomplete.completeness, RasterCompleteness.incomplete);
  });
}
