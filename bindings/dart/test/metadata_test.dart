import 'dart:convert';
import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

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

void main() {
  final library = QuirewiseBindings.tryLoad();
  final supportsMetadata = library?.supportsMetadata ?? false;
  final libraryReady = library != null;
  late Directory dir;

  setUp(() {
    dir = Directory.systemTemp.createTempSync('quirewise-metadata-');
  });
  tearDown(() {
    dir.deleteSync(recursive: true);
  });

  File writePdf(String name, List<int> bytes) =>
      File('${dir.path}/$name')..writeAsBytesSync(bytes);

  group('document metadata', () {
    test(
      'title/author and rich metadata follow the opened snapshot',
      () async {
        final pdf = writePdf(
          'rich.pdf',
          _buildPdf(
            info: _info([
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
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        final info = await source.open(pdf.path);
        expect(info.pageCount, 1);
        final page = await source.pageInfo(0);
        expect(page.width, 200);
        expect(page.height, 300);

        if (!supportsMetadata) {
          expect(info.title, isNull);
          expect(info.author, isNull);
          expect(info.metadata.infoState, MetadataInfoState.unknown);
          expect(info.metadata.title.state, MetadataState.unknown);
          return;
        }

        expect(info.metadata.infoState, MetadataInfoState.present);
        expect(info.title, '文档标题：四季');
        expect(info.metadata.title.state, MetadataState.present);
        expect(info.author, '李雷');
        expect(info.metadata.author.state, MetadataState.present);
        expect(info.metadata.subject.value, '主题：四季');
        expect(info.metadata.keywords.value, 'four,seasons');
        expect(info.metadata.creator.value, 'Quirewise 测试');
        expect(info.metadata.producer.value, 'Quirewise SDK');
        expect(info.metadata.created.value, "D:20261215153000+08'00'");
        expect(info.metadata.modified.value, 'D:20261215073000Z');

        await source.close();
        // DocumentInfo and DocumentMetadata are Dart copies: still readable.
        expect(info.title, '文档标题：四季');
        expect(info.metadata.author.value, '李雷');
        expect(info.metadata.created.value, "D:20261215153000+08'00'");
      },
      skip: libraryReady ? false : '需要 quirewise 动态库',
    );

    test(
      'missing, empty, whitespace and null metadata stay distinct',
      () async {
        final noInfo = writePdf('no-info.pdf', _buildPdf());
        final missing = writePdf(
          'missing.pdf',
          _buildPdf(
            info: _info([('Subject', _hex(latin1.encode('only subject')))]),
          ),
        );
        final empty = writePdf(
          'empty.pdf',
          _buildPdf(
            info: _info([
              ('Title', '()'.codeUnits),
              ('Author', '()'.codeUnits),
              ('Subject', '(   )'.codeUnits),
              ('Keywords', 'null'.codeUnits),
            ]),
          ),
        );

        final noInfoSource = QuirewiseDocumentSource();
        addTearDown(noInfoSource.close);
        final noInfoDoc = await noInfoSource.open(noInfo.path);
        final missingSource = QuirewiseDocumentSource();
        addTearDown(missingSource.close);
        final missingDoc = await missingSource.open(missing.path);
        final emptySource = QuirewiseDocumentSource();
        addTearDown(emptySource.close);
        final emptyDoc = await emptySource.open(empty.path);

        if (!supportsMetadata) {
          for (final doc in [noInfoDoc, missingDoc, emptyDoc]) {
            expect(doc.metadata.infoState, MetadataInfoState.unknown);
            expect(doc.title, isNull);
            expect(doc.author, isNull);
          }
          return;
        }

        expect(noInfoDoc.metadata.infoState, MetadataInfoState.absent);
        expect(noInfoDoc.metadata.title.state, MetadataState.absent);
        expect(noInfoDoc.metadata.title.value, isNull);
        expect(noInfoDoc.title, isNull);

        expect(missingDoc.metadata.infoState, MetadataInfoState.present);
        expect(missingDoc.metadata.title.state, MetadataState.absent);
        expect(missingDoc.metadata.author.state, MetadataState.absent);
        expect(missingDoc.metadata.subject.value, 'only subject');
        expect(missingDoc.title, isNull);

        expect(emptyDoc.metadata.infoState, MetadataInfoState.present);
        expect(emptyDoc.metadata.title.state, MetadataState.empty);
        expect(emptyDoc.metadata.title.value, '');
        expect(emptyDoc.title, '');
        expect(emptyDoc.metadata.author.state, MetadataState.empty);
        expect(emptyDoc.author, '');
        expect(emptyDoc.metadata.subject.state, MetadataState.present);
        expect(emptyDoc.metadata.subject.value, '   ');
        expect(emptyDoc.metadata.keywords.state, MetadataState.absent);
        expect(emptyDoc.metadata.keywords.value, isNull);
      },
      skip: libraryReady ? false : '需要 quirewise 动态库',
    );

    test(
      'PDFDocEncoding, names and damaged UTF-16 decode predictably',
      () async {
        final pdfdoc = writePdf(
          'pdfdoc.pdf',
          _buildPdf(
            info: _info([
              ('Title', _hex(latin1.encode('Café'))),
              ('Subject', _hex([0x80])),
            ]),
          ),
        );
        final names = writePdf(
          'names.pdf',
          _buildPdf(
            info: _info([
              ('Title', '/MyTitle'.codeUnits),
              ('Author', '/JaneDoe'.codeUnits),
            ]),
          ),
        );
        final damaged = writePdf(
          'damaged.pdf',
          _buildPdf(
            info: _info([
              ('Title', _hex([0xFE, 0xFF, 0xD8, 0x00, 0x00, 0x41])),
              ('Author', _hex([0xFE, 0xFF, 0x00, 0x41, 0x00])),
              (
                'Subject',
                _hex([0xFE, 0xFF, 0x00, 0x41, 0x00, 0x00, 0x00, 0x42]),
              ),
            ]),
          ),
        );

        final pdfdocSource = QuirewiseDocumentSource();
        addTearDown(pdfdocSource.close);
        final pdfdocInfo = await pdfdocSource.open(pdfdoc.path);
        final namesSource = QuirewiseDocumentSource();
        addTearDown(namesSource.close);
        final namesInfo = await namesSource.open(names.path);
        final damagedSource = QuirewiseDocumentSource();
        addTearDown(damagedSource.close);
        final damagedInfo = await damagedSource.open(damaged.path);

        if (!supportsMetadata) {
          expect(pdfdocInfo.metadata.title.state, MetadataState.unknown);
          expect(namesInfo.metadata.title.state, MetadataState.unknown);
          expect(damagedInfo.metadata.title.state, MetadataState.unknown);
          return;
        }

        expect(pdfdocInfo.metadata.title.state, MetadataState.present);
        expect(pdfdocInfo.metadata.title.value, 'Café');
        expect(pdfdocInfo.title, 'Café');
        expect(pdfdocInfo.metadata.subject.value, '\u2022');
        expect(namesInfo.metadata.title.value, 'MyTitle');
        expect(namesInfo.metadata.author.value, 'JaneDoe');
        expect(damagedInfo.metadata.title.state, MetadataState.present);
        expect(damagedInfo.metadata.title.value, '\uFFFDA');
        expect(damagedInfo.metadata.author.value, 'A');
        expect(damagedInfo.metadata.subject.state, MetadataState.invalid);
        expect(damagedInfo.metadata.subject.value, isNull);
      },
      skip: libraryReady ? false : '需要 quirewise 动态库',
    );

    test(
      'damaged or oversized optional fields do not block page access',
      () async {
        final invalid = writePdf(
          'invalid.pdf',
          _buildPdf(
            info: _info([
              ('Title', '12345'.codeUnits),
              ('Author', '[(a)]'.codeUnits),
              ('Subject', 'true'.codeUnits),
              ('Keywords', 'null'.codeUnits),
              ('Creator', _hex([0xEF, 0xBB, 0xBF, 0xFF, 0xFE])),
              (
                'Producer',
                _hex([0xFE, 0xFF, 0x00, 0x41, 0x00, 0x00, 0x00, 0x42]),
              ),
              ('CreationDate', '17'.codeUnits),
              ('ModDate', _hex(latin1.encode('D:20261215073000Z'))),
            ]),
          ),
        );
        final overlong = writePdf(
          'overlong.pdf',
          _buildPdf(
            info: _info([
              ('Title', _hex(List<int>.filled(65537, 0x54))),
              ('Author', _hex(_utf16('正常作者'))),
            ]),
          ),
        );
        final brokenInfo = writePdf(
          'broken-info.pdf',
          _buildPdf(infoObject: '42'.codeUnits),
        );

        final invalidSource = QuirewiseDocumentSource();
        addTearDown(invalidSource.close);
        final invalidInfo = await invalidSource.open(invalid.path);
        final overlongSource = QuirewiseDocumentSource();
        addTearDown(overlongSource.close);
        final overlongInfo = await overlongSource.open(overlong.path);
        final brokenSource = QuirewiseDocumentSource();
        addTearDown(brokenSource.close);
        final brokenInfoLoaded = await brokenSource.open(brokenInfo.path);

        final page = await invalidSource.pageInfo(0);
        expect(page.width, 200);
        expect(page.height, 300);
        final raster = await invalidSource.rasterize(
          const RasterRequest(page: 0, scale: 1, outWidth: 100, outHeight: 150),
        );
        expect(raster.width, greaterThan(0));
        expect(raster.height, greaterThan(0));
        expect(raster.rgba.length, raster.width * raster.height * 4);
        expect((await overlongSource.pageInfo(0)).width, 200);
        expect((await brokenSource.pageInfo(0)).width, 200);

        if (!supportsMetadata) {
          expect(invalidInfo.metadata.title.state, MetadataState.unknown);
          expect(overlongInfo.metadata.title.state, MetadataState.unknown);
          expect(
            brokenInfoLoaded.metadata.infoState,
            MetadataInfoState.unknown,
          );
          return;
        }

        expect(invalidInfo.metadata.infoState, MetadataInfoState.present);
        expect(invalidInfo.metadata.title.state, MetadataState.invalid);
        expect(invalidInfo.title, isNull);
        expect(invalidInfo.metadata.author.state, MetadataState.invalid);
        expect(invalidInfo.metadata.subject.state, MetadataState.invalid);
        expect(invalidInfo.metadata.keywords.state, MetadataState.absent);
        expect(invalidInfo.metadata.creator.state, MetadataState.invalid);
        expect(invalidInfo.metadata.producer.state, MetadataState.invalid);
        expect(invalidInfo.metadata.created.state, MetadataState.invalid);
        expect(invalidInfo.metadata.modified.state, MetadataState.present);
        expect(invalidInfo.metadata.modified.value, 'D:20261215073000Z');

        expect(overlongInfo.metadata.title.state, MetadataState.invalid);
        expect(overlongInfo.title, isNull);
        expect(overlongInfo.metadata.author.state, MetadataState.present);
        expect(overlongInfo.author, '正常作者');

        expect(brokenInfoLoaded.metadata.infoState, MetadataInfoState.invalid);
        expect(brokenInfoLoaded.metadata.title.state, MetadataState.invalid);
        expect(brokenInfoLoaded.title, isNull);
      },
      skip: libraryReady ? false : '需要 quirewise 动态库',
    );

    test(
      'moving or replacing the file keeps the opened snapshot metadata',
      () async {
        final snapshotA = _buildPdf(
          info: _info([
            ('Title', _hex(_utf16('快照 A'))),
            ('Author', _hex(_utf16('作者 A'))),
          ]),
        );
        final snapshotB = _buildPdf(
          info: _info([
            ('Title', _hex(_utf16('快照 B'))),
            ('Author', _hex(_utf16('作者 B'))),
          ]),
          width: 300,
          height: 400,
        );
        final live = writePdf('live.pdf', snapshotA);
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        final info = await source.open(live.path);

        // Replace the path, then move it away and delete it.
        live.writeAsBytesSync(snapshotB);
        final moved = live.renameSync('${dir.path}/moved.pdf');
        moved.deleteSync();

        // The open handle still answers from the bytes read at open time.
        expect((await source.pageInfo(0)).width, 200);
        if (supportsMetadata) {
          expect(info.metadata.title.value, '快照 A');
          expect(info.metadata.author.value, '作者 A');
          expect(info.title, '快照 A');
        } else {
          expect(info.metadata.infoState, MetadataInfoState.unknown);
          expect(info.title, isNull);
        }

        // A fresh open of the replacement path sees B.
        final replacement = writePdf('live.pdf', snapshotB);
        final second = QuirewiseDocumentSource();
        addTearDown(second.close);
        final secondInfo = await second.open(replacement.path);
        final secondPage = await second.pageInfo(0);
        expect(secondPage.width, 300);
        expect(secondPage.height, 400);
        if (supportsMetadata) {
          expect(secondInfo.metadata.title.value, '快照 B');
          expect(secondInfo.metadata.author.value, '作者 B');
          expect(secondInfo.title, '快照 B');
        } else {
          expect(secondInfo.metadata.infoState, MetadataInfoState.unknown);
        }
      },
      skip: libraryReady ? false : '需要 quirewise 动态库',
    );

    test(
      'encrypted metadata is unavailable while locked and decoded after unlock',
      () async {
        final fixture = File('test/fixtures/encrypted-rc4.pdf');
        if (!fixture.existsSync()) {
          fail('missing encrypted metadata fixture ${fixture.path}');
        }

        final lockedSource = QuirewiseDocumentSource();
        addTearDown(lockedSource.close);
        final locked = await lockedSource.open(fixture.path);
        expect(locked.pageCount, 1);
        await expectLater(
          lockedSource.pageInfo(0),
          throwsA(
            isA<EngineException>().having(
              (error) => error.code,
              'code',
              EngineErrorCode.locked,
            ),
          ),
        );
        if (supportsMetadata) {
          expect(locked.metadata.infoState, MetadataInfoState.unavailable);
          expect(locked.metadata.title.state, MetadataState.unavailable);
          expect(locked.metadata.author.state, MetadataState.unavailable);
          expect(locked.title, isNull);
          expect(locked.author, isNull);
          expect(locked.metadata.author.value, isNull);
        } else {
          expect(locked.metadata.infoState, MetadataInfoState.unknown);
          expect(locked.title, isNull);
          expect(locked.author, isNull);
        }
        await lockedSource.close();

        final wrongSource = QuirewiseDocumentSource();
        addTearDown(wrongSource.close);
        await expectLater(
          wrongSource.open(fixture.path, password: 'wrong'),
          throwsA(
            isA<EngineException>().having(
              (error) => error.code,
              'code',
              EngineErrorCode.wrongPassword,
            ),
          ),
        );
        expect(wrongSource.isOpen, isFalse);

        final openSource = QuirewiseDocumentSource();
        addTearDown(openSource.close);
        final info = await openSource.open(fixture.path, password: 'secret');
        final page = await openSource.pageInfo(0);
        expect(page.width, 595);
        expect(page.height, 842);
        if (!supportsMetadata) {
          expect(info.title, isNull);
          expect(info.author, isNull);
          expect(info.metadata.author.state, MetadataState.unknown);
          return;
        }
        expect(info.metadata.infoState, MetadataInfoState.present);
        expect(info.metadata.title.state, MetadataState.absent);
        expect(info.metadata.title.value, isNull);
        expect(info.metadata.author.state, MetadataState.present);
        expect(info.author, 'Evangelos Vlachogiannis');
        expect(info.metadata.creator.value, 'Writer');
        expect(info.metadata.producer.value, 'OpenOffice.org 2.1');
        expect(info.metadata.created.value, "D:20070223175637+02'00'");
        expect(info.metadata.modified.state, MetadataState.absent);
      },
      skip: libraryReady ? false : '需要 quirewise 动态库',
    );
  });
}
