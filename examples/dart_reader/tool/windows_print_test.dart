// Run explicitly on a Windows machine with its local Microsoft PDF queue.
import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:quirewise_reader/print_page.dart';
import 'package:test/test.dart';

// A red upper left rectangle and a blue lower right rectangle on a square
// page catch red/blue channel swaps, blank spool jobs and vertical inversion.
void _writeTarget(File file) {
  const commands = '1 0 0 rg 0 72 72 72 re f\n0 0 1 rg 72 0 72 72 re f\n';
  final objects = [
    '<< /Type /Catalog /Pages 2 0 R >>',
    '<< /Type /Pages /Kids [3 0 R] /Count 1 >>',
    '<< /Type /Page /Parent 2 0 R /MediaBox [0 0 144 144] '
        '/Resources << >> /Contents 4 0 R >>',
    '<< /Length ${commands.length} >>\nstream\n${commands}endstream',
  ];
  final pdf = StringBuffer('%PDF-1.4\n');
  final offsets = <int>[];
  for (final object in objects) {
    offsets.add(pdf.length);
    pdf.write('${offsets.length} 0 obj\n$object\nendobj\n');
  }
  final xref = pdf.length;
  pdf.write('xref\n0 5\n0000000000 65535 f \n');
  for (final offset in offsets) {
    pdf.write('${offset.toString().padLeft(10, '0')} 00000 n \n');
  }
  pdf.write('trailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n$xref\n%%EOF\n');
  file.writeAsStringSync(pdf.toString());
}

void main() {
  late Directory dir;
  late File out;
  setUp(() {
    dir = Directory.systemTemp.createTempSync('qw-print-job-');
    out = File('${dir.path}/new file.pdf');
  });
  tearDown(() {
    dir.deleteSync(recursive: true);
  });

  test(
    'the CLI spools a correctly oriented color page and reopens the PDF',
    () async {
      final input = File('${dir.path}/target.pdf');
      _writeTarget(input);
      final run = await Process.run(Platform.resolvedExecutable, [
        'bin/print_page.dart',
        input.path,
        out.path,
        '0',
        '144',
      ]);
      expect(run.exitCode, 0, reason: run.stderr.toString());
      expect(run.stdout, contains('permission=allowed'));
      final printed = QuirewiseDocument.open(out.path);
      addTearDown(printed.close);
      expect(printed.pageCount, 1);
      expect(printed.repairCount, 0);
      final raster = printed.raster(0);
      final x = raster.width ~/ 2;
      final y = raster.height ~/ 2;
      final (r, g, b, _) = raster.pixelAt(x - 36, y - 36);
      expect(r, greaterThan(180));
      expect(g, lessThan(80));
      expect(b, lessThan(80));
      final (r2, g2, b2, _) = raster.pixelAt(x + 36, y + 36);
      expect(r2, lessThan(80));
      expect(g2, lessThan(80));
      expect(b2, greaterThan(180));
      expect(raster.pixelAt(x + 36, y - 36), (255, 255, 255, 255));
    },
    timeout: const Timeout(Duration(minutes: 2)),
  );

  test(
    'the print job accepts the 150 dpi boundary on a reduced session',
    () async {
      final document = QuirewiseDocument.open(
        '../../bindings/dart/test/fixtures/permissions-print-reduced.pdf',
        password: 'user',
      );
      addTearDown(document.close);
      expect(
        document.securityInfo.printPermission,
        PrintPermission.reducedQuality,
      );
      expect(await printPageToPdf(document, out, dpi: 150), greaterThan(0));
      final printed = QuirewiseDocument.open(out.path);
      addTearDown(printed.close);
      expect(printed.pageCount, 1);
      expect(printed.raster(0).nonWhitePixelCount(), greaterThan(0));
    },
    timeout: const Timeout(Duration(minutes: 2)),
  );
}
