import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';

/// Render the first page and print the completeness report.
///
/// Usage: `dart run example/raster_report.dart <path-to-pdf>`
Future<void> main(List<String> args) async {
  final path = args.isNotEmpty
      ? args.first
      : Platform.environment['QUIREWISE_TEST_PDF'];
  if (path == null || path.isEmpty) {
    stderr.writeln('usage: dart run example/raster_report.dart <pdf>');
    exitCode = 64;
    return;
  }

  final source = QuirewiseDocumentSource();
  try {
    final info = await source.open(path);
    final page = await source.pageInfo(0);
    final raster = await source.rasterize(
      RasterRequest(
        page: 0,
        scale: 1,
        outWidth: page.width.round(),
        outHeight: page.height.round(),
        // Set allowTruncated: true to accept a budget-clipped image instead of
        // throwing EngineException(EngineErrorCode.limit).
      ),
    );
    final diagnostics = raster.diagnostics;
    stdout
      ..writeln('pages: ${info.pageCount}')
      ..writeln('size: ${raster.width}x${raster.height}')
      ..writeln('opsSkipped: ${raster.opsSkipped}')
      ..writeln('truncated: ${raster.truncated}')
      ..writeln('completeness: ${raster.completeness.name}')
      ..writeln(
        'gaps: ${diagnostics?.gaps.map((gap) => gap.name).join(', ') ?? 'unknown'}',
      )
      ..writeln('coverage: ${diagnostics?.coverage ?? RasterCoverage.none}');
  } on EngineException catch (error) {
    stderr.writeln('raster failed: ${error.code.name}: ${error.message}');
    exitCode = 1;
  } finally {
    await source.close();
  }
}
