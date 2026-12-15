import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

import 'raster_fixtures.dart';

void main() {
  final libraryReady = QuirewiseBindings.tryLoad() != null;

  group('raster skip counts reach Dart through the existing ABI 2 call', () {
    late Directory dir;
    setUp(() {
      dir = Directory.systemTemp.createTempSync('quirewise-raster-skipped-');
      addTearDown(() => dir.deleteSync(recursive: true));
    });

    test(
      'normal page keeps the skipped count at zero',
      () async {
        final pdf = File('${dir.path}/normal.pdf')
          ..writeAsBytesSync(normalPagePdf());
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        await source.open(pdf.path);
        final raster = await source.rasterize(
          const RasterRequest(page: 0, scale: 1, outWidth: 200, outHeight: 300),
        );
        expect(raster.width, 200);
        expect(raster.height, 300);
        expect(raster.opsSkipped, 0);
        expect(raster.rgba.length, raster.byteLength);
      },
      skip: !libraryReady ? '需要 quirewise 动态库' : false,
    );

    test(
      'corrupt JPEG page opens and reports a nonzero skipped count',
      () async {
        final pdf = File('${dir.path}/corrupt.pdf')
          ..writeAsBytesSync(corruptJpegPagePdf());
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        final info = await source.open(pdf.path);
        expect(info.pageCount, 1);
        final raster = await source.rasterize(
          const RasterRequest(page: 0, scale: 1, outWidth: 200, outHeight: 300),
        );
        expect(raster.width, 200);
        expect(raster.height, 300);
        expect(raster.opsSkipped, greaterThan(0));
      },
      skip: !libraryReady ? '需要 quirewise 动态库' : false,
    );
  });
}
