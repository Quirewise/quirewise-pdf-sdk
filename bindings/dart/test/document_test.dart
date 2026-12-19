// Document opening, geometry, labels, preferences, outline, metadata,
// content flags, page analysis, permissions, repair, UTF-8 paths and reopen.
// Every test uses the real ABI 3 shared library.
import 'dart:convert';
import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

import 'support.dart';

QuirewiseDocument openFixture(
  String name, {
  String? password,
  RepairLevel repairLevel = RepairLevel.none,
  FontPolicy? fontPolicy,
}) => QuirewiseDocument.open(
  fixture(name),
  password: password,
  repairLevel: repairLevel,
  fontPolicy: fontPolicy,
  native: testNative(),
);

// --- synthetic PDF helpers for /Info metadata tests -------------------------

List<int> _hex(List<int> raw) =>
    '<${raw.map((b) => b.toRadixString(16).padLeft(2, '0').toUpperCase()).join()}>'
        .codeUnits;

List<int> _utf16(String text) {
  final out = <int>[0xFE, 0xFF];
  for (final unit in text.codeUnits) {
    out.add((unit >> 8) & 0xFF);
    out.add(unit & 0xFF);
  }
  return out;
}

List<int> _utf8bom(String text) => <int>[
  0xEF,
  0xBB,
  0xBF,
  ...utf8.encode(text),
];

List<int> _info(List<(String, List<int>)> fields) {
  final out = <int>[];
  void add(String text) => out.addAll(text.codeUnits);
  add('<<');
  for (final (key, value) in fields) {
    add(' /$key ');
    out.addAll(value);
  }
  add(' >>');
  return out;
}

List<int> _buildPdf({
  List<int>? info,
  List<int>? infoObject,
  int width = 200,
  int height = 300,
}) {
  const content = 'q 0 0 1 rg 20 20 80 60 re f Q';
  final objects = <int, List<int>>{
    1: '<< /Type /Catalog /Pages 2 0 R >>'.codeUnits,
    2: '<< /Type /Pages /Kids [3 0 R] /Count 1 >>'.codeUnits,
    3:
        '<< /Type /Page /Parent 2 0 R /MediaBox [0 0 $width $height] '
                '/Resources << >> /Contents 5 0 R >>'
            .codeUnits,
    5: '<< /Length ${content.length} >>\nstream\n$content\nendstream'.codeUnits,
  };
  if (infoObject != null) {
    objects[4] = infoObject;
  } else if (info != null) {
    objects[4] = info;
  }
  final pdf = <int>[
    ...latin1.encode('%PDF-1.4\n'),
    0x25,
    0xE2,
    0xE3,
    0xCF,
    0xD3,
    0x0A,
  ];
  final offsets = <int, int>{};
  for (final number in objects.keys.toList()..sort()) {
    offsets[number] = pdf.length;
    pdf.addAll('$number 0 obj\n'.codeUnits);
    pdf.addAll(objects[number]!);
    pdf.addAll('\nendobj\n'.codeUnits);
  }
  final xref = pdf.length;
  pdf.addAll('xref\n0 6\n0000000000 65535 f \n'.codeUnits);
  for (var number = 1; number <= 5; number++) {
    final offset = offsets[number];
    if (offset == null) {
      pdf.addAll('0000000000 65535 f \n'.codeUnits);
    } else {
      pdf.addAll('${offset.toString().padLeft(10, '0')} 00000 n \n'.codeUnits);
    }
  }
  final infoEntry = objects.containsKey(4) ? ' /Info 4 0 R' : '';
  pdf.addAll(
    'trailer\n<< /Size 6 /Root 1 0 R$infoEntry >>\nstartxref\n$xref\n%%EOF\n'
        .codeUnits,
  );
  return pdf;
}

// --- expected geometry of the 12-page fixture -------------------------------

typedef _GeometryExpectation = ({
  List<double> media,
  List<double> crop,
  bool hasCrop,
  int rotation,
  double userUnit,
  double width,
  double height,
  String label,
});

const List<_GeometryExpectation> _geometry = <_GeometryExpectation>[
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

void _expectBox(PdfRect actual, List<double> expected, String label) {
  expect(
    <double>[actual.x0, actual.y0, actual.x1, actual.y1],
    expected,
    reason: label,
  );
}

void _expectNear(
  double actual,
  double expected,
  String label, [
  double eps = 1e-9,
]) {
  expect(actual, closeTo(expected, eps), reason: label);
}

void main() {
  group('document lifetime and page geometry', () {
    test(
      'open, page count, geometry, labels and preferences of all 12 pages',
      () {
        final document = openFixture('geometry-labels-prefs.pdf');
        addTearDown(document.close);
        expect(document.isOpen, isTrue);
        expect(document.pageCount, 12);
        expect(document.documentBytes, greaterThan(0));
        expect(document.repairCount, 0);
        expect(document.lockState, DocumentLockState.unlocked);

        final security = document.securityInfo;
        expect(security.encryption, DocumentEncryption.none);
        expect(security.lockState, DocumentLockState.unlocked);
        expect(security.printPermission, PrintPermission.allowed);
        expect(security.session, DocumentSession.none);
        expect(security.encrypted, isFalse);

        for (var i = 0; i < _geometry.length; i++) {
          final expected = _geometry[i];
          final page = document.pageGeometry(i);
          expect(page.index, i);
          _expectBox(page.mediaBox, expected.media, 'page $i MediaBox');
          _expectBox(page.cropBox, expected.crop, 'page $i CropBox');
          expect(
            page.hasCropBox,
            expected.hasCrop,
            reason: 'page $i hasCropBox',
          );
          expect(page.rotation, expected.rotation, reason: 'page $i rotation');
          _expectNear(page.userUnit, expected.userUnit, 'page $i userUnit');
          _expectNear(page.width, expected.width, 'page $i width');
          _expectNear(page.height, expected.height, 'page $i height');
          expect(document.pageLabels.labelFor(i), expected.label);
        }

        final labels = document.pageLabels;
        expect(labels.ranges, hasLength(5));
        expect(
          labels.ranges
              .map((r) => (r.startPage, r.style, r.startNumber, r.prefix))
              .toList(),
          <(int, PageLabelStyle, int, String)>[
            (0, PageLabelStyle.decimal, 1, 'Cover '),
            (2, PageLabelStyle.lowerRoman, 1, ''),
            (4, PageLabelStyle.upperRoman, 4, ''),
            (6, PageLabelStyle.lowerAlpha, 2, 'App-'),
            (8, PageLabelStyle.upperAlpha, 27, ''),
          ],
        );
        expect(
          <String>[for (var i = 0; i < 12; i++) labels.labelFor(i)],
          <String>[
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
        expect(() => labels.labelFor(-1), throwsRangeError);

        final prefs = document.viewPreferences;
        expect(prefs.hideToolbar, isTrue);
        expect(prefs.hideMenubar, isTrue);
        expect(prefs.hideWindowUi, isTrue);
        expect(prefs.fitWindow, isTrue);
        expect(prefs.displayDocTitle, isTrue);
        expect(prefs.direction, 1);
        expect(prefs.printScalingNone, isTrue);
      },
    );

    test('user/display conversion applies rotation and /UserUnit once', () {
      final document = openFixture('geometry-labels-prefs.pdf');
      addTearDown(document.close);

      // Rotation 0: lower-left user corner maps to the display lower-left.
      final p0 = document.pageGeometry(0);
      var display = p0.userRectToDisplay(const PdfRect(20, 30, 220, 330));
      _expectBox(display, [0, 0, 200, 300], 'page 0 full crop display');
      var back = p0.displayRectToUser(display);
      _expectBox(back, [20, 30, 220, 330], 'page 0 full crop user');
      expect(
        p0.userRectToDisplay(const PdfRect(20, 30, 20, 30)),
        const PdfRect(0, 300, 0, 300),
      );

      // Rotation 90: user (x0, y0) moves to display top-left.
      final p1 = document.pageGeometry(1);
      display = p1.userRectToDisplay(const PdfRect(20, 30, 220, 330));
      _expectBox(display, [0, 0, 300, 200], 'page 1 full crop display');
      back = p1.displayRectToUser(display);
      _expectBox(back, [20, 30, 220, 330], 'page 1 full crop user');

      // /UserUnit 2 applies exactly once.
      final p4 = document.pageGeometry(4);
      display = p4.userRectToDisplay(const PdfRect(10, 20, 110, 70));
      _expectBox(display, [0, 0, 200, 100], 'page 4 userUnit display');

      // Rotation 90 with /UserUnit 2: 50 x 200 display.
      final p5 = document.pageGeometry(5);
      display = p5.userRectToDisplay(const PdfRect(10, 20, 60, 45));
      _expectBox(display, [0, 0, 50, 100], 'page 5 half crop display');

      // Full round trip for every page inside its effective crop box.
      for (var i = 0; i < _geometry.length; i++) {
        final page = document.pageGeometry(i);
        final crop = page.effectiveCropBox;
        final probe = PdfRect(
          crop.x0 + crop.width * 0.2,
          crop.y0 + crop.height * 0.3,
          crop.x0 + crop.width * 0.8,
          crop.y0 + crop.height * 0.9,
        );
        final shown = page.userRectToDisplay(probe);
        final restored = page.displayRectToUser(shown);
        _expectNear(restored.x0, probe.x0, 'page $i round trip x0');
        _expectNear(restored.y0, probe.y0, 'page $i round trip y0');
        _expectNear(restored.x1, probe.x1, 'page $i round trip x1');
        _expectNear(restored.y1, probe.y1, 'page $i round trip y1');
        expect(shown.x0, greaterThanOrEqualTo(-1e-9));
        expect(shown.y0, greaterThanOrEqualTo(-1e-9));
        expect(shown.x1, lessThanOrEqualTo(page.width + 1e-9));
        expect(shown.y1, lessThanOrEqualTo(page.height + 1e-9));
      }
    });

    test(
      'crop box, rotation and user unit from rotated.pdf and cropbox.pdf',
      () {
        final rotated = openFixture('rotated.pdf');
        addTearDown(rotated.close);
        final rp = rotated.pageGeometry(0);
        expect(rp.rotation, 90);
        expect(rp.hasCropBox, isFalse);
        _expectNear(rp.width, rp.mediaBox.height, 'rotated display width');
        _expectNear(rp.height, rp.mediaBox.width, 'rotated display height');

        final cropped = openFixture('cropbox.pdf');
        addTearDown(cropped.close);
        final cp = cropped.pageGeometry(0);
        expect(cp.hasCropBox, isTrue);
        expect(cp.cropBox.x0, greaterThan(cp.mediaBox.x0));
        _expectNear(
          cp.width,
          cp.cropBox.width * cp.userUnit,
          'crop display width',
        );
      },
    );

    test('out-of-range page queries fail with invalid_argument', () {
      final document = openFixture('geometry-labels-prefs.pdf');
      addTearDown(document.close);
      expect(
        () => document.pageGeometry(12),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => document.pageContentFlags(99),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => document.pageAnalysis(99),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => document.textSnapshot(12),
        throwsStatus(QwvStatus.invalidArgument),
      );
    });
  });

  group('page labels and preferences without /PageLabels', () {
    test('pages before the first range use decimal default labels', () {
      final document = openFixture('page-labels-gap.pdf');
      addTearDown(document.close);
      final labels = document.pageLabels;
      expect(labels.ranges, hasLength(1));
      expect(labels.ranges.single.startPage, 2);
      expect(labels.ranges.single.startNumber, 5);
      expect(labels.ranges.single.prefix, 'P-');
      expect(
        <String>[for (var i = 0; i < 4; i++) labels.labelFor(i)],
        <String>['1', '2', 'P-5', 'P-6'],
      );
    });

    test(
      'absent /PageLabels yields empty ranges and /PrintScaling is a preference',
      () {
        final plain = openFixture('prefs-appdefault.pdf');
        addTearDown(plain.close);
        expect(plain.pageLabels.isEmpty, isTrue);
        expect(plain.pageLabels.labelFor(0), '1');
        expect(plain.securityInfo.printPermission, PrintPermission.allowed);
        expect(plain.viewPreferences.printScalingNone, isFalse);

        final scaling = openFixture('print-scaling-none.pdf');
        addTearDown(scaling.close);
        expect(scaling.viewPreferences.printScalingNone, isTrue);
        expect(scaling.securityInfo.printPermission, PrintPermission.allowed);
      },
    );

    test('PageLabels formatter handles roman and alpha boundaries', () {
      const labels = PageLabels(<PageLabelRange>[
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
          startNumber: 9,
          prefix: 'dup-',
        ),
        PageLabelRange(
          startPage: 6,
          style: PageLabelStyle.decimal,
          startNumber: 9,
          prefix: 'dup-',
        ),
      ]);
      expect(labels.labelFor(0), 'MMMCMXCIX');
      expect(labels.labelFor(1), '4000');
      expect(labels.labelFor(2), 'xz');
      expect(labels.labelFor(3), 'xaa');
      expect(labels.labelFor(4), 'AZ');
      expect(labels.labelFor(5), 'BA');
      expect(labels.labelFor(6), 'dup-9');
      expect(labels.labelFor(7), 'dup-10');
    });
  });

  group('outline and bookmarks', () {
    test(
      'flattened outline entries, absent metadata and empty content flags',
      () {
        final document = openFixture('bookmarks.pdf');
        addTearDown(document.close);
        expect(document.pageCount, 2);
        final page = document.pageGeometry(0);
        _expectNear(page.width, 200, 'bookmarks width');
        _expectNear(page.height, 200, 'bookmarks height');
        expect(page.rotation, 0);
        expect(page.hasCropBox, isFalse);
        _expectNear(page.userUnit, 1, 'bookmarks userUnit');

        final metadata = document.metadata;
        expect(metadata.infoState, MetadataInfoState.absent);
        expect(metadata.title.state, MetadataFieldState.absent);
        expect(metadata.title.value, isNull);
        expect(document.title, isNull);

        final prefs = document.viewPreferences;
        expect(prefs.hideToolbar, isFalse);
        expect(prefs.printScalingNone, isFalse);

        final flags = document.pageContentFlags(0);
        expect(flags.hasText, isFalse);
        expect(flags.hasVisibleText, isFalse);
        expect(flags.hasSearchableText, isFalse);
        expect(flags.hasTransparency, isFalse);
        expect(flags.unknownReason, 0);

        final outline = document.outline;
        expect(outline, hasLength(2));
        expect(outline[0].title, 'Chapter One');
        expect(outline[0].pageIndex, 1);
        expect(outline[0].hasDestination, isTrue);
        expect(outline[0].hasXy, isTrue);
        _expectNear(outline[0].y, 100.0, 'outline y');
        expect(outline[0].depth, 0);
        expect(outline[1].title, 'Chapter Two');
        expect(outline[1].pageIndex, 0);
        expect(outline[1].hasDestination, isTrue);

        expect(document.pageLabels.isEmpty, isTrue);
        expect(document.pageLabels.labelFor(0), '1');
      },
    );
  });

  group('document metadata', () {
    late Directory dir;
    setUp(() {
      dir = Directory.systemTemp.createTempSync('quirewise-metadata-');
    });
    tearDown(() {
      dir.deleteSync(recursive: true);
    });
    File writePdf(String name, List<int> bytes) =>
        File('${dir.path}${Platform.pathSeparator}$name')
          ..writeAsBytesSync(bytes);

    test('rich UTF-16 / UTF-8 BOM / PDFDoc fields survive close', () {
      final pdf = writePdf(
        'rich.pdf',
        _buildPdf(
          info: _info(<(String, List<int>)>[
            ('Title', _hex(_utf16('文档标题：四季'))),
            ('Author', _hex(_utf16('李雷'))),
            ('Subject', _hex(_utf8bom('主题：四季'))),
            ('Keywords', _hex(latin1.encode('four,seasons'))),
            ('Creator', _hex(_utf16('Quirewise 测试'))),
            ('Producer', _hex(_utf16('Quirewise SDK'))),
            ('CreationDate', _hex(latin1.encode("D:20261215153000+08'00'"))),
            ('ModDate', _hex(latin1.encode('D:20261215073000Z'))),
          ]),
        ),
      );
      final document = QuirewiseDocument.open(pdf.path, native: testNative());
      final metadata = document.metadata;
      expect(document.pageCount, 1);
      expect(document.pageGeometry(0).width, 200);
      expect(metadata.infoState, MetadataInfoState.present);
      expect(metadata.title.state, MetadataFieldState.present);
      expect(metadata.title.value, '文档标题：四季');
      expect(document.title, '文档标题：四季');
      expect(metadata.author.value, '李雷');
      expect(metadata.subject.value, '主题：四季');
      expect(metadata.keywords.value, 'four,seasons');
      expect(metadata.creator.value, 'Quirewise 测试');
      expect(metadata.producer.value, 'Quirewise SDK');
      expect(metadata.created.value, "D:20261215153000+08'00'");
      expect(metadata.modified.value, 'D:20261215073000Z');
      document.close();
      // Dart copies remain valid after close.
      expect(metadata.title.value, '文档标题：四季');
      expect(metadata.author.value, '李雷');
      expect(metadata.created.value, "D:20261215153000+08'00'");
    });

    test('absent, missing, empty and whitespace fields stay distinct', () {
      final noInfo = writePdf('no-info.pdf', _buildPdf());
      final missing = writePdf(
        'missing.pdf',
        _buildPdf(
          info: _info(<(String, List<int>)>[
            ('Subject', _hex(latin1.encode('only subject'))),
          ]),
        ),
      );
      final empty = writePdf(
        'empty.pdf',
        _buildPdf(
          info: _info(<(String, List<int>)>[
            ('Title', '()'.codeUnits),
            ('Author', '()'.codeUnits),
            ('Subject', '(   )'.codeUnits),
            ('Keywords', 'null'.codeUnits),
          ]),
        ),
      );

      final noInfoDoc = QuirewiseDocument.open(
        noInfo.path,
        native: testNative(),
      );
      addTearDown(noInfoDoc.close);
      final noInfoMeta = noInfoDoc.metadata;
      expect(noInfoMeta.infoState, MetadataInfoState.absent);
      expect(noInfoMeta.title.state, MetadataFieldState.absent);
      expect(noInfoMeta.title.value, isNull);
      expect(noInfoDoc.title, isNull);

      final missingDoc = QuirewiseDocument.open(
        missing.path,
        native: testNative(),
      );
      addTearDown(missingDoc.close);
      final missingMeta = missingDoc.metadata;
      expect(missingMeta.infoState, MetadataInfoState.present);
      expect(missingMeta.title.state, MetadataFieldState.absent);
      expect(missingMeta.author.state, MetadataFieldState.absent);
      expect(missingMeta.subject.value, 'only subject');
      expect(missingDoc.author, isNull);

      final emptyDoc = QuirewiseDocument.open(empty.path, native: testNative());
      addTearDown(emptyDoc.close);
      final emptyMeta = emptyDoc.metadata;
      expect(emptyMeta.infoState, MetadataInfoState.present);
      expect(emptyMeta.title.state, MetadataFieldState.empty);
      expect(emptyMeta.title.value, '');
      expect(emptyDoc.title, '');
      expect(emptyMeta.author.state, MetadataFieldState.empty);
      expect(emptyDoc.author, '');
      expect(emptyMeta.subject.state, MetadataFieldState.present);
      expect(emptyMeta.subject.value, '   ');
      expect(emptyMeta.keywords.state, MetadataFieldState.absent);
      expect(emptyMeta.keywords.value, isNull);
    });

    test(
      'PDFDocEncoding, name objects and damaged UTF-16 decode predictably',
      () {
        final pdfdoc = writePdf(
          'pdfdoc.pdf',
          _buildPdf(
            info: _info(<(String, List<int>)>[
              ('Title', _hex(latin1.encode('Café'))),
              ('Subject', _hex(<int>[0x80])),
            ]),
          ),
        );
        final names = writePdf(
          'names.pdf',
          _buildPdf(
            info: _info(<(String, List<int>)>[
              ('Title', '/MyTitle'.codeUnits),
              ('Author', '/JaneDoe'.codeUnits),
            ]),
          ),
        );
        final damaged = writePdf(
          'damaged.pdf',
          _buildPdf(
            info: _info(<(String, List<int>)>[
              ('Title', _hex(<int>[0xFE, 0xFF, 0xD8, 0x00, 0x00, 0x41])),
              ('Author', _hex(<int>[0xFE, 0xFF, 0x00, 0x41, 0x00])),
              (
                'Subject',
                _hex(<int>[0xFE, 0xFF, 0x00, 0x41, 0x00, 0x00, 0x00, 0x42]),
              ),
            ]),
          ),
        );
        final pdfdocDoc = QuirewiseDocument.open(
          pdfdoc.path,
          native: testNative(),
        );
        addTearDown(pdfdocDoc.close);
        final pdfdocMeta = pdfdocDoc.metadata;
        expect(pdfdocMeta.title.state, MetadataFieldState.present);
        expect(pdfdocMeta.title.value, 'Café');
        expect(pdfdocMeta.subject.value, '\u2022');

        final namesDoc = QuirewiseDocument.open(
          names.path,
          native: testNative(),
        );
        addTearDown(namesDoc.close);
        final namesMeta = namesDoc.metadata;
        expect(namesMeta.title.value, 'MyTitle');
        expect(namesMeta.author.value, 'JaneDoe');

        final damagedDoc = QuirewiseDocument.open(
          damaged.path,
          native: testNative(),
        );
        addTearDown(damagedDoc.close);
        final damagedMeta = damagedDoc.metadata;
        expect(damagedMeta.title.state, MetadataFieldState.present);
        expect(damagedMeta.title.value, '\uFFFDA');
        expect(damagedMeta.author.value, 'A');
        expect(damagedMeta.subject.state, MetadataFieldState.invalid);
        expect(damagedMeta.subject.value, isNull);
      },
    );

    test('damaged or oversized optional fields do not block page access', () {
      final invalid = writePdf(
        'invalid.pdf',
        _buildPdf(
          info: _info(<(String, List<int>)>[
            ('Title', '12345'.codeUnits),
            ('Author', '[(a)]'.codeUnits),
            ('Subject', 'true'.codeUnits),
            ('Keywords', 'null'.codeUnits),
            ('Creator', _hex(<int>[0xEF, 0xBB, 0xBF, 0xFF, 0xFE])),
            (
              'Producer',
              _hex(<int>[0xFE, 0xFF, 0x00, 0x41, 0x00, 0x00, 0x00, 0x42]),
            ),
            ('CreationDate', '17'.codeUnits),
            ('ModDate', _hex(latin1.encode('D:20261215073000Z'))),
          ]),
        ),
      );
      final overlong = writePdf(
        'overlong.pdf',
        _buildPdf(
          info: _info(<(String, List<int>)>[
            ('Title', _hex(List<int>.filled(65537, 0x54))),
            ('Author', _hex(_utf16('正常作者'))),
          ]),
        ),
      );
      final brokenInfo = writePdf(
        'broken-info.pdf',
        _buildPdf(infoObject: '42'.codeUnits),
      );
      final invalidDoc = QuirewiseDocument.open(
        invalid.path,
        native: testNative(),
      );
      addTearDown(invalidDoc.close);
      final invalidMeta = invalidDoc.metadata;
      expect(invalidDoc.pageGeometry(0).width, 200);
      expect(invalidDoc.raster(0).width, greaterThan(0));
      expect(invalidMeta.infoState, MetadataInfoState.present);
      expect(invalidMeta.title.state, MetadataFieldState.invalid);
      expect(invalidDoc.title, isNull);
      expect(invalidMeta.author.state, MetadataFieldState.invalid);
      expect(invalidMeta.subject.state, MetadataFieldState.invalid);
      expect(invalidMeta.keywords.state, MetadataFieldState.absent);
      expect(invalidMeta.creator.state, MetadataFieldState.invalid);
      expect(invalidMeta.producer.state, MetadataFieldState.invalid);
      expect(invalidMeta.created.state, MetadataFieldState.invalid);
      expect(invalidMeta.modified.state, MetadataFieldState.present);
      expect(invalidMeta.modified.value, 'D:20261215073000Z');

      final overlongDoc = QuirewiseDocument.open(
        overlong.path,
        native: testNative(),
      );
      addTearDown(overlongDoc.close);
      expect(overlongDoc.pageGeometry(0).width, 200);
      expect(overlongDoc.metadata.title.state, MetadataFieldState.invalid);
      expect(overlongDoc.title, isNull);
      expect(overlongDoc.metadata.author.state, MetadataFieldState.present);
      expect(overlongDoc.author, '正常作者');

      final brokenDoc = QuirewiseDocument.open(
        brokenInfo.path,
        native: testNative(),
      );
      addTearDown(brokenDoc.close);
      expect(brokenDoc.pageGeometry(0).width, 200);
      expect(brokenDoc.metadata.infoState, MetadataInfoState.invalid);
      expect(brokenDoc.metadata.title.state, MetadataFieldState.invalid);
      expect(brokenDoc.title, isNull);
    });

    test('moving or replacing the file keeps the opened snapshot metadata', () {
      final snapshotA = _buildPdf(
        info: _info(<(String, List<int>)>[
          ('Title', _hex(_utf16('快照 A'))),
          ('Author', _hex(_utf16('作者 A'))),
        ]),
      );
      final snapshotB = _buildPdf(
        info: _info(<(String, List<int>)>[
          ('Title', _hex(_utf16('快照 B'))),
          ('Author', _hex(_utf16('作者 B'))),
        ]),
        width: 300,
        height: 400,
      );
      final live = writePdf('live.pdf', snapshotA);
      final document = QuirewiseDocument.open(live.path, native: testNative());
      addTearDown(document.close);
      final metadata = document.metadata;

      // Replace the path, then move it away and delete it.
      live.writeAsBytesSync(snapshotB);
      final moved = live.renameSync(
        '${dir.path}${Platform.pathSeparator}moved.pdf',
      );
      moved.deleteSync();

      expect(document.pageGeometry(0).width, 200);
      expect(metadata.title.value, '快照 A');
      expect(metadata.author.value, '作者 A');
      expect(document.title, '快照 A');

      // A fresh open of the replacement path sees B.
      final replacement = writePdf('live.pdf', snapshotB);
      final second = QuirewiseDocument.open(
        replacement.path,
        native: testNative(),
      );
      addTearDown(second.close);
      expect(second.pageGeometry(0).width, 300);
      expect(second.pageGeometry(0).height, 400);
      expect(second.metadata.title.value, '快照 B');
      expect(second.metadata.author.value, '作者 B');
      expect(second.title, '快照 B');
    });

    test(
      'encrypted metadata is unavailable while locked and decoded after unlock',
      () {
        final locked = openFixture('encrypted-rc4.pdf');
        addTearDown(locked.close);
        expect(locked.pageCount, 1);
        expect(locked.lockState, DocumentLockState.locked);
        expect(() => locked.pageGeometry(0), throwsStatus(QwvStatus.security));
        expect(locked.metadata.infoState, MetadataInfoState.unavailable);
        expect(locked.metadata.title.state, MetadataFieldState.unavailable);
        expect(locked.metadata.author.state, MetadataFieldState.unavailable);
        expect(locked.title, isNull);
        expect(locked.author, isNull);

        // A wrong password leaves the handle usable and records the failure.
        final wrong = openFixture('encrypted-rc4.pdf', password: 'wrong');
        addTearDown(wrong.close);
        expect(wrong.lockState, DocumentLockState.wrongPassword);
        expect(
          () => wrong.unlock('still-wrong'),
          throwsStatus(QwvStatus.security),
        );
        expect(wrong.lockState, DocumentLockState.wrongPassword);
        wrong.unlock('secret');
        expect(wrong.lockState, DocumentLockState.unlocked);
        expect(wrong.pageGeometry(0).width, 595);
        expect(wrong.pageGeometry(0).height, 842);
        expect(wrong.metadata.infoState, MetadataInfoState.present);

        final opened = openFixture('encrypted-rc4.pdf', password: 'secret');
        addTearDown(opened.close);
        expect(opened.lockState, DocumentLockState.unlocked);
        expect(opened.metadata.title.state, MetadataFieldState.absent);
        expect(opened.metadata.title.value, isNull);
        expect(opened.metadata.author.state, MetadataFieldState.present);
        expect(opened.author, 'Evangelos Vlachogiannis');
        expect(opened.metadata.creator.value, 'Writer');
        expect(opened.metadata.producer.value, 'OpenOffice.org 2.1');
        expect(opened.metadata.created.value, "D:20070223175637+02'00'");
        expect(opened.metadata.modified.state, MetadataFieldState.absent);
        opened.unlock();
        expect(opened.lockState, DocumentLockState.unlocked);
        expect(opened.lockState, DocumentLockState.unlocked);
      },
    );
  });

  group('page content flags and analysis', () {
    test('scan-only page: flags, analysis and snapshot agree', () {
      final document = openFixture('content/01-scan-only.pdf');
      addTearDown(document.close);
      final flags = document.pageContentFlags(0);
      expect(flags.hasText, isFalse);
      expect(flags.hasVisibleText, isFalse);
      expect(flags.hasSearchableText, isFalse);
      expect(flags.hasTransparency, isFalse);
      expect(flags.unknownReason, 0);

      final analysis = document.pageAnalysis(0);
      expect(analysis.pageIndex, 0);
      expect(analysis.pageCount, greaterThanOrEqualTo(1));
      expect(analysis.pageClass, PageClass.imageOnly);
      expect(analysis.confidence, PageConfidence.high);
      expect(analysis.hasFlag(PageFlags.hasRealImages), isTrue);
      expect(analysis.hasFlag(PageFlags.untagged), isTrue);
      expect(analysis.hiddenClusterCount, 0);
      expect(analysis.ocrTextBytes, 0);
      expect(analysis.visibleTextBytes, 0);
      expect(analysis.allTextBytes, 0);
      expect(analysis.imageCount, 1);
      expect(analysis.clusterCount, 0);

      final snapshot = document.textSnapshot(0);
      addTearDown(snapshot.close);
      final info = snapshot.info;
      expect(info.lineCount, 0);
      expect(info.clusterCount, 0);
      expect(info.hasFlag(TextFlags.scanOnly), isTrue);
      expect(info.hasFlag(TextFlags.hasRealImages), isTrue);
      expect(snapshot.sourceText, '');
      expect(snapshot.imageCount, 1);
      final image = snapshot.image(0);
      expect(image.kind, ImageKind.xobject);
      expect(image.pixelWidth, greaterThan(0));
      expect(image.pixelHeight, greaterThan(0));
      expect(image.fillAlpha, greaterThan(0));
    });

    test('hidden OCR layer: hidden counts, OCR bytes and text source', () {
      final document = openFixture('content/02-hidden-ocr.pdf');
      addTearDown(document.close);
      final flags = document.pageContentFlags(0);
      expect(flags.hasText, isTrue);
      expect(flags.hasVisibleText, isFalse);
      expect(flags.hasSearchableText, isTrue);
      expect(flags.hasTransparency, isFalse);

      final analysis = document.pageAnalysis(0);
      expect(analysis.pageClass, PageClass.hiddenTextAndImage);
      expect(analysis.confidence, PageConfidence.high);
      expect(analysis.hasFlag(PageFlags.hiddenOcrLayer), isTrue);
      expect(analysis.hasFlag(PageFlags.hasRealImages), isTrue);
      expect(analysis.hasFlag(PageFlags.hasHiddenText), isTrue);
      expect(analysis.hiddenClusterCount, 18);
      expect(analysis.ocrTextBytes, 21);
      expect(analysis.hiddenTextBytes, 0);
      expect(analysis.visibleTextBytes, 0);
      expect(analysis.searchableTextBytes, 21);
      expect(analysis.imageCount, 1);
      expect(analysis.clusterCount, 21);

      final snapshot = document.textSnapshot(0);
      addTearDown(snapshot.close);
      final info = snapshot.info;
      expect(info.lineCount, 1);
      expect(info.clusterCount, 21);
      expect(info.hasFlag(TextFlags.hasInvisibleText), isTrue);
      expect(info.hasFlag(TextFlags.hasRealImages), isTrue);
      expect(snapshot.sourceText, 'Hidden OCR text layer');
    });

    test('the index fixture also reports visible text only', () {
      final document = openFixture('content/03-normal-text.pdf');
      addTearDown(document.close);
      final flags = document.pageContentFlags(0);
      expect(flags.hasText, isTrue);
      expect(flags.hasVisibleText, isTrue);
      expect(flags.hasSearchableText, isTrue);
      expect(flags.hasTransparency, isFalse);

      final analysis = document.pageAnalysis(0);
      expect(analysis.pageClass, PageClass.visibleTextOnly);
      expect(analysis.hasFlag(PageFlags.hasVisibleText), isTrue);
      expect(analysis.hiddenClusterCount, 0);
      expect(analysis.ocrTextBytes, 0);
      expect(analysis.imageCount, 0);
      expect(analysis.clusterCount, 15);

      final snapshot = document.textSnapshot(0);
      addTearDown(snapshot.close);
      expect(snapshot.sourceText, 'Hello Quirewise');
      expect(snapshot.info.clusterCount, 15);
    });

    test(
      'transparency, form/annotation text and combined pages keep tri-state flags',
      () {
        final transparent = openFixture('content/04-transparent.pdf');
        addTearDown(transparent.close);
        for (var page = 0; page < 4; page++) {
          final flags = transparent.pageContentFlags(page);
          expect(
            flags.hasTransparency,
            isTrue,
            reason: 'transparent page $page',
          );
          expect(flags.hasText, isFalse, reason: 'transparent page $page');
          expect(flags.hasVisibleText, isFalse);
          expect(flags.hasSearchableText, isFalse);
          expect(flags.unknownReason, 0);
        }

        final formAnnot = openFixture('content/06-form-annot.pdf');
        addTearDown(formAnnot.close);
        for (final page in <int>[0, 1]) {
          final flags = formAnnot.pageContentFlags(page);
          expect(flags.hasText, isTrue, reason: 'form/annot page $page');
          expect(flags.hasVisibleText, isTrue);
          expect(flags.hasSearchableText, isFalse);
          expect(flags.hasTransparency, isFalse);
        }
        final annotAlpha = formAnnot.pageContentFlags(2);
        expect(annotAlpha.hasText, isFalse);
        expect(annotAlpha.hasTransparency, isTrue);
        expect(annotAlpha.hasSearchableText, isFalse);

        final combined = openFixture('content/07-combined.pdf');
        addTearDown(combined.close);
        final page0 = combined.pageContentFlags(0);
        expect(page0.hasText, isTrue);
        expect(page0.hasVisibleText, isTrue);
        expect(page0.hasSearchableText, isTrue);
        expect(page0.hasTransparency, isTrue);
        final page1 = combined.pageContentFlags(1);
        expect(page1.hasText, isTrue);
        expect(page1.hasVisibleText, isTrue);
        expect(page1.hasSearchableText, isFalse);
        expect(page1.hasTransparency, isTrue);
      },
    );

    test(
      'unknown content stays null, never false, and reports its reason bits',
      () {
        final document = openFixture('content/05-unknown.pdf');
        addTearDown(document.close);
        final page0 = document.pageContentFlags(0);
        expect(page0.hasText, isNull);
        expect(page0.hasVisibleText, isNull);
        expect(page0.hasSearchableText, isNull);
        expect(page0.hasTransparency, isNull);
        expect(
          page0.unknownReason & PageContentUnknown.contentFilter,
          isNot(0),
        );

        final page1 = document.pageContentFlags(1);
        expect(page1.hasText, isNull);
        expect(page1.hasVisibleText, isNull);
        expect(page1.hasSearchableText, isFalse);
        expect(page1.hasTransparency, isNull);
        expect(page1.unknownReason & PageContentUnknown.streamDecode, isNot(0));

        final page2 = document.pageContentFlags(2);
        expect(page2.hasText, isNull);
        expect(page2.hasVisibleText, isNull);
        expect(page2.hasSearchableText, isFalse);
        expect(page2.hasTransparency, isNull);
        expect(page2.unknownReason & PageContentUnknown.resource, isNot(0));

        // Analysis is opt-in and independent: the page still opens and answers.
        final analysis = document.pageAnalysis(0);
        expect(analysis.pageIndex, 0);
        expect(analysis.pageCount, 3);
      },
    );

    test('scan/OCR fixture 2 reports hidden OCR counts and source text', () {
      final document = openFixture('analysis/scan-ocr.pdf');
      addTearDown(document.close);
      final analysis = document.pageAnalysis(0);
      expect(analysis.pageClass, PageClass.hiddenTextAndImage);
      expect(analysis.hasFlag(PageFlags.hiddenOcrLayer), isTrue);
      expect(analysis.hasFlag(PageFlags.hasRealImages), isTrue);
      expect(analysis.hasFlag(PageFlags.hasHiddenText), isTrue);
      expect(analysis.hiddenClusterCount, 9);
      expect(analysis.ocrTextBytes, 10);
      expect(analysis.imageCount, 1);
      expect(analysis.clusterCount, 10);

      final snapshot = document.textSnapshot(0);
      addTearDown(snapshot.close);
      expect(snapshot.sourceText, 'SCANNED 42');
      expect(snapshot.info.lineCount, 1);
      expect(snapshot.info.clusterCount, 10);
      expect(snapshot.info.hasFlag(TextFlags.hasInvisibleText), isTrue);
      expect(snapshot.info.hasFlag(TextFlags.hasRealImages), isTrue);
    });
  });

  group('encryption facts and effective print permission', () {
    test(
      'locked denied document: unknown permission, unlock and wrong password',
      () {
        final locked = openFixture('permissions-print-denied.pdf');
        addTearDown(locked.close);
        var security = locked.securityInfo;
        expect(security.encryption, DocumentEncryption.encrypted);
        expect(security.lockState, DocumentLockState.locked);
        expect(security.printPermission, PrintPermission.unknown);
        expect(security.session, DocumentSession.none);
        expect(security.encrypted, isTrue);
        expect(locked.lockState, DocumentLockState.locked);
        expect(() => locked.pageGeometry(0), throwsStatus(QwvStatus.security));
        expect(() => locked.pageAnalysis(0), throwsStatus(QwvStatus.security));
        expect(() => locked.textSnapshot(0), throwsStatus(QwvStatus.security));
        expect(() => locked.unlock('wrong'), throwsStatus(QwvStatus.security));
        expect(locked.lockState, DocumentLockState.wrongPassword);
        security = locked.securityInfo;
        expect(security.lockState, DocumentLockState.wrongPassword);
        expect(security.printPermission, PrintPermission.unknown);

        locked.unlock('user');
        expect(locked.lockState, DocumentLockState.unlocked);
        security = locked.securityInfo;
        expect(security.encryption, DocumentEncryption.encrypted);
        expect(security.lockState, DocumentLockState.unlocked);
        expect(security.printPermission, PrintPermission.denied);
        expect(security.session, DocumentSession.user);
        expect(locked.pageGeometry(0).width, greaterThan(0));
      },
    );

    test('owner unlock grants print; wrong-then-owner works', () {
      final owner = openFixture(
        'permissions-print-denied.pdf',
        password: 'owner',
      );
      addTearDown(owner.close);
      final security = owner.securityInfo;
      expect(security.lockState, DocumentLockState.unlocked);
      expect(security.printPermission, PrintPermission.allowed);
      expect(security.session, DocumentSession.owner);
      expect(security.encryption, DocumentEncryption.encrypted);

      final retry = openFixture('permissions-print-denied.pdf');
      addTearDown(retry.close);
      expect(() => retry.unlock('wrong'), throwsStatus(QwvStatus.security));
      retry.unlock('owner');
      final retried = retry.securityInfo;
      expect(retried.lockState, DocumentLockState.unlocked);
      expect(retried.printPermission, PrintPermission.allowed);
      expect(retried.session, DocumentSession.owner);
    });

    test(
      'allowed and reduced-quality documents report their effective permission',
      () {
        final allowed = openFixture(
          'permissions-print-allowed.pdf',
          password: 'user',
        );
        addTearDown(allowed.close);
        final allowedSecurity = allowed.securityInfo;
        expect(allowedSecurity.printPermission, PrintPermission.allowed);
        expect(allowedSecurity.session, DocumentSession.user);

        final reduced = openFixture(
          'permissions-print-reduced.pdf',
          password: 'user',
        );
        addTearDown(reduced.close);
        final reducedSecurity = reduced.securityInfo;
        expect(reducedSecurity.printPermission, PrintPermission.reducedQuality);
        expect(reducedSecurity.session, DocumentSession.user);
      },
    );

    test('/PrintScaling /None does not grant print permission', () {
      final doc = openFixture(
        'permissions-print-denied-scaling-none.pdf',
        password: 'user',
      );
      addTearDown(doc.close);
      expect(doc.securityInfo.printPermission, PrintPermission.denied);
      expect(doc.viewPreferences.printScalingNone, isTrue);
    });

    test('empty user password unlocks as the user and allows printing', () {
      final doc = openFixture('permissions-empty-user.pdf');
      addTearDown(doc.close);
      final security = doc.securityInfo;
      expect(security.encryption, DocumentEncryption.encrypted);
      expect(security.lockState, DocumentLockState.unlocked);
      expect(security.printPermission, PrintPermission.allowed);
      expect(security.session, DocumentSession.user);
    });
  });

  group('repair, reopen and UTF-8 paths', () {
    const missingIndex = '''%PDF-1.4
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
    const orphanPage = '''%PDF-1.4
1 0 obj
<< /Type /Page /MediaBox [0 0 240 350] >>
endobj
%%EOF
''';

    late Directory dir;
    setUp(() {
      dir = Directory.systemTemp.createTempSync('quirewise-repair-');
    });
    tearDown(() {
      dir.deleteSync(recursive: true);
    });

    test(
      'strict open fails, rebuildIndex counts one action and leaves the file untouched',
      () {
        final pdf = File('${dir.path}${Platform.pathSeparator}缺少索引.pdf')
          ..writeAsStringSync(missingIndex);
        expect(
          () => QuirewiseDocument.open(pdf.path, native: testNative()),
          throwsA(isA<QuirewiseStatusException>()),
        );
        final repaired = QuirewiseDocument.open(
          pdf.path,
          repairLevel: RepairLevel.rebuildIndex,
          native: testNative(),
        );
        addTearDown(repaired.close);
        expect(repaired.repairCount, 1);
        expect(repaired.pageCount, 1);
        expect(repaired.pageGeometry(0).width, 200);
        expect(pdf.readAsStringSync(), missingIndex);
      },
    );

    test('deep recovery reports two independent actions', () {
      final pdf = File('${dir.path}${Platform.pathSeparator}fragment.pdf')
        ..writeAsStringSync(orphanPage);
      final repaired = QuirewiseDocument.open(
        pdf.path,
        repairLevel: RepairLevel.deep,
        native: testNative(),
      );
      addTearDown(repaired.close);
      expect(repaired.repairCount, 2);
      expect(repaired.pageCount, 1);
      expect(repaired.pageGeometry(0).height, 350);
    });

    test('a rejected file can be replaced immediately and reopened', () {
      final pdf = File('${dir.path}${Platform.pathSeparator}invalid.pdf')
        ..writeAsStringSync('invalid input');
      expect(
        () => QuirewiseDocument.open(
          pdf.path,
          repairLevel: RepairLevel.rebuildIndex,
          native: testNative(),
        ),
        throwsA(isA<QuirewiseStatusException>()),
      );
      pdf.deleteSync();
      pdf.writeAsStringSync(missingIndex);
      final repaired = QuirewiseDocument.open(
        pdf.path,
        repairLevel: RepairLevel.rebuildIndex,
        native: testNative(),
      );
      addTearDown(repaired.close);
      expect(repaired.repairCount, 1);
    });

    test(
      'close makes the handle unusable and reopen yields a working handle',
      () {
        final document = openFixture('text/cjk-lines.pdf');
        expect(document.pageCount, 1);
        expect(document.isOpen, isTrue);
        document.close();
        expect(document.isOpen, isFalse);
        expect(() => document.pageGeometry(0), throwsStateError);
        expect(
          () => document.close(),
          returnsNormally,
          reason: 'close is idempotent',
        );
        final reopened = openFixture('text/cjk-lines.pdf');
        addTearDown(reopened.close);
        expect(reopened.isOpen, isTrue);
        expect(reopened.pageCount, 1);
        expect(reopened.pageGeometry(0).width, 430);
      },
    );

    test('non-ASCII UTF-8 path opens and reads text', () {
      final source = File(fixture('text/extb-emoji.pdf'));
      final target = File(
        '${dir.path}${Platform.pathSeparator}quirewise_阅读_😀.pdf',
      )..writeAsBytesSync(source.readAsBytesSync());
      final document = QuirewiseDocument.open(
        target.path,
        native: testNative(),
      );
      addTearDown(document.close);
      expect(document.pageCount, 1);
      final snapshot = document.textSnapshot(0);
      addTearDown(snapshot.close);
      expect(snapshot.sourceUtf16Units, 7);
      expect(snapshot.sourceText, 'A\u{20000}\uFE01B😀');
    });

    test(
      'editing, renaming or deleting the input after open keeps the snapshot usable',
      () {
        final copy = File(
          fixture('bookmarks.pdf'),
        ).copySync('${dir.path}${Platform.pathSeparator}temp.pdf');
        final document = QuirewiseDocument.open(
          copy.path,
          native: testNative(),
        );
        addTearDown(document.close);
        copy
            .renameSync('${dir.path}${Platform.pathSeparator}renamed.pdf')
            .deleteSync();
        expect(document.pageCount, 2);
        expect(document.pageGeometry(1).width, 200);
        final raster = document.raster(0);
        expect(raster.width, 200);
        expect(raster.height, 200);
        expect(raster.pixels, hasLength(200 * 200 * 4));
      },
    );

    test('a missing input path fails with an I/O status', () {
      final missing = '${dir.path}${Platform.pathSeparator}does-not-exist.pdf';
      expect(
        () => QuirewiseDocument.open(missing, native: testNative()),
        throwsA(
          isA<QuirewiseStatusException>().having(
            (QuirewiseStatusException error) => error.status,
            'status',
            QwvStatus.io,
          ),
        ),
      );
    });

    test(
      'opening an invalid PDF without repair fails with a format status',
      () {
        final invalid = File('${dir.path}${Platform.pathSeparator}bad.pdf')
          ..writeAsStringSync('not a pdf');
        expect(
          () => QuirewiseDocument.open(invalid.path, native: testNative()),
          throwsA(
            isA<QuirewiseStatusException>().having(
              (QuirewiseStatusException error) => error.status,
              'status',
              anyOf(QwvStatus.format, QwvStatus.io),
            ),
          ),
        );
      },
    );
  });
}
