import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

import 'region_fixtures.dart';

/// Runs only against an ABI 2 library that predates qwv_raster_page_ex.
///
/// Usage: set QUIREWISE_DLL to the old DLL and QUIREWISE_EXPECT_LEGACY=1.
void main() {
  final expectLegacy = Platform.environment['QUIREWISE_EXPECT_LEGACY'] == '1';
  final bindings = QuirewiseBindings.tryLoad();
  final ready = expectLegacy && bindings != null;
  final skipReason = !expectLegacy
      ? 'set QUIREWISE_EXPECT_LEGACY=1 with an old ABI 2 DLL'
      : bindings == null
      ? 'needs QUIREWISE_DLL'
      : false;

  late Directory dir;
  late Map<String, String> fixtures;

  setUpAll(() {
    dir = Directory.systemTemp.createTempSync('qw-u04-legacy-');
    fixtures = writeFixtures(dir);
  });

  tearDownAll(() {
    if (dir.existsSync()) dir.deleteSync(recursive: true);
  });

  test(
    'old ABI 2 library: whole page works, region and truncation are unsupported',
    () async {
      expect(bindings, isNotNull);
      expect(bindings!.abiVersion(), 2);
      expect(bindings.supportsRasterRegion, isFalse);
      expect(bindings.rasterAbiVersion, isNull);

      final source = QuirewiseDocumentSource();
      try {
        await source.open(fixtures['cross-band.pdf']!);
        // Existing whole-page reading keeps working on the old library.
        final full = await source.rasterize(
          RasterRequest(page: 0, scale: 2.0, outWidth: 240, outHeight: 180),
        );
        expect(full.width, 240);
        expect(full.height, 180);
        expect(full.rgba.length, 240 * 180 * 4);

        // A region request must fail explicitly; returning the 240x180 full
        // page as if it were the requested 120x60 region is forbidden.
        await expectLater(
          source.rasterize(
            RasterRequest(
              page: 0,
              scale: 2.0,
              outWidth: 120,
              outHeight: 60,
              x: 0,
              y: 0,
              width: 60,
              height: 30,
            ),
          ),
          throwsA(
            isA<EngineException>().having(
              (e) => e.code,
              'code',
              EngineErrorCode.unsupported,
            ),
          ),
        );

        // Truncation has no old entry point either.
        await expectLater(
          source.rasterize(
            RasterRequest(
              page: 0,
              scale: 2.0,
              outWidth: 240,
              outHeight: 180,
              allowTruncated: true,
            ),
          ),
          throwsA(
            isA<EngineException>().having(
              (e) => e.code,
              'code',
              EngineErrorCode.unsupported,
            ),
          ),
        );

        // The handle is still usable after the rejected requests.
        final again = await source.rasterize(
          RasterRequest(page: 0, scale: 1.0, outWidth: 120, outHeight: 90),
        );
        expect(again.width, 120);
        expect(again.height, 90);
        await source.close();
      } finally {
        await source.close();
      }
    },
    skip: ready ? false : skipReason,
  );
}
