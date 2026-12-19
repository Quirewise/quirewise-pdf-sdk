// Acceptance suite for the standalone reader example: real ABI 3 library,
// full sequence, annotated PNG assertions, view rotation, failure modes and
// the CLI entry point. No mocks and no skipped tests.
import 'dart:convert';
import 'dart:io';

import 'package:quirewise_reader/quirewise_reader.dart';
import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

String _requireEnv(String name) {
  final value = Platform.environment[name];
  if (value == null || value.isEmpty) {
    throw StateError('Environment variable $name is required for this suite');
  }
  return value;
}

String _packageDir() {
  final cwd = Directory.current;
  if (File('${cwd.path}${Platform.pathSeparator}pubspec.yaml').existsSync() &&
      cwd.path.endsWith('dart_reader')) {
    return cwd.path;
  }
  return '${cwd.path}${Platform.pathSeparator}examples${Platform.pathSeparator}dart_reader';
}

String _libraryPath() => File(_requireEnv('QUIREWISE_DLL')).absolute.path;

String _abi2Path() => File(_requireEnv('QUIREWISE_ABI2_LIBRARY')).absolute.path;

String _fixture(String relative) {
  final root =
      '${_packageDir()}${Platform.pathSeparator}..${Platform.pathSeparator}..'
      '${Platform.pathSeparator}bindings${Platform.pathSeparator}dart'
      '${Platform.pathSeparator}test${Platform.pathSeparator}fixtures';
  final path = '$root${Platform.pathSeparator}$relative';
  if (!File(path).existsSync()) {
    throw StateError('missing fixture $path');
  }
  return File(path).absolute.path;
}

ReaderResult _runSession({
  required Directory outDir,
  String? libraryPath,
  String? pdfPath,
  int rotate = 0,
  double zoom = 2.0,
  String? query,
  String? expectSha,
}) {
  final options = ReaderOptions(
    pdfPath: pdfPath ?? _fixture('text${Platform.pathSeparator}cjk-lines.pdf'),
    outDirectory: outDir.path,
    libraryPath: libraryPath ?? _libraryPath(),
    page: 0,
    zoom: zoom,
    rotate: rotate,
    query: query ?? '国家图书馆',
    expectSha256: expectSha ?? Platform.environment['QUIREWISE_EXPECT_SHA256'],
  );
  return ReaderSession(options).run();
}

void _expectAllChecksPass(ReaderResult result) {
  expect(
    result.ok,
    isTrue,
    reason:
        'failed checks: '
        '${result.checks.where((ReaderCheck c) => !c.ok).map((ReaderCheck c) => '${c.step}.${c.name}: ${c.detail}').join('; ')}',
  );
  expect(result.failedChecks, 0);
  expect(result.checks, hasLength(greaterThan(35)));
  for (final check in result.checks) {
    expect(
      check.ok,
      isTrue,
      reason: '${check.step}.${check.name}: ${check.detail}',
    );
  }
  for (final step in result.steps) {
    expect(step['ok'], isTrue, reason: 'step ${step['name']}');
  }
}

void main() {
  late Directory outDir;
  setUp(() {
    outDir = Directory.systemTemp.createTempSync('quirewise-reader-');
  });
  tearDown(() {
    if (outDir.existsSync()) outDir.deleteSync(recursive: true);
  });

  group('reader acceptance sequence', () {
    test('open -> page turn -> zoom -> hit -> reverse select -> copy -> '
        'search -> highlight -> cancel -> reopen', () {
      final result = _runSession(outDir: outDir, rotate: 0);
      _expectAllChecksPass(result);
      final data = result.data;

      final library = data['library'] as Map<String, Object?>;
      expect(library['path'], _libraryPath());
      final expectedSha = Platform.environment['QUIREWISE_EXPECT_SHA256'];
      if (expectedSha != null && expectedSha.isNotEmpty) {
        expect(library['sha256'], expectedSha.toLowerCase());
      }
      expect(
        library['sha256'],
        sha256Hex(File(_libraryPath()).readAsBytesSync()),
      );
      expect(library['abi'], 3);
      expect(library['boundSymbols'], 86);

      final document = data['document'] as Map<String, Object?>;
      expect(document['pageCount'], 1);
      expect(document['security'] ?? document['encryption'], isNotNull);
      expect(document['printPermission'], 'allowed');

      final pageTurn = data['pageTurn'] as Map<String, Object?>;
      expect(pageTurn['visited'], <int>[0]);

      final zoomRotate = data['zoomRotate'] as Map<String, Object?>;
      expect(zoomRotate['zoom'], 2.0);
      expect(zoomRotate['viewRotation'], 0);
      final raster = zoomRotate['raster'] as Map<String, Object?>;
      expect(raster['width'], 860);
      expect(raster['height'], 400);
      expect(raster['truncated'], isFalse);
      final screen = zoomRotate['screen'] as Map<String, Object?>;
      expect(screen['width'], 860);
      expect(screen['height'], 400);

      final text = data['text'] as Map<String, Object?>;
      expect(text['sourceText'], startsWith('阅读体验与字形轮廓的关系，中文字体抗锯齿。国家图书馆'));
      expect(text['readingOrderMode'], 1);
      expect(text['clusterCount'], 234);

      final hit = data['hit'] as Map<String, Object?>;
      expect(hit['cluster'], 0);
      expect(hit['line'], 0);
      expect(hit['blankMiss'], isTrue);
      final hitScreen = (hit['screenPoint'] as List<Object?>).cast<double>();
      expect(hitScreen[0], inInclusiveRange(0, 860));
      expect(hitScreen[1], inInclusiveRange(0, 400));

      final reverse = data['reverseSelect'] as Map<String, Object?>;
      expect(reverse['reversed'], isTrue);
      expect(reverse['text'], '阅读');
      expect(reverse['clusterIds'], <int>[0, 1]);
      expect(reverse['anchorU16'], greaterThan(reverse['focusU16'] as int));

      final copy = data['copy'] as Map<String, Object?>;
      expect(copy['text'], '阅读');
      expect(copy['bytes'], 6);

      final search = data['search'] as Map<String, Object?>;
      expect(search['query'], '国家图书馆');
      expect(search['found'], isTrue);
      expect(search['normStartU16'], 21);
      expect(search['normEndU16'], 26);
      expect(search['selectionSource'], 'search');
      expect(search['highlightText'], '国家图书馆');
      expect(search['logicalStartU16'], 21);
      expect(search['logicalEndU16'], 26);
      expect(search['clusterIds'], <int>[21, 22, 23, 24, 25]);

      final highlight = data['highlight'] as Map<String, Object?>;
      expect(highlight['selectionSource'], 'search');
      expect(highlight['highlightText'], '国家图书馆');
      expect(highlight['logicalRange'], <int>[21, 26]);
      final highlightQuads = highlight['highlightQuads'] as List<Object?>;
      expect(highlightQuads, hasLength(5));
      final reverseQuads = highlight['reverseQuads'] as List<Object?>;
      expect(reverseQuads, hasLength(2));
      expect(highlight['changedPixels'], greaterThan(0));
      expect(highlight['yellowWrites'], greaterThan(0));
      expect(highlight['blueWrites'], greaterThan(0));
      expect(highlight['markerWrites'], greaterThan(0));

      final image = highlight['annotatedImage'] as Map<String, Object?>;
      final imagePath = image['path'] as String;
      expect(File(imagePath).existsSync(), isTrue);
      final png = File(imagePath).readAsBytesSync();
      expect(png.length, image['bytes']);
      expect(png.sublist(0, 8), <int>[
        0x89,
        0x50,
        0x4E,
        0x47,
        0x0D,
        0x0A,
        0x1A,
        0x0A,
      ]);
      expect(image['sha256'], sha256Hex(png));
      expect(image['width'], 860);
      expect(image['height'], 400);
      final plain = highlight['plainImage'] as Map<String, Object?>;
      expect(File(plain['path'] as String).existsSync(), isTrue);
      expect(plain['sha256'], isNot(image['sha256']));

      final cancel = data['cancel'] as Map<String, Object?>;
      expect(cancel['cancelResults'], <int>[0, 1]);
      expect(cancel['preCancelState'], 'cancelled');
      expect(cancel['rasterStatus'], QwvStatus.cancelled);
      expect(cancel['afterCallState'], 'cancelled');
      expect(cancel['releaseResult'], 0);
      expect(cancel['handleUsable'], isTrue);

      final reopen = data['reopen'] as Map<String, Object?>;
      expect(reopen['pageCount'], 1);
      expect(reopen['textMatches'], isTrue);

      final json = result.toJson();
      expect(json['ok'], isTrue);
      expect(json['failedChecks'], 0);
      expect((json['checks'] as List<Object?>).length, result.checks.length);
      expect((json['steps'] as List<Object?>).length, result.steps.length);
    });

    test(
      'view rotation 90 rotates pixels, hit testing, selection and highlights',
      () {
        final normal = _runSession(outDir: outDir, rotate: 0);
        _expectAllChecksPass(normal);
        final rotatedDir = Directory(
          '${outDir.path}${Platform.pathSeparator}rot90',
        )..createSync();
        final rotated = _runSession(outDir: rotatedDir, rotate: 90);
        _expectAllChecksPass(rotated);

        final normalZoom = normal.data['zoomRotate'] as Map<String, Object?>;
        final rotatedZoom = rotated.data['zoomRotate'] as Map<String, Object?>;
        expect(rotatedZoom['viewRotation'], 90);
        final rotatedScreen = rotatedZoom['screen'] as Map<String, Object?>;
        expect(rotatedScreen['width'], 400);
        expect(rotatedScreen['height'], 860);
        final rotatedImage =
            (rotated.data['highlight']
                    as Map<String, Object?>)['annotatedImage']
                as Map<String, Object?>;
        expect(rotatedImage['width'], 400);
        expect(rotatedImage['height'], 860);
        expect(normalZoom['viewRotation'], 0);

        // A device point (x, y) moves to (deviceHeight - y, x) at 90 degrees.
        final normalHighlight =
            normal.data['highlight'] as Map<String, Object?>;
        final rotatedHighlight =
            rotated.data['highlight'] as Map<String, Object?>;
        final normalQuads = normalHighlight['highlightQuads'] as List<Object?>;
        final rotatedQuads =
            rotatedHighlight['highlightQuads'] as List<Object?>;
        expect(rotatedQuads, hasLength(normalQuads.length));
        for (var q = 0; q < normalQuads.length; q++) {
          final a = normalQuads[q] as List<Object?>;
          final b = rotatedQuads[q] as List<Object?>;
          for (var p = 0; p < a.length; p++) {
            final ap = (a[p] as List<Object?>).cast<double>();
            final bp = (b[p] as List<Object?>).cast<double>();
            expect(
              bp[0],
              closeTo(400 - ap[1], 1e-6),
              reason: 'quad $q corner $p x',
            );
            expect(bp[1], closeTo(ap[0], 1e-6), reason: 'quad $q corner $p y');
          }
        }
        final normalReverse = normalHighlight['reverseQuads'] as List<Object?>;
        final rotatedReverse =
            rotatedHighlight['reverseQuads'] as List<Object?>;
        expect(rotatedReverse, hasLength(normalReverse.length));

        final search = rotated.data['search'] as Map<String, Object?>;
        expect(search['highlightText'], '国家图书馆');
        final hit = rotated.data['hit'] as Map<String, Object?>;
        expect(hit['cluster'], 0);
        final cancel = rotated.data['cancel'] as Map<String, Object?>;
        expect(cancel['rasterStatus'], QwvStatus.cancelled);
      },
    );
  });

  group('reader failure modes', () {
    test('a real ABI 2 library is rejected before any document opens', () {
      final result = _runSession(outDir: outDir, libraryPath: _abi2Path());
      expect(result.ok, isFalse);
      expect(result.failedChecks, greaterThan(0));
      expect(result.data['library'], isNull);
      final error = result.checks.firstWhere((ReaderCheck c) => !c.ok);
      expect(error.step, 'error');
      expect(error.detail, contains('ABI 2'));
      expect(error.detail, contains('ABI 3'));
      expect(result.steps.single['ok'], isFalse);
    });

    test('a missing PDF is reported as an open failure, not a crash', () {
      final missing = '${outDir.path}${Platform.pathSeparator}missing.pdf';
      final result = _runSession(outDir: outDir, pdfPath: missing);
      expect(result.ok, isFalse);
      final failed = result.checks.where((ReaderCheck c) => !c.ok).toList();
      expect(failed, isNotEmpty);
      final error = failed.firstWhere((ReaderCheck c) => c.step == 'error');
      expect(error.step, 'error');
      expect(error.detail, isNotNull);
      expect(error.detail, contains('qwv_open_document'));
      final library = result.data['library'] as Map<String, Object?>;
      expect(library['abi'], 3);
    });

    test('a missing native library is reported without opening a document', () {
      final missing =
          '${outDir.path}${Platform.pathSeparator}missing'
          '${Platform.isWindows ? '.dll' : '.so'}';
      final result = _runSession(outDir: outDir, libraryPath: missing);
      expect(result.ok, isFalse);
      final error = result.checks.firstWhere((ReaderCheck c) => !c.ok);
      expect(error.step, 'error');
      expect(error.detail, contains('not found'));
    });
  });

  group('CLI entry point', () {
    test(
      'runs the sequence, writes report/annotated PNG and reports path + SHA-256',
      () {
        final packageDir = _packageDir();
        final fixture = _fixture('text${Platform.pathSeparator}cjk-lines.pdf');
        final cliOut = Directory('${outDir.path}${Platform.pathSeparator}cli')
          ..createSync();
        final expected = Platform.environment['QUIREWISE_EXPECT_SHA256'];
        final arguments = <String>[
          'run',
          'bin${Platform.pathSeparator}quirewise_reader.dart',
          '--pdf',
          fixture,
          '--lib',
          _libraryPath(),
          '--out',
          cliOut.path,
          '--zoom',
          '2.0',
          '--rotate',
          '0',
          '--query',
          '国家图书馆',
          if (expected != null && expected.isNotEmpty) ...<String>[
            '--expect-sha256',
            expected,
          ],
        ];
        final run = Process.runSync(
          Platform.resolvedExecutable,
          arguments,
          workingDirectory: packageDir,
        );
        final stdoutText = run.stdout.toString();
        final stderrText = run.stderr.toString();
        expect(
          run.exitCode,
          0,
          reason: 'stdout:\n$stdoutText\nstderr:\n$stderrText',
        );
        expect(stdoutText, contains('RESULT: PASS'));
        expect(stdoutText, contains('library=${_libraryPath()}'));
        expect(stdoutText, contains('abi=3 version=0.65.0'));
        if (expected != null && expected.isNotEmpty) {
          expect(stdoutText, contains('sha256=${expected.toLowerCase()}'));
        }
        expect(stdoutText, contains('checks:'));
        final reportFile = File(
          '${cliOut.path}${Platform.pathSeparator}report.json',
        );
        expect(reportFile.existsSync(), isTrue);
        final report =
            jsonDecode(utf8.decode(reportFile.readAsBytesSync()))
                as Map<String, dynamic>;
        expect(report['ok'], isTrue);
        expect(report['failedChecks'], 0);
        final library = report['library'] as Map<String, dynamic>;
        expect(library['path'], _libraryPath());
        expect(
          library['sha256'],
          sha256Hex(File(_libraryPath()).readAsBytesSync()),
        );
        final highlight = report['highlight'] as Map<String, dynamic>;
        expect(highlight['highlightText'], '国家图书馆');
        final image = highlight['annotatedImage'] as Map<String, dynamic>;
        final imagePath = image['path'] as String;
        expect(File(imagePath).existsSync(), isTrue);
        expect(image['sha256'], sha256Hex(File(imagePath).readAsBytesSync()));
        expect(image['width'], 860);
        expect(image['height'], 400);
        expect(stdoutText, contains('annotated=$imagePath'));
        expect(stdoutText, contains('report=${reportFile.path}'));
      },
    );
  });

  group('reduced-quality print policy', () {
    test('PRINT is capped at 150 dpi; VIEW and an owner session are not', () {
      final pdf = _fixture('permissions-print-reduced.pdf');
      final reduced = QuirewiseDocument.open(
        pdf,
        password: 'user',
        native: QuirewiseNative.load(libraryPath: _libraryPath()),
      );
      addTearDown(reduced.close);
      expect(
        reduced.securityInfo.printPermission,
        PrintPermission.reducedQuality,
      );
      expect(PrintPolicy.reducedQualityMaxDpi, 150.0);
      expect(PrintPolicy.pointsPerInch, 72.0);
      expect(
        PrintPolicy.reducedQualityMaxScale * PrintPolicy.pointsPerInch,
        closeTo(150.0, 1e-9),
      );

      // The 150 dpi boundary (scale 150/72) is a valid print path.
      final atLimit = reduced.raster(
        0,
        request: RasterRequest(
          purpose: RasterPurpose.print,
          scale: PrintPolicy.reducedQualityMaxScale,
        ),
      );
      expect(atLimit.purpose, RasterPurpose.print);
      expect(atLimit.pixels, isNotEmpty);
      final belowLimit = reduced.raster(
        0,
        request: const RasterRequest(purpose: RasterPurpose.print, scale: 2.0),
      );
      expect(belowLimit.purpose, RasterPurpose.print);

      // 4.0 scale is 288 dpi and must be refused with an actionable error.
      expect(
        () => reduced.raster(
          0,
          request: const RasterRequest(
            purpose: RasterPurpose.print,
            scale: 4.0,
          ),
        ),
        throwsA(
          isA<QuirewiseReducedQualityPrintException>()
              .having(
                (QuirewiseReducedQualityPrintException error) =>
                    error.requestedDpi,
                'requestedDpi',
                closeTo(288.0, 1e-9),
              )
              .having(
                (QuirewiseReducedQualityPrintException error) => error.maxDpi,
                'maxDpi',
                150.0,
              ),
        ),
      );

      // VIEW at 288 dpi is still allowed, so a reader can show the page.
      final highView = reduced.raster(
        0,
        request: const RasterRequest(purpose: RasterPurpose.view, scale: 4.0),
      );
      expect(highView.purpose, RasterPurpose.view);
      expect(highView.pixels, isNotEmpty);

      // An owner session has `allowed` permission and is not capped.
      final owner = QuirewiseDocument.open(
        pdf,
        password: 'owner',
        native: QuirewiseNative.load(libraryPath: _libraryPath()),
      );
      addTearDown(owner.close);
      expect(owner.securityInfo.printPermission, PrintPermission.allowed);
      expect(
        owner
            .raster(
              0,
              request: const RasterRequest(
                purpose: RasterPurpose.print,
                scale: 4.0,
              ),
            )
            .purpose,
        RasterPurpose.print,
      );
    });
  });
}
