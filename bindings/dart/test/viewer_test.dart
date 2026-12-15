import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

String fixture(String name) {
  for (final candidate in [
    'test/fixtures/$name',
    'bindings/dart/test/fixtures/$name',
  ]) {
    if (File(candidate).existsSync()) return File(candidate).absolute.path;
  }
  return File('test/fixtures/$name').absolute.path;
}

double _round(double value) => (value * 1e6).roundToDouble() / 1e6;

// Expected geometry for the 12 pages of geometry-labels-prefs.pdf. Raw boxes
// stay in user space; width/height are display points with /UserUnit once.
const _geometry =
    <
      ({
        List<double> media,
        List<double> crop,
        bool hasCrop,
        int rotation,
        double userUnit,
        double width,
        double height,
        String label,
      })
    >[
      (
        media: [0, 0, 300, 400],
        crop: [20, 30, 220, 330],
        hasCrop: true,
        rotation: 0,
        userUnit: 1,
        width: 200,
        height: 300,
        label: 'Cover 1',
      ),
      (
        media: [0, 0, 300, 400],
        crop: [20, 30, 220, 330],
        hasCrop: true,
        rotation: 90,
        userUnit: 1,
        width: 300,
        height: 200,
        label: 'Cover 2',
      ),
      (
        media: [0, 0, 300, 400],
        crop: [20, 30, 220, 330],
        hasCrop: true,
        rotation: 180,
        userUnit: 1,
        width: 200,
        height: 300,
        label: 'i',
      ),
      (
        media: [0, 0, 300, 400],
        crop: [20, 30, 220, 330],
        hasCrop: true,
        rotation: 270,
        userUnit: 1,
        width: 300,
        height: 200,
        label: 'ii',
      ),
      (
        media: [0, 0, 120, 80],
        crop: [10, 20, 110, 70],
        hasCrop: true,
        rotation: 0,
        userUnit: 2,
        width: 200,
        height: 100,
        label: 'IV',
      ),
      (
        media: [0, 0, 120, 80],
        crop: [10, 20, 110, 70],
        hasCrop: true,
        rotation: 90,
        userUnit: 2,
        width: 100,
        height: 200,
        label: 'V',
      ),
      (
        media: [0, 0, 120, 80],
        crop: [10, 20, 110, 70],
        hasCrop: true,
        rotation: 180,
        userUnit: 2,
        width: 200,
        height: 100,
        label: 'App-b',
      ),
      (
        media: [0, 0, 120, 80],
        crop: [10, 20, 110, 70],
        hasCrop: true,
        rotation: 270,
        userUnit: 2,
        width: 100,
        height: 200,
        label: 'App-c',
      ),
      (
        media: [10, 20, 210, 320],
        crop: [10, 20, 210, 320],
        hasCrop: false,
        rotation: 90,
        userUnit: 1,
        width: 300,
        height: 200,
        label: 'AA',
      ),
      (
        media: [10, 20, 210, 320],
        crop: [10, 20, 210, 320],
        hasCrop: false,
        rotation: 270,
        userUnit: 2,
        width: 600,
        height: 400,
        label: 'AB',
      ),
      (
        media: [0, 0, 300, 400],
        crop: [20, 30, 220, 330],
        hasCrop: true,
        rotation: 90,
        userUnit: 1,
        width: 300,
        height: 200,
        label: 'AC',
      ),
      (
        media: [0, 0, 300, 400],
        crop: [20, 30, 220, 330],
        hasCrop: true,
        rotation: 270,
        userUnit: 1,
        width: 300,
        height: 200,
        label: 'AD',
      ),
    ];

void _expectBox(PdfRect? actual, List<double> expected, String label) {
  expect(actual, isNotNull, reason: '$label: missing raw box');
  expect(
    [actual!.x0, actual.y0, actual.x1, actual.y1].map(_round).toList(),
    expected,
    reason: label,
  );
}

void main() {
  final library = QuirewiseBindings.tryLoad();

  test(
    'geometry, labels and preferences stay optional on older ABI 2 libraries',
    () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      final hasGeometry = library?.supportsPageInfoEx ?? false;
      final hasPrefs = library?.supportsViewerPreferences ?? false;
      final hasLabels = library?.supportsPageLabels ?? false;

      await source.open(fixture('geometry-labels-prefs.pdf'));
      final page = await source.pageInfo(0);
      // width/height/rotation always come from the historical qwv_page_info.
      expect(page.index, 0);
      expect(page.width, 200);
      expect(page.height, 300);
      expect(page.rotation, 0);
      if (hasGeometry) {
        _expectBox(page.mediaBox, [0, 0, 300, 400], 'mediaBox');
        _expectBox(page.cropBox, [20, 30, 220, 330], 'cropBox');
        expect(page.hasCropBox, isTrue);
        expect(page.userUnit, 1);
      } else {
        expect(page.mediaBox, isNull);
        expect(page.cropBox, isNull);
        expect(page.hasCropBox, isNull);
        expect(page.userUnit, isNull);
      }
      // Logical label is not the real index. It is only known when the library
      // exports the labels query; an older library must not fake "1".
      expect(page.label, hasLabels ? 'Cover 1' : isNull);
      expect(await source.pageLabels(), hasLabels ? isA<PageLabels>() : isNull);
      expect(
        await source.viewerPreferences(),
        hasPrefs ? isA<ViewerPreferences>() : isNull,
      );
      if (!hasGeometry) {
        expect(
          () => page.userRectToDisplay(const PdfRect(30, 40, 90, 120)),
          throwsStateError,
        );
      }
    },
    skip: library == null ? '需要 ABI 2 的 quirewise 动态库' : false,
  );

  if (library == null || !library.supportsPageInfoEx) return;

  group('page geometry (CropBox + Rotate + UserUnit once)', () {
    test('raw boxes, display size and labels of all 12 pages', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      final info = await source.open(fixture('geometry-labels-prefs.pdf'));
      expect(info.pageCount, 12);

      for (var i = 0; i < _geometry.length; i++) {
        final expected = _geometry[i];
        final page = await source.pageInfo(i);
        expect(page.index, i, reason: 'real 0-based page index');
        _expectBox(page.mediaBox, expected.media, 'page $i MediaBox');
        _expectBox(page.cropBox, expected.crop, 'page $i CropBox');
        expect(page.hasCropBox, expected.hasCrop, reason: 'page $i hasCropBox');
        expect(page.rotation, expected.rotation, reason: 'page $i rotation');
        expect(page.userUnit, expected.userUnit, reason: 'page $i userUnit');
        // width/height already include UserUnit once; never multiply again.
        expect(page.width, expected.width, reason: 'page $i width');
        expect(page.height, expected.height, reason: 'page $i height');
        expect(page.label, expected.label, reason: 'page $i logical label');
      }
      await expectLater(source.pageInfo(12), throwsA(isA<EngineException>()));
    });

    test(
      'user/display conversion and round trip apply rotate/UserUnit once',
      () async {
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        await source.open(fixture('geometry-labels-prefs.pdf'));

        // page 1: /Rotate 90, crop [20 30 220 330], UserUnit 1.
        final p1 = await source.pageInfo(1);
        expect(
          p1.userRectToDisplay(const PdfRect(30, 40, 90, 120)).toString(),
          const PdfRect(10, 10, 90, 70).toString(),
        );
        expect(
          p1.displayRectToUser(const PdfRect(10, 10, 90, 70)).toString(),
          const PdfRect(30, 40, 90, 120).toString(),
        );

        // page 5: /Rotate 90, crop [10 20 110 70], UserUnit 2. This is the U04
        // userunit2-rot90 blue block [70 25 100 45] -> display [10 120 50 180].
        final p5 = await source.pageInfo(5);
        expect(
          p5.userRectToDisplay(const PdfRect(70, 25, 100, 45)).toString(),
          const PdfRect(10, 120, 50, 180).toString(),
        );
        expect(
          p5.displayRectToUser(const PdfRect(10, 120, 50, 180)).toString(),
          const PdfRect(70, 25, 100, 45).toString(),
        );

        // page 9: no /CropBox, /Rotate 270, UserUnit 2, display 600x400.
        final p9 = await source.pageInfo(9);
        expect(
          p9.userRectToDisplay(const PdfRect(20, 30, 60, 80)).toString(),
          const PdfRect(480, 300, 580, 380).toString(),
        );
        expect(
          p9.displayRectToUser(const PdfRect(480, 300, 580, 380)).toString(),
          const PdfRect(20, 30, 60, 80).toString(),
        );
        // Full display page maps back to the raw effective CropBox.
        expect(
          p9.displayRectToUser(const PdfRect(0, 0, 600, 400)).toString(),
          const PdfRect(10, 20, 210, 320).toString(),
        );
        // The same conversion works for every page's known block.
        for (final (index, user, display) in const [
          (0, PdfRect(30, 40, 90, 120), PdfRect(10, 210, 70, 290)),
          (2, PdfRect(30, 40, 90, 120), PdfRect(130, 10, 190, 90)),
          (3, PdfRect(30, 40, 90, 120), PdfRect(210, 130, 290, 190)),
          (4, PdfRect(20, 30, 50, 60), PdfRect(20, 20, 80, 80)),
          (6, PdfRect(20, 30, 50, 60), PdfRect(120, 20, 180, 80)),
          (7, PdfRect(20, 30, 50, 60), PdfRect(20, 120, 80, 180)),
          (8, PdfRect(20, 30, 60, 80), PdfRect(10, 10, 60, 50)),
        ]) {
          final page = await source.pageInfo(index);
          expect(
            page.userRectToDisplay(user).toString(),
            display.toString(),
            reason: 'page $index user -> display',
          );
          expect(
            page.displayRectToUser(display).toString(),
            user.toString(),
            reason: 'page $index display -> user',
          );
        }
      },
    );
  });

  group('logical page labels are separate from the real page index', () {
    test('all styles, prefixes, /St and default numbering', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      await source.open(fixture('geometry-labels-prefs.pdf'));

      final labels = await source.pageLabels();
      expect(labels, isNotNull);
      final resolved = labels!;
      expect(resolved.ranges.length, 5);
      expect(
        resolved.ranges
            .map((r) => (r.startPage, r.style, r.startNumber, r.prefix))
            .toList(),
        [
          (0, PageLabelStyle.decimal, 1, 'Cover '),
          (2, PageLabelStyle.lowerRoman, 1, ''),
          (4, PageLabelStyle.upperRoman, 4, ''),
          (6, PageLabelStyle.lowerAlpha, 2, 'App-'),
          (8, PageLabelStyle.upperAlpha, 27, ''),
        ],
      );
      expect(
        [for (var i = 0; i < 12; i++) resolved.labelFor(i)],
        [
          'Cover 1',
          'Cover 2',
          'i',
          'ii',
          'IV',
          'V',
          'App-b',
          'App-c',
          'AA',
          'AB',
          'AC',
          'AD',
        ],
      );
      // Real index 2 is not the logical label "i"; `index` never changes.
      final page2 = await source.pageInfo(2);
      expect(page2.index, 2);
      expect(page2.label, 'i');
      expect(resolved.labelFor(2), 'i');
      expect(() => resolved.labelFor(-1), throwsRangeError);
    });

    test(
      'pages before the first range use the default decimal labels',
      () async {
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        await source.open(fixture('page-labels-gap.pdf'));
        final labels = await source.pageLabels();
        expect(labels, isNotNull);
        final resolved = labels!;
        expect(resolved.ranges.length, 1);
        expect(resolved.ranges.single.startPage, 2);
        expect(resolved.ranges.single.startNumber, 5);
        expect(resolved.ranges.single.prefix, 'P-');
        expect(
          [for (var i = 0; i < 4; i++) resolved.labelFor(i)],
          ['1', '2', 'P-5', 'P-6'],
        );
        expect(
          [for (var i = 0; i < 4; i++) (await source.pageInfo(i)).label],
          ['1', '2', 'P-5', 'P-6'],
        );
      },
    );

    test(
      'no /PageLabels returns empty ranges and decimal default labels',
      () async {
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        await source.open(fixture('prefs-appdefault.pdf'));
        final labels = await source.pageLabels();
        expect(labels, isNotNull);
        final resolved = labels!;
        expect(resolved.isEmpty, isTrue);
        expect(resolved.labelFor(0), '1');
        final page = await source.pageInfo(0);
        expect(page.index, 0);
        expect(page.label, '1');
      },
    );

    test('formatter edge cases (roman/alpha boundaries, duplicates, /St)', () {
      const labels = PageLabels([
        PageLabelRange(
          startPage: 0,
          style: PageLabelStyle.upperRoman,
          startNumber: 3999,
          prefix: '',
        ),
        PageLabelRange(
          startPage: 2,
          style: PageLabelStyle.lowerAlpha,
          startNumber: 26,
          prefix: 'x',
        ),
        PageLabelRange(
          startPage: 4,
          style: PageLabelStyle.upperAlpha,
          startNumber: 52,
          prefix: '',
        ),
        PageLabelRange(
          startPage: 6,
          style: PageLabelStyle.decimal,
          startNumber: 0,
          prefix: '',
        ),
        // Duplicate start page: the later range wins.
        PageLabelRange(
          startPage: 6,
          style: PageLabelStyle.decimal,
          startNumber: 9,
          prefix: 'dup-',
        ),
      ]);
      expect(labels.labelFor(0), 'MMMCMXCIX');
      expect(labels.labelFor(1), '4000'); // beyond 3999 falls back to decimal
      expect(labels.labelFor(2), 'xz');
      expect(labels.labelFor(3), 'xaa');
      expect(labels.labelFor(4), 'AZ');
      expect(labels.labelFor(5), 'BA');
      expect(labels.labelFor(6), 'dup-9');
      expect(labels.labelFor(7), 'dup-10');
      expect(
        const PageLabels([]).labelFor(4),
        '5',
        reason: 'no labels -> PDF default decimal 1-based',
      );
      const negative = PageLabels([
        PageLabelRange(
          startPage: 0,
          style: PageLabelStyle.decimal,
          startNumber: -2,
          prefix: 'n',
        ),
      ]);
      expect(negative.labelFor(0), 'n-2');
    });

    test('labels cache is cleared when another document opens', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      await source.open(fixture('geometry-labels-prefs.pdf'));
      expect((await source.pageInfo(0)).label, 'Cover 1');
      await source.open(fixture('page-labels-gap.pdf'));
      expect((await source.pageInfo(2)).label, 'P-5');
      await source.close();
      await source.open(fixture('prefs-appdefault.pdf'));
      expect((await source.pageInfo(0)).label, '1');
    });
  });

  group('/ViewerPreferences is independent of print permission', () {
    test('main fixture reports all values and /PrintScaling /None', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      await source.open(fixture('geometry-labels-prefs.pdf'));
      final prefs = await source.viewerPreferences();
      expect(prefs, isNotNull);
      final resolved = prefs!;
      expect(resolved.hideToolbar, isTrue);
      expect(resolved.hideMenubar, isTrue);
      expect(resolved.hideWindowUi, isTrue);
      expect(resolved.fitWindow, isTrue);
      expect(resolved.displayDocTitle, isTrue);
      expect(resolved.direction, 1);
      expect(resolved.printScalingNone, isTrue);
    });

    test(
      'AppDefault is not None and missing keys are known defaults',
      () async {
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        await source.open(fixture('prefs-appdefault.pdf'));
        final prefs = await source.viewerPreferences();
        expect(prefs, isNotNull);
        final resolved = prefs!;
        expect(resolved.printScalingNone, isFalse);
        expect(resolved.direction, 0);
        expect(resolved.hideToolbar, isFalse);
        expect(resolved.hideMenubar, isFalse);
        expect(resolved.hideWindowUi, isFalse);
        expect(resolved.fitWindow, isFalse);
        expect(resolved.displayDocTitle, isFalse);
      },
    );
  });

  group('locked documents', () {
    test(
      'geometry, labels and preferences require an unlocked handle',
      () async {
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        await source.open(fixture('encrypted-rc4.pdf'));
        await expectLater(
          source.pageInfo(0),
          throwsA(
            isA<EngineException>().having(
              (error) => error.code,
              'code',
              EngineErrorCode.locked,
            ),
          ),
        );
        await expectLater(
          source.viewerPreferences(),
          throwsA(
            isA<EngineException>().having(
              (error) => error.code,
              'code',
              EngineErrorCode.locked,
            ),
          ),
        );
        await expectLater(
          source.pageLabels(),
          throwsA(
            isA<EngineException>().having(
              (error) => error.code,
              'code',
              EngineErrorCode.locked,
            ),
          ),
        );
      },
    );

    test(
      'unlocking exposes the same geometry, labels and preferences',
      () async {
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        await source.open(fixture('encrypted-rc4.pdf'), password: 'secret');
        final page = await source.pageInfo(0);
        expect(page.width, 595);
        expect(page.height, 842);
        expect(page.rotation, 0);
        expect(page.label, '1');
        final prefs = await source.viewerPreferences();
        expect(prefs, isNotNull);
        final resolvedPrefs = prefs!;
        expect(resolvedPrefs.printScalingNone, isFalse);
        final labels = await source.pageLabels();
        expect(labels, isNotNull);
        expect(labels!.isEmpty, isTrue);
      },
    );
  });
}
