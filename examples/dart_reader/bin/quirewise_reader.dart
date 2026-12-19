// Standalone reader CLI. Loads a real Quirewise shared library (ABI 3), runs
// the reader sequence on a PDF, writes annotated PNGs plus a JSON report and
// prints the real library path, SHA-256 and check summary.
//
//   dart run bin/quirewise_reader.dart --pdf <file.pdf> [options]
//
// Options: --lib <path>, --out <dir>, --page <index>, --zoom <scale>,
// --rotate <0|90|180|270>, --query <text>, --password <text>,
// --expect-sha256 <hex>, --json <path>.
//
// Output is ASCII-only on stdout so Windows consoles with legacy code pages
// stay readable; the UTF-8 report and PNGs carry the document text.
import 'dart:convert';
import 'dart:io';

import 'package:quirewise_reader/quirewise_reader.dart';

void main(List<String> arguments) {
  final parsed = _parse(arguments);
  if (parsed.error != null) {
    stderr.writeln('error: ${parsed.error}');
    stderr.writeln(_usage);
    exitCode = 64;
    return;
  }
  final options = parsed.options!;
  final session = ReaderSession(options);
  final result = session.run();
  final reportJson = const JsonEncoder.withIndent(
    '  ',
  ).convert(result.toJson());
  final outDir = Directory(options.outDirectory)..createSync(recursive: true);
  final reportFile = File(
    options.reportPath ?? '${outDir.path}${Platform.pathSeparator}report.json',
  );
  reportFile.writeAsBytesSync(utf8.encode('$reportJson\n'));

  final library = result.data['library'] as Map<String, Object?>?;
  final document = result.data['document'] as Map<String, Object?>?;
  final highlight = result.data['highlight'] as Map<String, Object?>?;
  stdout.writeln('library=${library?['path']}');
  stdout.writeln('sha256=${library?['sha256']}');
  stdout.writeln(
    'abi=${library?['abi']} version=${library?['version']} '
    'symbols=${library?['boundSymbols']}',
  );
  stdout.writeln(
    'document=${document?['path']} pages=${document?['pageCount']}',
  );
  for (final step in result.steps) {
    final count = step['checks'];
    stdout.writeln(
      'step ${step['name']}: ${step['ok'] == true ? 'ok' : 'FAIL'} ($count checks)',
    );
  }
  final passed = result.checks.length - result.failedChecks;
  stdout.writeln('checks: $passed passed, ${result.failedChecks} failed');
  final image = highlight?['annotatedImage'] as Map<String, Object?>?;
  if (image != null) {
    stdout.writeln(
      'annotated=${image['path']} bytes=${image['bytes']} sha256=${image['sha256']}',
    );
  }
  stdout.writeln('report=${reportFile.path}');
  for (final check in result.checks) {
    if (!check.ok) {
      // Keep stdout ASCII-only even when a failed check carries document text.
      final detail = (check.detail ?? '').replaceAll(
        RegExp(r'[^\x20-\x7E]'),
        '?',
      );
      stdout.writeln('FAILED ${check.step}.${check.name}: $detail');
    }
  }
  stdout.writeln(result.ok ? 'RESULT: PASS' : 'RESULT: FAIL');
  exitCode = result.ok ? 0 : 1;
}

const String _usage =
    'usage: quirewise_reader --pdf <file.pdf> [--lib <path>] [--out <dir>] '
    '[--page <index>] [--zoom <scale>] [--rotate <0|90|180|270>] '
    '[--query <text>] [--password <text>] [--expect-sha256 <hex>] '
    '[--json <report-path>]';

({ReaderOptions? options, String? error}) _parse(List<String> arguments) {
  String? pdf;
  String? lib;
  String? out;
  String? query;
  String? password;
  String? expectSha;
  String? json;
  var page = 0;
  var zoom = 2.0;
  var rotate = 0;
  for (var i = 0; i < arguments.length; i++) {
    final flag = arguments[i];
    String value() {
      if (i + 1 >= arguments.length) {
        throw FormatException('missing value for $flag');
      }
      i += 1;
      return arguments[i];
    }

    try {
      switch (flag) {
        case '--pdf':
          pdf = value();
        case '--lib':
          lib = value();
        case '--out':
          out = value();
        case '--page':
          page = int.parse(value());
        case '--zoom':
          zoom = double.parse(value());
        case '--rotate':
          rotate = int.parse(value());
        case '--query':
          query = value();
        case '--password':
          password = value();
        case '--expect-sha256':
          expectSha = value();
        case '--json':
          json = value();
        case '--help':
        case '-h':
          return (options: null, error: 'help requested');
        default:
          return (options: null, error: 'unknown option $flag');
      }
    } on FormatException catch (error) {
      return (options: null, error: error.message);
    }
  }
  if (pdf == null || pdf.isEmpty) {
    return (options: null, error: '--pdf is required');
  }
  if (zoom <= 0) {
    return (options: null, error: '--zoom must be positive');
  }
  if (!<int>[0, 90, 180, 270].contains(rotate)) {
    return (options: null, error: '--rotate must be 0, 90, 180 or 270');
  }
  if (page < 0) {
    return (options: null, error: '--page must not be negative');
  }
  return (
    options: ReaderOptions(
      pdfPath: pdf,
      outDirectory:
          out ?? '${Directory.current.path}${Platform.pathSeparator}reader-out',
      libraryPath: lib,
      page: page,
      zoom: zoom,
      rotate: rotate,
      query: query,
      password: password,
      expectSha256: expectSha,
      reportPath: json,
    ),
    error: null,
  );
}
