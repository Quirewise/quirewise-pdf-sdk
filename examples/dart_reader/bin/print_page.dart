// Explicit single-page printing through the local Microsoft Print to PDF queue.
import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:quirewise_reader/print_page.dart';

Future<void> main(List<String> args) async {
  if (args.length < 2 || args.length > 4) {
    stderr.writeln(
      'Usage: dart run bin/print_page.dart INPUT.pdf OUTPUT.pdf [PAGE [DPI]]',
    );
    exitCode = 64;
    return;
  }
  try {
    final page = args.length >= 3 ? int.parse(args[2]) : 0;
    final dpi = args.length == 4 ? int.parse(args[3]) : 144;
    final document = QuirewiseDocument.open(
      args.first,
      password: Platform.environment['QUIREWISE_PRINT_PASSWORD'],
    );
    try {
      final job = await printPageToPdf(
        document,
        File(args[1]),
        page: page,
        dpi: dpi,
      );
      stdout.writeln(
        'Microsoft Print to PDF job=$job page=$page dpi=$dpi '
        'permission=${document.securityInfo.printPermission.name} '
        'bytes=${File(args[1]).lengthSync()}',
      );
    } finally {
      document.close();
    }
  } catch (error) {
    stderr.writeln('Printing failed: $error');
    exitCode = 1;
  }
}
