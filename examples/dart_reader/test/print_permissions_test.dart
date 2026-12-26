// Refusal paths run with the real DLL on every host. No printer is needed.
import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:quirewise_reader/print_page.dart';
import 'package:test/test.dart';

void main() {
  late Directory dir;
  late File out;
  setUp(() {
    dir = Directory.systemTemp.createTempSync('qw-print-test-');
    out = File('${dir.path}/output.pdf');
  });
  tearDown(() {
    if (out.existsSync()) out.deleteSync();
    dir.deleteSync();
  });

  QuirewiseDocument open(String fixture) {
    final doc = QuirewiseDocument.open(
      '../../bindings/dart/test/fixtures/$fixture.pdf',
      password: 'user',
    );
    addTearDown(doc.close);
    return doc;
  }

  test(
    'a visible document with denied printing produces no job or file',
    () async {
      final doc = open('permissions-print-denied-scaling-none');
      expect(doc.securityInfo.printPermission, PrintPermission.denied);
      expect(doc.raster(0).purpose, RasterPurpose.view);
      await expectLater(
        printPageToPdf(doc, out),
        throwsA(
          isA<QuirewiseStatusException>().having(
            (e) => e.status,
            'status',
            QwvStatus.security,
          ),
        ),
      );
      expect(dir.listSync(), isEmpty);
    },
  );

  test(
    'a reduced permission document refuses 151 dpi without a fallback',
    () async {
      final doc = open('permissions-print-reduced');
      await expectLater(
        printPageToPdf(doc, out, dpi: 151),
        throwsA(isA<QuirewiseReducedQualityPrintException>()),
      );
      expect(dir.listSync(), isEmpty);
    },
  );

  test(
    'invalid settings cannot overwrite a file or create a new one',
    () async {
      final doc = open('permissions-print-allowed');
      await expectLater(printPageToPdf(doc, out, dpi: 0), throwsRangeError);
      await expectLater(printPageToPdf(doc, out, dpi: 601), throwsRangeError);
      await expectLater(
        printPageToPdf(doc, out, page: 3),
        throwsA(isA<QuirewiseStatusException>()),
      );
      expect(dir.listSync(), isEmpty);
      out.writeAsStringSync('preserve');
      await expectLater(
        printPageToPdf(doc, out),
        throwsA(isA<FileSystemException>()),
      );
      expect(out.readAsStringSync(), 'preserve');
    },
  );
}
