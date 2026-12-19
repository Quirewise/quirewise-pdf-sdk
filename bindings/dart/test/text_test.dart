// Text snapshot, UTF-8/UTF-16 offsets, clusters, selection, search, hit
// testing, coordinate mapping, reading order, font policy/diagnostics and
// strict offset helpers. Real ABI 3 library only.
import 'dart:ffi';

import 'package:ffi/ffi.dart';
import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:quirewise_pdf/src/ffi_types.dart';
import 'package:test/test.dart';

import 'support.dart';

QuirewiseDocument _open(
  String name, {
  String? password,
  FontPolicy? fontPolicy,
}) => QuirewiseDocument.open(
  fixture(name),
  password: password,
  fontPolicy: fontPolicy,
  native: testNative(),
);

TextSnapshot _snapshot(QuirewiseDocument doc, {int flags = 0}) {
  final snapshot = doc.textSnapshot(0, flags: flags);
  addTearDown(snapshot.close);
  return snapshot;
}

void main() {
  group('search, offsets and selections (ASCII + combining + zero-width)', () {
    test('source/normalized text, counts and conversions', () {
      final doc = _open('text/search-case.pdf');
      addTearDown(doc.close);
      final snapshot = _snapshot(doc);
      final info = snapshot.info;
      expect(info.lineCount, 5);
      expect(info.clusterCount, 31);
      expect(info.refinement, TextRefinement.complex);
      expect(info.hasFlag(TextFlags.hasText), isTrue);
      expect(info.hasFlag(TextFlags.hasVisibleText), isTrue);

      const source = 'Hello  WORLD\nhy-\nphen\nzero\u200Bwidth\ne\u0301x';
      const normalized = 'hello world hyphen zerowidth ex';
      expect(snapshot.sourceText, source);
      expect(snapshot.sourceByteLength, 39);
      expect(snapshot.sourceUtf16Units, 36);
      expect(snapshot.sourceBytes, strictUtf8Encode(source));
      expect(snapshot.normalizedText, normalized);
      expect(snapshot.normalizedUtf16Units, 31);

      expect(snapshot.sourceByteForU16(26), 26);
      expect(snapshot.sourceByteForU16(27), 29, reason: 'across ZWSP');
      expect(snapshot.sourceByteForU16(36), 39);
      expect(
        snapshot.sourceU16ForByte(37),
        34,
        reason: 'inside combining mark',
      );
      expect(snapshot.clusterU16Range(29), (33, 35));
      expect(snapshot.clusterByteRange(29), (35, 38));
      expect(snapshot.clusterLine(29), 4);
      expect(snapshot.lineCluster(4, 0), 29);
      expect(snapshot.lineCluster(0, 0), 0);
      expect(snapshot.clusterText(29), 'e\u0301');
      expect(snapshot.clusterText(0), 'H');
      expect(snapshot.clusterText(5), ' ');

      final cluster = snapshot.cluster(29);
      expect(cluster.cluster, 29);
      expect(cluster.line, 4);
      expect(cluster.visibility, TextVisibility.visible);
      expect(cluster.writingMode, TextWritingMode.horizontal);
      expect(cluster.direction, TextDirection.ltr);
      expect(cluster.u16Start, 33);
      expect(cluster.u16End, 35);
      expect(cluster.quad.bounds.width, greaterThan(0));

      final line0 = snapshot.line(0);
      expect(line0.lineId, 0);
      expect(line0.text, 'Hello  WORLD');
      expect(line0.textBytes, 12);
      expect(line0.clusterCount, 12);
      expect(
        line0.visibleCount,
        10,
        reason: 'two blank clusters are not visible',
      );
      expect(line0.directionX, 1.0);
      expect(line0.directionY, 0.0);
      expect(line0.paintFirst, 0);
      expect(line0.paintLast, greaterThanOrEqualTo(line0.paintFirst));
      expect(line0.paintLast, lessThan(line0.clusterCount));
    });

    test('normalized conversions and search semantics', () {
      final doc = _open('text/search-case.pdf');
      addTearDown(doc.close);
      final snapshot = _snapshot(doc);

      expect(snapshot.normalizedUnitSpan(5), (5, 7));
      expect(snapshot.normalizedUnitSpan(29), (33, 35));
      expect(snapshot.normalizedRangeToLogical(12, 18), (13, 21));
      expect(snapshot.logicalRangeToNormalized(13, 21), (12, 18));

      void found(String query, int from, int start, int end) {
        final result = snapshot.search(query, fromNormU16: from);
        expect(result.found, isTrue, reason: 'query "$query" from $from');
        expect(result.normStartU16, start, reason: 'query "$query" start');
        expect(result.normEndU16, end, reason: 'query "$query" end');
      }

      void missing(String query, {int from = 0}) {
        final result = snapshot.search(query, fromNormU16: from);
        expect(result.found, isFalse, reason: 'query "$query"');
        expect(result.normStartU16, 0);
        expect(result.normEndU16, 0);
      }

      found('HELLO WORLD', 0, 0, 11);
      found('hyphen', 0, 12, 18);
      missing('hyphen', from: 13);
      found('world hyphen', 0, 6, 18);
      found('zerowidth', 0, 19, 28);
      missing('zero width');
      missing('xyz');
      missing('');
      missing('   ');
      missing('hyphen', from: 1000);

      expect(() => snapshot.search('x', fromNormU16: -1), throwsRangeError);
      expect(() => snapshot.search('a\u0000b'), throwsArgumentError);
      expect(() => snapshot.search('\uD800'), throwsFormatException);
    });

    test(
      'normalized, logical and point selections copy text and direction',
      () {
        final doc = _open('text/search-case.pdf');
        addTearDown(doc.close);
        final snapshot = _snapshot(doc);

        final normalized = snapshot.selectNormalized(0, 11);
        addTearDown(normalized.close);
        expect(normalized.clusterCount, 12);
        expect(normalized.text, 'Hello  WORLD');
        expect(normalized.utf16Units, 12);
        expect(normalized.anchorU16, 0);
        expect(normalized.focusU16, 11);
        expect(normalized.startU16, 0);
        expect(normalized.endU16, 12);
        expect(normalized.reversed, isFalse);
        expect(normalized.copyText(), 'Hello  WORLD');
        expect(normalized.clusterIds, <int>[for (var i = 0; i < 12; i++) i]);
        expect(normalized.quads, hasLength(12));

        final reverse = snapshot.selectLogical(21, 13);
        addTearDown(reverse.close);
        expect(reverse.reversed, isTrue);
        expect(reverse.anchorU16, 21);
        expect(reverse.focusU16, 13);
        expect(reverse.clusterCount, 7);
        expect(reverse.clusterIds, <int>[12, 13, 14, 15, 16, 17, 18]);
        expect(reverse.text, 'hy-\nphen');
        expect(reverse.startU16, 13);
        expect(reverse.endU16, 21);
        expect(reverse.utf16Units, 8);

        // Selection survives closing the snapshot.
        final owned = snapshot.selectLogical(0, 2);
        addTearDown(owned.close);
        snapshot.close();
        expect(owned.text, 'He');
        expect(owned.clusterIds, <int>[0, 1]);
        expect(owned.quads, hasLength(2));
        owned.close();
        owned.close();
        expect(owned.isClosed, isTrue);
        expect(() => owned.text, throwsStateError);
      },
    );

    test('hit testing, blank misses and point-selection failure', () {
      final doc = _open('text/search-case.pdf');
      addTearDown(doc.close);
      final snapshot = _snapshot(doc);

      final space = snapshot.hitTest(43.0, 106.0);
      expect(space.isHit, isTrue);
      expect(space.cluster, 5);
      expect(space.line, 0);
      expect(space.caretU16, 6);
      expect(space.caretAfter, isTrue);

      final hyphen = snapshot.hitTest(13.0, 86.0);
      expect(hyphen.cluster, 12);
      expect(hyphen.caretU16, 14);
      expect(hyphen.caretAfter, isTrue);

      final combining = snapshot.hitTest(13.0, 26.0);
      expect(combining.cluster, 29);
      expect(combining.caretU16, 35);
      expect(combining.caretAfter, isTrue);

      for (final point in <(double, double)>[(200.0, 100.0), (13.0, 6.0)]) {
        final miss = snapshot.hitTest(point.$1, point.$2);
        expect(miss.isMiss, isTrue);
        expect(miss.kind, TextHitKind.none);
        expect(miss.cluster, TextHit.noIndex);
        expect(miss.line, TextHit.noIndex);
      }

      expect(
        () => snapshot.selectPoints(200.01, 100.0, 13.62, 86.0),
        throwsStatus(QwvStatus.unsupported),
      );
      expect(
        () => snapshot.hitTest(double.nan, 0),
        throwsStatus(QwvStatus.invalidArgument),
      );
    });

    test('out-of-range cluster, byte and u16 queries fail cleanly', () {
      final doc = _open('text/search-case.pdf');
      addTearDown(doc.close);
      final snapshot = _snapshot(doc);

      expect(
        () => snapshot.clusterU16Range(99),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => snapshot.clusterByteRange(99),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => snapshot.clusterQuad(99),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => snapshot.cluster(99),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(() => snapshot.line(99), throwsStatus(QwvStatus.invalidArgument));
      expect(snapshot.clusterLine(99), -1);
      expect(snapshot.clusterLine(29), 4);

      expect(() => snapshot.clusterU16Range(-1), throwsRangeError);
      expect(() => snapshot.sourceByteForU16(-1), throwsRangeError);
      expect(() => snapshot.sourceU16ForByte(-1), throwsRangeError);
      // Valid boundaries and invalid spans around the fixed-length source.
      expect(snapshot.sourceTextForU16Range(0, 5), 'Hello');
      expect(snapshot.sourceTextForU16Range(0, 0), '');
      expect(snapshot.sourceTextForU16Range(0, 36), snapshot.sourceText);
      expect(() => snapshot.sourceTextForU16Range(-1, 5), throwsRangeError);
      expect(() => snapshot.sourceTextForU16Range(5, 4), throwsRangeError);
      expect(() => snapshot.sourceTextForU16Range(0, 37), throwsRangeError);
      expect(() => snapshot.sourceTextForByteRange(-1, 5), throwsRangeError);
      expect(() => snapshot.sourceTextForByteRange(5, 4), throwsRangeError);
      expect(() => snapshot.sourceTextForByteRange(0, 40), throwsRangeError);
      expect(snapshot.sourceTextForByteRange(0, 5), 'Hello');
      expect(snapshot.sourceTextForByteRange(0, 39), snapshot.sourceText);
    });
  });

  group('CJK geometry, selections and coordinate mapping', () {
    test('page geometry, lines, clusters and hit tests', () {
      final doc = _open('text/cjk-lines.pdf');
      addTearDown(doc.close);
      final page = doc.pageGeometry(0);
      expect(page.index, 0);
      expect(page.rotation, 0);
      expect(page.hasCropBox, isFalse);
      expect(page.width, 430);
      expect(page.height, 200);
      expect(page.userUnit, 1);
      expect(page.effectiveCropBox, page.mediaBox);

      final snapshot = _snapshot(doc);
      final info = snapshot.info;
      expect(info.lineCount, 9);
      expect(info.clusterCount, 234);
      expect(info.charCount, 234);
      expect(info.glyphCount, 234);
      expect(snapshot.sourceUtf16Units, 242);
      expect(snapshot.sourceByteLength, 710);
      expect(snapshot.normalizedUtf16Units, 242);

      const lineText = '阅读体验与字形轮廓的关系，中文字体抗锯齿。国家图书馆';
      final line = snapshot.line(0);
      expect(line.originX, closeTo(8.25, 1e-9));
      expect(line.originY, closeTo(185.35, 1e-9));
      expect(line.bbox.x0, closeTo(8.25, 1e-9));
      expect(line.bbox.y0, closeTo(185.35, 1e-9));
      expect(line.bbox.x1, closeTo(242.25, 1e-9));
      expect(line.bbox.y1, closeTo(194.35, 1e-9));
      expect(line.text, lineText);
      expect(line.charCount, 26);
      expect(line.textBytes, 78);
      expect(line.clusterCount, 26);
      expect(line.visibleCount, 26);
      expect(line.directionX, 1.0);
      expect(line.directionY, 0.0);

      final cluster = snapshot.cluster(0);
      expect(cluster.cluster, 0);
      expect(cluster.line, 0);
      expect(cluster.glyphCount, 1);
      expect(cluster.sourceCount, 1);
      expect(cluster.u16Start, 0);
      expect(cluster.u16End, 1);
      expect(cluster.byteStart, 0);
      expect(cluster.byteEnd, 3);
      expect(cluster.originX, closeTo(8.25, 1e-9));
      expect(cluster.originY, closeTo(185.35, 1e-9));
      expect(cluster.quad.originX, closeTo(8.25, 1e-9));
      expect(cluster.quad.originY, closeTo(185.35, 1e-9));
      expect(cluster.quad.advanceX, closeTo(17.25, 1e-9));
      expect(cluster.quad.advanceUpY, closeTo(194.35, 1e-9));

      expect(snapshot.clusterU16Range(233), (241, 242));
      expect(snapshot.clusterByteRange(233), (707, 710));
      expect(snapshot.clusterText(233), '馆');
      expect(snapshot.lineCluster(1, 0), 26);
      expect(snapshot.clusterLine(26), 1);

      TextHit hit(double x, double y) => snapshot.hitTest(x, y);
      expect((hit(12.75, 189.85).cluster, hit(12.75, 189.85).caretU16), (0, 1));
      expect(hit(12.75, 189.85).caretAfter, isTrue);
      expect((hit(17.25, 189.85).cluster, hit(17.25, 189.85).caretU16), (1, 1));
      expect(hit(17.25, 189.85).caretAfter, isFalse);
      expect(
        (hit(242.25, 189.85).cluster, hit(242.25, 189.85).caretU16),
        (25, 26),
      );
      expect(
        (hit(14.25, 171.35).cluster, hit(14.25, 171.35).caretU16),
        (26, 28),
      );
      expect(hit(12.75, 181.0).isMiss, isTrue);
      expect(hit(400.0, 190.0).isMiss, isTrue);
    });

    test('logical and drag selections across lines', () {
      final doc = _open('text/cjk-lines.pdf');
      addTearDown(doc.close);
      final snapshot = _snapshot(doc);
      const lineText = '阅读体验与字形轮廓的关系，中文字体抗锯齿。国家图书馆';

      final firstTwo = snapshot.selectLogical(0, 2);
      addTearDown(firstTwo.close);
      expect(firstTwo.clusterCount, 2);
      expect(firstTwo.clusterIds, <int>[0, 1]);
      expect(firstTwo.text, '阅读');
      expect(firstTwo.startU16, 0);
      expect(firstTwo.endU16, 2);
      expect(firstTwo.reversed, isFalse);

      final crossLine = snapshot.selectLogical(0, 28);
      addTearDown(crossLine.close);
      expect(crossLine.clusterCount, 27);
      expect(crossLine.textBytes, 82);
      expect(crossLine.text, '$lineText\n阅');
      expect(crossLine.anchorU16, 0);
      expect(crossLine.focusU16, 28);
      expect(crossLine.utf16Units, 28);

      final drag = snapshot.selectPoints(10.5, 189.85, 17.25, 171.35);
      addTearDown(drag.close);
      expect(drag.clusterCount, 27);
      expect(drag.reversed, isFalse);

      final reverseDrag = snapshot.selectPoints(17.25, 171.35, 10.5, 189.85);
      addTearDown(reverseDrag.close);
      expect(reverseDrag.reversed, isTrue);
      expect(reverseDrag.anchorU16, 28);
      expect(reverseDrag.focusU16, 0);
      expect(reverseDrag.startU16, 0);
      expect(reverseDrag.endU16, 28);
      expect(reverseDrag.text, crossLine.text);

      final quads = firstTwo.quads;
      expect(quads, hasLength(2));
      final expectedQuad = snapshot.clusterQuad(0);
      expect(quads[0].originX, closeTo(expectedQuad.originX, 1e-9));
      expect(quads[0].originY, closeTo(expectedQuad.originY, 1e-9));
      expect(quads[0].advanceX, closeTo(expectedQuad.advanceX, 1e-9));
      expect(quads[0].advanceUpY, closeTo(expectedQuad.advanceUpY, 1e-9));
    });

    test('search follows normalized text in UTF-16 offsets', () {
      final doc = _open('text/cjk-lines.pdf');
      addTearDown(doc.close);
      final snapshot = _snapshot(doc);

      void found(String query, int from, int start, int end) {
        final result = snapshot.search(query, fromNormU16: from);
        expect(result.found, isTrue, reason: query);
        expect(result.normStartU16, start, reason: '$query start');
        expect(result.normEndU16, end, reason: '$query end');
      }

      found('国家图书馆', 0, 21, 26);
      found('国家图书馆', 26, 48, 53);
      found('图书馆', 0, 23, 26);
      expect(snapshot.search('不存在').found, isFalse);
    });

    test('user/display/device mapping, space-aware hit and selection', () {
      final doc = _open('text/cjk-lines.pdf');
      addTearDown(doc.close);
      final page = doc.pageGeometry(0);
      final snapshot = _snapshot(doc);
      final native = testNative();

      final mapping = TextMapping.init(native, page);
      addTearDown(mapping.dispose);
      expect(mapping.width, 430);
      expect(mapping.height, 200);
      expect(mapping.rotation, 0);
      expect(mapping.userUnit, 1);
      expect(mapping.scale, 1.0);
      expect(mapping.mirrorX, isFalse);
      expect(mapping.mirrorY, isFalse);

      var point = mapping.point(
        TextSpace.user,
        12.75,
        189.85,
        TextSpace.display,
      );
      expect(point.$1, closeTo(12.75, 1e-9));
      expect(point.$2, closeTo(10.15, 1e-9));
      point = mapping.point(TextSpace.display, 12.75, 10.15, TextSpace.user);
      expect(point.$1, closeTo(12.75, 1e-9));
      expect(point.$2, closeTo(189.85, 1e-9));

      final userQuad = snapshot.clusterQuad(0);
      final deviceQuad = mapping.quad(
        TextSpace.user,
        userQuad,
        TextSpace.device,
      );
      final roundTrip = mapping.quad(
        TextSpace.device,
        deviceQuad,
        TextSpace.user,
      );
      expect(roundTrip.originX, closeTo(8.25, 1e-9));
      expect(roundTrip.originY, closeTo(185.35, 1e-9));
      expect(roundTrip.advanceUpY, closeTo(194.35, 1e-9));

      final displayHit = snapshot.hitTestSpace(
        mapping,
        TextSpace.display,
        12.75,
        10.15,
      );
      expect(displayHit.isHit, isTrue);
      expect(displayHit.cluster, 0);
      expect(displayHit.caretU16, 1);

      final viewport = TextMapping.init(
        native,
        page,
        viewport: const PdfRect(10, 20, 210, 120),
        scale: 2.5,
      );
      addTearDown(viewport.dispose);
      expect(viewport.width, 500);
      expect(viewport.height, 250);
      expect(viewport.scale, 2.5);
      point = viewport.point(TextSpace.user, 54.25, 99.85, TextSpace.device);
      expect(point.$1, closeTo(110.625, 1e-9));
      expect(point.$2, closeTo(200.375, 1e-9));
      point = viewport.point(
        TextSpace.device,
        110.625,
        200.375,
        TextSpace.user,
      );
      expect(point.$1, closeTo(54.25, 1e-9));
      expect(point.$2, closeTo(99.85, 1e-9));
      final center = viewport.deviceCenterToUser(0, 0);
      expect(center.$1, closeTo(10.2, 1e-9));
      expect(center.$2, closeTo(179.8, 1e-9));

      final deviceHit = snapshot.hitTestSpace(
        viewport,
        TextSpace.device,
        10.625,
        21.625,
      );
      expect(deviceHit.isHit, isTrue);
      expect(deviceHit.cluster, 26);
      expect(deviceHit.caretU16, 28);

      final spaceSelection = snapshot.selectPointsSpace(
        viewport,
        TextSpace.display,
        10.5,
        10.15,
        21.75,
        10.15,
      );
      addTearDown(spaceSelection.close);
      expect(spaceSelection.clusterCount, 2);

      final mirrored = TextMapping.init(native, page, mirrorX: true);
      addTearDown(mirrored.dispose);
      final mirroredPoint = mirrored.point(
        TextSpace.user,
        12.75,
        189.85,
        TextSpace.device,
      );
      expect(mirroredPoint.$1, greaterThan(400));
      final mirroredBack = mirrored.point(
        TextSpace.device,
        mirroredPoint.$1,
        mirroredPoint.$2,
        TextSpace.user,
      );
      expect(mirroredBack.$1, closeTo(12.75, 1e-9));
      expect(mirroredBack.$2, closeTo(189.85, 1e-9));

      expect(
        () => TextMapping.init(native, page, scale: 0),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => TextMapping.init(
          native,
          page,
          viewport: const PdfRect(10, 10, 10, 50),
        ),
        throwsStatus(QwvStatus.invalidArgument),
      );
      mapping.dispose();
      expect(mapping.isDisposed, isTrue);
      expect(
        () => mapping.point(TextSpace.user, 0, 0, TextSpace.device),
        throwsStateError,
      );
    });
  });

  group('Unicode scalar values, surrogate pairs and strict offsets', () {
    test('U+20000, variation selector and emoji ranges never split pairs', () {
      final doc = _open('text/extb-emoji.pdf');
      addTearDown(doc.close);
      final snapshot = _snapshot(doc);

      const source = 'A\u{20000}\uFE01B😀';
      const normalized = 'a\u{20000}b😀';
      expect(snapshot.sourceText, source);
      expect(snapshot.sourceUtf16Units, 7);
      expect(snapshot.sourceByteLength, 13);
      expect(snapshot.normalizedText, normalized);
      expect(snapshot.normalizedUtf16Units, 6);

      expect(snapshot.clusterU16Range(1), (1, 4));
      expect(snapshot.clusterByteRange(1), (1, 8));
      expect(
        snapshot.sourceByteForU16(2),
        1,
        reason: 'interior surrogate -> scalar start',
      );
      expect(
        snapshot.sourceU16ForByte(10),
        5,
        reason: 'interior emoji byte -> scalar start',
      );
      expect(snapshot.clusterText(1), '\u{20000}\uFE01');
      expect(snapshot.clusterText(3), '😀');

      final clusterSelection = snapshot.selectLogical(1, 4);
      addTearDown(clusterSelection.close);
      expect(clusterSelection.clusterCount, 1);
      expect(clusterSelection.text, '\u{20000}\uFE01');
      expect(clusterSelection.clusterIds, <int>[1]);

      final interiorAnchor = snapshot.selectLogical(2, 4);
      addTearDown(interiorAnchor.close);
      expect(interiorAnchor.text, '\u{20000}\uFE01');
      expect(interiorAnchor.clusterIds, <int>[1]);
      expect(interiorAnchor.anchorU16, 2);

      final emoji = snapshot.search('😀');
      expect(emoji.found, isTrue);
      expect(emoji.normStartU16, 4);
      expect(emoji.normEndU16, 6);
      final b = snapshot.search('b');
      expect(b.found, isTrue);
      expect((b.normStartU16, b.normEndU16), (3, 4));

      // Range helpers refuse to split the surrogate pair.
      expect(snapshot.sourceTextForU16Range(0, 4), 'A\u{20000}\uFE01');
      expect(snapshot.sourceTextForU16Range(0, 7), source);
      expect(snapshot.sourceTextForU16Range(0, 0), '');
      expect(() => snapshot.sourceTextForU16Range(0, 2), throwsArgumentError);
      expect(() => snapshot.sourceTextForU16Range(0, 6), throwsArgumentError);
      expect(snapshot.sourceTextForByteRange(0, 8), 'A\u{20000}\uFE01');
      expect(snapshot.sourceTextForByteRange(0, 13), source);
      expect(() => snapshot.sourceTextForByteRange(2, 5), throwsArgumentError);
      expect(() => snapshot.sourceTextForByteRange(0, 10), throwsArgumentError);
    });

    test(
      'strict UTF-8 helpers reject malformed input and unpaired surrogates',
      () {
        const source = 'A\u{20000}\uFE01B😀';
        final encoded = strictUtf8Encode(source);
        expect(encoded, hasLength(13));
        expect(utf8Length(source), 13);
        expect(utf16Length(source), 7);
        expect(scalarCount(source), 5);
        expect(strictUtf8Decode(encoded), source);
        expect(strictUtf8Decode(encoded, start: 1, end: 8), '\u{20000}\uFE01');
        expect(strictUtf8Encode(''), isEmpty);
        expect(strictUtf8Decode(const <int>[]), '');
        expect(tryStrictUtf8Decode(<int>[0xFF]), isNull);
        expect(tryStrictUtf8Decode(encoded), source);

        const malformed = <List<int>>[
          <int>[0xFF],
          <int>[0x80],
          <int>[0xC0, 0x80],
          <int>[0xE0, 0x80, 0x80],
          <int>[0xED, 0xA0, 0x80],
          <int>[0xF4, 0x90, 0x80, 0x80],
          <int>[0xE2, 0x82],
          <int>[0xF0, 0x9F, 0x98],
          <int>[0xC2, 0x41],
        ];
        for (final bytes in malformed) {
          expect(
            () => strictUtf8Decode(bytes),
            throwsFormatException,
            reason: 'bytes $bytes',
          );
        }
        expect(() => strictUtf8Encode('a\uD800b'), throwsFormatException);
        expect(() => strictUtf8Encode('a\uDC00b'), throwsFormatException);
        expect(() => strictUtf8Encode('\uD83D'), throwsFormatException);
        expect(() => utf8Length('a\uD800b'), throwsFormatException);

        // UTF-16 offsets, slices and surrogate-pair rejection.
        expect(sliceUtf16(source, 1, 4), '\u{20000}\uFE01');
        expect(sliceUtf16(source, 0, 7), source);
        expect(sliceUtf16('', 0, 0), '');
        expect(() => sliceUtf16(source, -1, 2), throwsRangeError);
        expect(() => sliceUtf16(source, 3, 2), throwsRangeError);
        expect(() => sliceUtf16(source, 0, 8), throwsRangeError);
        expect(() => sliceUtf16(source, 2, 4), throwsArgumentError);
        expect(() => sliceUtf16(source, 0, 2), throwsArgumentError);
        expect(() => sliceUtf16(source, 0, 6), throwsArgumentError);

        // UTF-8 byte ranges.
        expect(sliceUtf8(encoded, 0, 8), 'A\u{20000}\uFE01');
        expect(sliceUtf8(encoded, 0, 13), source);
        expect(sliceUtf8(encoded, 0, 0), '');
        expect(() => sliceUtf8(encoded, -1, 4), throwsRangeError);
        expect(() => sliceUtf8(encoded, 4, 3), throwsRangeError);
        expect(() => sliceUtf8(encoded, 0, 14), throwsRangeError);
        expect(() => sliceUtf8(encoded, 2, 5), throwsArgumentError);
        expect(() => sliceUtf8(encoded, 0, 10), throwsArgumentError);
        expect(() => sliceUtf8(<int>[0xFF, 0x41], 0, 2), throwsFormatException);

        // Dart-side UTF-16 -> UTF-8 offset conversion matches the native one.
        expect(utf16OffsetToUtf8Byte(source, 0), 0);
        expect(utf16OffsetToUtf8Byte(source, 1), 1);
        expect(
          utf16OffsetToUtf8Byte(source, 2),
          1,
          reason: 'interior -> scalar start',
        );
        expect(utf16OffsetToUtf8Byte(source, 3), 5);
        expect(utf16OffsetToUtf8Byte(source, 4), 8);
        expect(utf16OffsetToUtf8Byte(source, 5), 9);
        expect(
          utf16OffsetToUtf8Byte(source, 6),
          9,
          reason: 'interior -> scalar start',
        );
        expect(utf16OffsetToUtf8Byte(source, 7), 13);
        expect(() => utf16OffsetToUtf8Byte(source, -1), throwsRangeError);
        expect(() => utf16OffsetToUtf8Byte(source, 8), throwsRangeError);
      },
    );

    test('native offsets and helpers agree for every source boundary', () {
      final doc = _open('text/extb-emoji.pdf');
      addTearDown(doc.close);
      final snapshot = _snapshot(doc);
      final text = snapshot.sourceText;
      for (var u16 = 0; u16 <= text.length; u16++) {
        expect(
          snapshot.sourceByteForU16(u16),
          utf16OffsetToUtf8Byte(text, u16),
          reason: 'u16 $u16',
        );
      }
      final bytes = snapshot.sourceBytes;
      expect(strictUtf8Decode(bytes), text);
      expect(bytes, strictUtf8Encode(text));
    });
  });

  group('reading order snapshots', () {
    final cases =
        <
          ({
            String name,
            String ordered,
            bool defaultDiffers,
            int refined,
            String flagsDescription,
            int flags,
          })
        >[
          (
            name: 'reading/two-column.pdf',
            ordered:
                'Two Column Journal 7\nColumns and Reading Order\n'
                'Grace Hopper and Donald Knuth\n'
                'Abstract. We compare geometric and structural reading order on a '
                'two-column page\n'
                'with an untagged producer, and we keep the uncertainty visible on '
                'the page.\n'
                '1 Method\nThe left column is read before the\n'
                'right column. Its lines carry the first part\n'
                'of the argument and end on a short last\nline.\n'
                'A second left paragraph follows with\nindentation and a short end.\n'
                '2 Results\nThe right column comes after the\n'
                'whole left column. Its heading and\n'
                'paragraphs follow the same rules.\n'
                'A second right paragraph closes the\npage with a short last line.\n7',
            defaultDiffers: true,
            refined: TextRefinement.complex,
            flagsDescription: 'columns/spanning/header/untagged/artifacts',
            flags:
                ReadingOrderFlags.columnsDetected |
                ReadingOrderFlags.spanningElements |
                ReadingOrderFlags.headerDetected |
                ReadingOrderFlags.untagged |
                ReadingOrderFlags.artifactsPresent,
          ),
          (
            name: 'reading/vertical.pdf',
            ordered: '第一列文字\n第二列\n第一列三列',
            defaultDiffers: true,
            refined: TextRefinement.baseFallback,
            flagsDescription: 'reordered/untagged',
            flags: ReadingOrderFlags.reordered | ReadingOrderFlags.untagged,
          ),
          (
            name: 'reading/rtl-mixed.pdf',
            ordered: 'Mixed Direction Text\nabc שלום\nשלום 123\nسَلام ب',
            defaultDiffers: true,
            refined: TextRefinement.complex,
            flagsDescription: 'reordered/mixed-direction/untagged',
            flags:
                ReadingOrderFlags.reordered |
                ReadingOrderFlags.mixedDirection |
                ReadingOrderFlags.untagged,
          ),
          (
            name: 'reading/formula-table.pdf',
            ordered:
                '3 Formulas and Tables\n'
                'The inline relation  appears in the text.\nE = mc^2\n'
                'Table 1: Example values.\nName\nValue\nAlpha\n10\nBeta\n20\n'
                'Table 1 lists the values above.',
            defaultDiffers: true,
            refined: TextRefinement.complex,
            flagsDescription: 'table/formula/untagged',
            flags:
                ReadingOrderFlags.tableDetected |
                ReadingOrderFlags.formulaDetected |
                ReadingOrderFlags.untagged,
          ),
          (
            name: 'reading/tagged-structure.pdf',
            ordered:
                'A Structure-Aware Heading\nFIRST-IN-STRUCTURE\n'
                'SECOND-IN-STRUCTURE',
            defaultDiffers: true,
            refined: TextRefinement.complex,
            flagsDescription: 'structure-verified/reordered',
            flags:
                ReadingOrderFlags.structureVerified |
                ReadingOrderFlags.reordered,
          ),
          (
            name: 'reading/ambiguous-columns.pdf',
            ordered:
                'The right column is painted first in this\nambiguous page.\n'
                'A second right line sits below the first right\nline.\n'
                'The left column begins here with\ntwo normal lines.\n'
                'A second normal left line sits under\nthe first left line.\n'
                'Long left narrow line crosses the central gutter right here',
            defaultDiffers: false,
            refined: TextRefinement.complex,
            flagsDescription: 'ambiguous/untagged/order-uncertain',
            flags:
                ReadingOrderFlags.ambiguousColumns |
                ReadingOrderFlags.untagged |
                ReadingOrderFlags.orderUncertain,
          ),
        ];

    test(
      'six fixtures order text, expose flags and keep default paint order',
      () {
        for (final testCase in cases) {
          final doc = _open(testCase.name);
          addTearDown(doc.close);
          final ordered = doc.textSnapshot(
            0,
            flags: TextSnapshotFlags.readingOrder,
          );
          addTearDown(ordered.close);
          final plain = doc.textSnapshot(0);
          addTearDown(plain.close);

          final orderedInfo = ordered.info;
          expect(orderedInfo.readingOrderMode, 1, reason: testCase.name);
          expect(
            orderedInfo.readingOrderFlags & testCase.flags,
            testCase.flags,
            reason: '${testCase.name}: ${testCase.flagsDescription}',
          );
          expect(
            orderedInfo.refinement,
            testCase.refined,
            reason: testCase.name,
          );
          expect(ordered.sourceText, testCase.ordered, reason: testCase.name);
          expect(
            ordered.lineCount,
            orderedInfo.lineCount,
            reason: testCase.name,
          );

          final plainInfo = plain.info;
          expect(plainInfo.readingOrderMode, 0, reason: testCase.name);
          expect(plainInfo.readingOrderFlags, 0, reason: testCase.name);
          if (testCase.defaultDiffers) {
            expect(
              plain.sourceText == ordered.sourceText &&
                  ordered.sourceByteLength == plain.sourceByteLength,
              isFalse,
              reason:
                  '${testCase.name}: default order differs from reading order',
            );
          }
        }
      },
    );

    test(
      'reading-order details: line counts, vertical writing, formula lines',
      () {
        final twoColumn = _open('reading/two-column.pdf');
        addTearDown(twoColumn.close);
        expect(twoColumn.textSnapshot(0).info.lineCount, 14);
        expect(twoColumn.textSnapshot(0).info.clusterCount, 595);
        final twoOrdered = twoColumn.textSnapshot(
          0,
          flags: TextSnapshotFlags.readingOrder,
        );
        addTearDown(twoOrdered.close);
        expect(twoOrdered.lineCount, 19);
        expect(twoOrdered.info.lineCount, 19);

        final vertical = _open('reading/vertical.pdf');
        addTearDown(vertical.close);
        final verticalOrdered = vertical.textSnapshot(
          0,
          flags: TextSnapshotFlags.readingOrder,
        );
        addTearDown(verticalOrdered.close);
        final verticalCluster = verticalOrdered.cluster(0);
        expect(verticalCluster.writingMode, TextWritingMode.vertical);
        expect(
          verticalCluster.direction,
          anyOf(TextDirection.ttb, TextDirection.btt),
        );

        final rtl = _open('reading/rtl-mixed.pdf');
        addTearDown(rtl.close);
        final rtlPlain = rtl.textSnapshot(0);
        addTearDown(rtlPlain.close);
        expect(rtlPlain.info.lineCount, 4);
        expect(rtlPlain.info.charCount, 43);

        final formula = _open('reading/formula-table.pdf');
        addTearDown(formula.close);
        final formulaOrdered = formula.textSnapshot(
          0,
          flags: TextSnapshotFlags.readingOrder,
        );
        addTearDown(formulaOrdered.close);
        final formulaPlain = formula.textSnapshot(0);
        addTearDown(formulaPlain.close);
        final geometryLine = formulaOrdered.line(2);
        expect(geometryLine.textBytes, 0);
        expect(geometryLine.clusterCount, greaterThan(0));
        expect(formulaPlain.info.lineCount, 9);
        expect(formulaOrdered.info.lineCount, 12);

        final tagged = _open('reading/tagged-structure.pdf');
        addTearDown(tagged.close);
        final taggedPlain = tagged.textSnapshot(0);
        addTearDown(taggedPlain.close);
        expect(
          taggedPlain.sourceText,
          'SECOND-IN-STRUCTURE\nFIRST-IN-STRUCTURE\nA Structure-Aware Heading',
        );
      },
    );

    test('selection and search operate on the ordered text', () {
      final doc = _open('reading/two-column.pdf');
      addTearDown(doc.close);
      final ordered = doc.textSnapshot(
        0,
        flags: TextSnapshotFlags.readingOrder,
      );
      addTearDown(ordered.close);
      final head = ordered.selectLogical(0, 22);
      addTearDown(head.close);
      expect(head.text, ordered.sourceText.substring(0, 22));
      expect(head.reversed, isFalse);

      final result = ordered.search('Columns and Reading Order');
      expect(result.found, isTrue);
      final selection = ordered.selectNormalized(
        result.normStartU16,
        result.normEndU16,
      );
      addTearDown(selection.close);
      expect(selection.text, 'Columns and Reading Order');
    });
  });

  group('font policy and diagnostics', () {
    test(
      'default policy is offline deterministic and reports built-in selection',
      () {
        final doc = _open('text/helvetica-16.pdf');
        addTearDown(doc.close);
        final state = doc.fontPolicy;
        expect(state.flags, FontFlags.defaultFlags);
        expect(state.allowsUserDirs, isTrue);
        expect(state.allowsSystem, isFalse);
        expect(state.isDeterministic, isFalse);
        expect(state.userDirs, isEmpty);
        expect(state.systemDirs, isEmpty);

        final diagnostics = doc.fontDiagnostics(0);
        expect(diagnostics, isNotEmpty);
        final codes = diagnostics.map((FontDiagnostic d) => d.code).toSet();
        expect(codes, contains('pdf/select/identified'));
        expect(codes, contains('pdf/select/deterministic'));
        expect(codes, contains('pdf/select/mapped_builtin'));
        expect(codes, contains('pdf/font/deterministic'));
        for (final diagnostic in diagnostics) {
          expect(diagnostic.code, isNotEmpty);
          expect(diagnostic.message, isNotEmpty);
          expect(
            diagnostic.severity,
            inInclusiveRange(DiagnosticSeverity.info, DiagnosticSeverity.error),
          );
          expect(
            diagnostic.stage,
            anyOf(FontDiagnosticStage.source, FontDiagnosticStage.selection),
          );
        }
        expect(diagnostics.any((FontDiagnostic d) => d.isSelection), isTrue);
      },
    );

    test(
      'user font directory is probed, copied into the handle and reported',
      () {
        final fontDir = fontDirectory();
        final policy = FontPolicy.userDirectories(<String>[fontDir]);
        final doc = QuirewiseDocument.open(
          fixture('text/helvetica-16.pdf'),
          fontPolicy: policy,
          native: testNative(),
        );
        addTearDown(doc.close);

        final state = doc.fontPolicy;
        expect(state.flags, FontFlags.allowUserDirs);
        expect(state.userDirs, <String>[fontDir]);
        expect(state.systemDirs, isEmpty);

        final diagnostics = doc.fontDiagnostics(0);
        final user = diagnostics.where(
          (FontDiagnostic d) => d.code == 'pdf/select/mapped_user',
        );
        expect(user, isNotEmpty, reason: 'user face selected from $fontDir');
        expect(
          diagnostics.any((FontDiagnostic d) => d.path != null),
          isTrue,
          reason: 'user selection reports the host path it read',
        );
        for (final diagnostic in user) {
          if (diagnostic.path != null) {
            expect(diagnostic.path, isNotEmpty);
          }
        }
      },
    );

    test(
      'deterministic mode ignores configured directories and handles are isolated',
      () {
        final fontDir = fontDirectory();
        final first = _open('text/helvetica-16.pdf');
        addTearDown(first.close);
        final second = QuirewiseDocument.open(
          fixture('text/helvetica-16.pdf'),
          fontPolicy: FontPolicy.userDirectories(<String>[fontDir]),
          native: testNative(),
        );
        addTearDown(second.close);
        expect(second.fontPolicy.userDirs, <String>[fontDir]);

        second.setFontPolicy(
          FontPolicy(
            flags: FontFlags.allowUserDirs | FontFlags.deterministic,
            userDirs: <String>[fontDir],
          ),
        );
        final deterministicDiagnostics = second.fontDiagnostics(0);
        expect(
          deterministicDiagnostics.any(
            (FontDiagnostic d) => d.code == 'pdf/select/mapped_user',
          ),
          isFalse,
          reason: 'deterministic mode ignores the user directory',
        );
        expect(
          deterministicDiagnostics.map((FontDiagnostic d) => d.code),
          contains('pdf/font/deterministic'),
        );

        // The first handle keeps its own default policy.
        expect(first.fontPolicy.flags, FontFlags.defaultFlags);
        expect(first.fontPolicy.userDirs, isEmpty);

        second.refreshFonts();
        second.setFontPolicy(null);
        final reset = second.fontPolicy;
        expect(reset.flags, FontFlags.defaultFlags);
        expect(reset.userDirs, isEmpty);
        expect(reset.systemDirs, isEmpty);
      },
    );

    test(
      'invalid font policies are rejected without changing the current policy',
      () {
        final doc = _open('text/helvetica-16.pdf');
        addTearDown(doc.close);
        final before = doc.fontPolicy;
        expect(
          () => doc.setFontPolicy(const FontPolicy(flags: 0x80)),
          throwsStatus(QwvStatus.invalidArgument),
        );
        final after = doc.fontPolicy;
        expect(after.flags, before.flags);
        expect(after.userDirs, before.userDirs);

        expect(
          () => QuirewiseDocument.open(
            fixture('text/helvetica-16.pdf'),
            fontPolicy: const FontPolicy(flags: 0x80),
            native: testNative(),
          ),
          throwsStatus(QwvStatus.invalidArgument),
        );
        final missingDir = QuirewiseDocument.open(
          fixture('text/helvetica-16.pdf'),
          fontPolicy: const FontPolicy(
            flags: FontFlags.allowUserDirs,
            userDirs: <String>['/definitely/not/a/font/directory'],
          ),
          native: testNative(),
        );
        addTearDown(missingDir.close);
        expect(
          missingDir.fontPolicy.userDirs,
          <String>['/definitely/not/a/font/directory'],
          reason:
              'a missing user directory is a policy diagnostic, not an error',
        );
        expect(() => missingDir.fontDiagnostics(0), returnsNormally);
      },
    );
  });

  group('snapshot lifecycle and raw invalid UTF-8 query', () {
    test('unknown snapshot flags, closed snapshots and double close', () {
      final doc = _open('text/search-case.pdf');
      addTearDown(doc.close);
      expect(
        () => doc.textSnapshot(0, flags: 0x80),
        throwsStatus(QwvStatus.invalidArgument),
      );
      final snapshot = doc.textSnapshot(
        0,
        flags:
            TextSnapshotFlags.readingOrder | TextSnapshotFlags.skipGlyphImages,
      );
      expect(snapshot.info.readingOrderMode, 1);
      expect(snapshot.info.syntheticGlyphImageCount, 0);
      snapshot.close();
      snapshot.close();
      expect(snapshot.isClosed, isTrue);
      expect(() => snapshot.sourceText, throwsStateError);
      expect(() => snapshot.info, throwsStateError);
      expect(() => snapshot.normalizedText, throwsStateError);
      expect(() => snapshot.clusterCount, throwsStateError);
      expect(() => snapshot.hitTest(0, 0), throwsStateError);
    });

    test(
      'native search rejects malformed UTF-8 and leaves the result untouched',
      () {
        final doc = _open('text/search-case.pdf');
        addTearDown(doc.close);
        final native = testNative();
        final outSnapshot = calloc<Pointer<Void>>();
        final outResult = calloc<QwvTextSearchResult>();
        final rawQuery = calloc<Uint8>(2);
        try {
          native.check(
            native.textSnapshotOpen(doc.handle, 0, 0, outSnapshot),
            'qwv_text_snapshot_open',
          );
          expect(outSnapshot.value, isNot(nullptr));
          rawQuery[0] = 0xFF;
          rawQuery[1] = 0;
          outResult.ref
            ..structSize = sizeOf<QwvTextSearchResult>()
            ..abiVersion = 3
            ..reserved = 0
            ..found = 0;
          final status = native.textSearch(
            outSnapshot.value,
            rawQuery.cast<Utf8>(),
            0,
            outResult,
          );
          expect(status, QwvStatus.invalidArgument);
          expect(outResult.ref.found, 0);
          expect(outResult.ref.normStartU16, 0);
          expect(outResult.ref.normEndU16, 0);
        } finally {
          if (outSnapshot.value != nullptr) {
            native.textSnapshotClose(outSnapshot.value);
          }
          calloc.free(outSnapshot);
          calloc.free(outResult);
          calloc.free(rawQuery);
        }
      },
    );
  });
}
