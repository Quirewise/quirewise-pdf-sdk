import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

void main() {
  final libraryReady = QuirewiseBindings.tryLoad() != null;
  final pdfPath = Platform.environment['QUIREWISE_TEST_PDF'];
  final pdfReady = pdfPath != null && File(pdfPath).existsSync();

  group('Quirewise 真实管线', () {
    test(
      '打开 → 页面几何 → 光栅',
      () async {
        final source = QuirewiseDocumentSource();
        try {
          final info = await source.open(pdfPath!);
          expect(info.pageCount, greaterThan(0));

          final page = await source.pageInfo(0);
          expect(page.width, greaterThan(0));
          expect(page.height, greaterThan(0));

          final raster = await source.rasterize(
            RasterRequest(
              page: 0,
              scale: 1,
              outWidth: (page.width * 1.5).round(),
              outHeight: (page.height * 1.5).round(),
            ),
          );
          expect(raster.width, greaterThan(0));
          expect(raster.height, greaterThan(0));
          expect(raster.rgba.length, raster.width * raster.height * 4);
        } finally {
          await source.close();
        }
      },
      skip: (!libraryReady || !pdfReady)
          ? '需要 quirewise.dll 与 QUIREWISE_TEST_PDF'
          : false,
    );
  });
}
