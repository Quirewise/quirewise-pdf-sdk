import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

const _missingIndex = '''%PDF-1.4
1 0 obj
<< /Type /Catalog /Pages 2 0 R >>
endobj
2 0 obj
<< /Type /Pages /Kids [3 0 R] /Count 1 >>
endobj
3 0 obj
<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] >>
endobj
%%EOF
''';

const _orphanPage = '''%PDF-1.4
1 0 obj
<< /Type /Page /MediaBox [0 0 240 350] >>
endobj
%%EOF
''';

void main() {
  final lib = QuirewiseBindings.tryLoad();
  final fixture = Platform.environment['QUIREWISE_TEST_PDF'];
  final enabled = lib?.supportsRepair == true;
  test(
    'optional v0.61 symbols preserve ordinary opens with older DLLs',
    () async {
      final source = QuirewiseDocumentSource(
        repairLevel: QuirewiseRepairLevel.rebuildIndex,
      );
      addTearDown(source.close);
      final info = await source.open(fixture!);
      expect(info.pageCount, greaterThan(0));
      expect(info.repairCount, enabled ? 0 : isNull);
    },
    skip: lib == null || fixture == null,
  );

  group(
    'read-only PDF repair',
    () {
      late Directory dir;
      setUp(() {
        dir = Directory.systemTemp.createTempSync('quirewise-repair-');
        addTearDown(() => dir.deleteSync(recursive: true));
      });
      test(
        'strict open fails, R1 counts one action for three indexed objects',
        () async {
          final pdf = File('${dir.path}/缺少索引.pdf')
            ..writeAsStringSync(_missingIndex);
          final strict = QuirewiseDocumentSource();
          addTearDown(strict.close);
          await expectLater(
            strict.open(pdf.path),
            throwsA(isA<EngineException>()),
          );
          expect(strict.isOpen, isFalse);
          final source = QuirewiseDocumentSource(
            repairLevel: QuirewiseRepairLevel.rebuildIndex,
          );
          addTearDown(source.close);
          final info = await source.open(pdf.path);
          expect(info.repairCount, 1);
          expect(info.pageCount, 1);
          expect((await source.pageInfo(0)).width, 200);
          expect(pdf.readAsStringSync(), _missingIndex);
        },
      );

      test('opt-in deep recovery reports two independent actions', () async {
        final pdf = File('${dir.path}/fragment.pdf')
          ..writeAsStringSync(_orphanPage);
        final source = QuirewiseDocumentSource(
          repairLevel: QuirewiseRepairLevel.deep,
        );
        addTearDown(source.close);
        final info = await source.open(pdf.path);
        expect(info.repairCount, 2);
        expect(info.pageCount, 1);
        expect((await source.pageInfo(0)).height, 350);
      });

      test(
        'a rejected file can be replaced immediately and reopened',
        () async {
          final pdf = File('${dir.path}/invalid.pdf')
            ..writeAsStringSync('invalid input');
          final source = QuirewiseDocumentSource(
            repairLevel: QuirewiseRepairLevel.rebuildIndex,
          );
          addTearDown(source.close);
          await expectLater(
            source.open(pdf.path),
            throwsA(isA<EngineException>()),
          );
          expect(source.isOpen, isFalse);
          pdf.deleteSync();
          pdf.writeAsStringSync(_missingIndex);
          expect((await source.open(pdf.path)).repairCount, 1);
        },
      );

      test(
        'rename and delete input while open, then render from the snapshot',
        () async {
          final pdf = File(fixture!).copySync('${dir.path}/temp.pdf');
          final source = QuirewiseDocumentSource(
            repairLevel: QuirewiseRepairLevel.rebuildIndex,
          );
          addTearDown(source.close);
          final info = await source.open(pdf.path);
          pdf.renameSync('${dir.path}/renamed.pdf').deleteSync();
          expect(source.isOpen, isTrue);
          final index = info.pageCount - 1;
          final page = await source.pageInfo(index);
          final raster = await source.rasterize(
            RasterRequest(
              page: index,
              scale: 640 / page.width,
              outWidth: 640,
              outHeight: (640 * page.height / page.width).ceil(),
            ),
          );
          expect(raster.width, closeTo(640, 1));
          expect(raster.rgba.length, raster.width * raster.height * 4);
        },
        skip: fixture == null,
      );
    },
    skip: enabled ? false : 'Requires the SDK 0.61 repair exports',
  );
}
