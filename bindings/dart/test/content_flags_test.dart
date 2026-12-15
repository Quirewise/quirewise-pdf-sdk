import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

String fixture(String name) {
  for (final candidate in [
    'test/fixtures/content/$name',
    'bindings/dart/test/fixtures/content/$name',
  ]) {
    if (File(candidate).existsSync()) return File(candidate).absolute.path;
  }
  return File('test/fixtures/content/$name').absolute.path;
}

/// One expected page row. Tri-state fields are `null` = unknown.
class _Case {
  const _Case(
    this.file,
    this.page,
    this.hasText,
    this.hasVisibleText,
    this.hasSearchableText,
    this.hasTransparency,
    this.textRuns,
    this.reasonBits,
  );

  final String file;
  final int page;
  final bool? hasText;
  final bool? hasVisibleText;
  final bool? hasSearchableText;
  final bool? hasTransparency;
  final int textRuns;
  final int reasonBits;
}

const _cases = <_Case>[
  // 1. pure scan: an image XObject only.
  _Case('01-scan-only.pdf', 0, false, false, false, false, 0, 0),
  // 2. hidden OCR text layer: Tr 3, clipped away, hidden OCG.
  _Case('02-hidden-ocr.pdf', 0, true, false, true, false, 1, 0),
  _Case('02-hidden-ocr.pdf', 1, true, false, true, false, 1, 0),
  _Case('02-hidden-ocr.pdf', 2, true, false, true, false, 1, 0),
  // 3. ordinary visible, extractable text.
  _Case('03-normal-text.pdf', 0, true, true, true, false, 1, 0),
  // 4. transparent content: alpha, image /SMask, form group, soft mask.
  _Case('04-transparent.pdf', 0, false, false, false, true, 0, 0),
  _Case('04-transparent.pdf', 1, false, false, false, true, 0, 0),
  _Case('04-transparent.pdf', 2, false, false, false, true, 0, 0),
  _Case('04-transparent.pdf', 3, false, false, false, true, 0, 0),
  // 5. unknown: undecodable content, undecodable form, missing resource.
  _Case(
    '05-unknown.pdf',
    0,
    null,
    null,
    null,
    null,
    0,
    pageContentUnknownContentFilter,
  ),
  _Case(
    '05-unknown.pdf',
    1,
    null,
    null,
    false,
    null,
    0,
    pageContentUnknownStreamDecode,
  ),
  _Case(
    '05-unknown.pdf',
    2,
    null,
    null,
    false,
    null,
    0,
    pageContentUnknownResource,
  ),
  // detail: text only inside a Form / an annotation appearance / alpha annot.
  _Case('06-form-annot.pdf', 0, true, true, false, false, 0, 0),
  _Case('06-form-annot.pdf', 1, true, true, false, false, 0, 0),
  _Case('06-form-annot.pdf', 2, false, false, false, true, 0, 0),
  // detail: text combined with transparency.
  _Case('07-combined.pdf', 0, true, true, true, true, 1, 0),
  _Case('07-combined.pdf', 1, true, true, false, true, 0, 0),
];

void main() {
  final library = QuirewiseBindings.tryLoad();
  final hasFlags = library?.supportsPageContentFlags ?? false;
  final libraryReady = library != null;

  group('快速几何读取', () {
    test(
      'pageInfo() 默认不检测内容；detectContent 才扫描；rasterize 不触发检测',
      () async {
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        await source.open(fixture('03-normal-text.pdf'));

        final fast = await source.pageInfo(0);
        expect(fast.width, 300);
        expect(fast.height, 200);
        expect(fast.rotation, 0);
        expect(fast.hasText, isNull);
        expect(fast.hasVisibleText, isNull);
        expect(fast.hasSearchableText, isNull);
        expect(fast.hasTransparency, isNull);
        expect(fast.hasTextKnown, isFalse);
        expect(fast.hasTransparencyKnown, isFalse);
        expect(fast.hasVisibleTextKnown, isFalse);
        expect(fast.hasSearchableTextKnown, isFalse);
        expect(fast.contentUnknownReason, 0);

        // rasterize() goes through pageInfo(page) (default: fast geometry).
        // It must not turn content detection on.
        final raster = await source.rasterize(
          const RasterRequest(page: 0, scale: 0.1, outWidth: 30, outHeight: 20),
        );
        expect(raster.width, greaterThan(0));
        expect(raster.rgba.length, raster.width * raster.height * 4);
        final afterRaster = await source.pageInfo(0);
        expect(afterRaster.hasText, isNull);
        expect(afterRaster.hasTransparency, isNull);

        // Explicit opt-in on the cached geometry entry.
        final detected = await source.pageInfo(0, detectContent: true);
        if (hasFlags) {
          expect(detected.hasText, isTrue);
          expect(detected.hasVisibleText, isTrue);
          expect(detected.hasSearchableText, isTrue);
          expect(detected.hasTransparency, isFalse);
          expect(detected.hasTextKnown, isTrue);
          expect(
            detected.contentUnknownReason & pageContentUnknownUnavailable,
            0,
          );
          // A later fast call may reuse the cached detected values.
          final cached = await source.pageInfo(0);
          expect(cached.hasText, isTrue);
          expect(cached.hasTransparency, isFalse);
        } else {
          expect(detected.hasText, isNull);
          expect(detected.hasVisibleText, isNull);
          expect(detected.hasSearchableText, isNull);
          expect(detected.hasTransparency, isNull);
          expect(
            detected.contentUnknownReason & pageContentUnknownUnavailable,
            isNot(0),
          );
        }
      },
      skip: libraryReady ? false : '需要 ABI 2 的 quirewise 动态库',
    );
  });

  group('五类页面内容标志', () {
    for (final c in _cases) {
      test(
        '${c.file} 第 ${c.page} 页',
        () async {
          final source = QuirewiseDocumentSource();
          addTearDown(source.close);
          await source.open(fixture(c.file));

          final page = await source.pageInfo(c.page, detectContent: true);
          expect(page.index, c.page);
          expect(page.width, 300);
          expect(page.height, 200);
          expect(page.rotation, 0);

          final text = await source.pageText(c.page);
          final textRuns = text.runs
              .where((run) => !run.isImage && run.text.isNotEmpty)
              .length;
          expect(textRuns, c.textRuns);

          if (hasFlags) {
            expect(page.hasText, c.hasText, reason: 'hasText');
            expect(page.hasVisibleText, c.hasVisibleText, reason: 'visible');
            expect(
              page.hasSearchableText,
              c.hasSearchableText,
              reason: 'searchable',
            );
            expect(page.hasTransparency, c.hasTransparency, reason: 'alpha');
            expect(page.hasTextKnown, c.hasText != null);
            expect(
              page.contentUnknownReason & c.reasonBits,
              c.reasonBits,
              reason: 'unknown reason bits',
            );
            expect(
              page.contentUnknownReason & pageContentUnknownUnavailable,
              0,
              reason: 'modern library must not report the unavailable bit',
            );
            // Text searchability is defined by the extractor's scope.
            if (c.hasSearchableText != null) {
              expect(page.hasSearchableText, textRuns > 0);
            }
          } else {
            // Older ABI 2 library: every content field stays unknown.
            expect(page.hasText, isNull);
            expect(page.hasVisibleText, isNull);
            expect(page.hasSearchableText, isNull);
            expect(page.hasTransparency, isNull);
            expect(
              page.contentUnknownReason & pageContentUnknownUnavailable,
              isNot(0),
            );
          }
        },
        skip: libraryReady ? false : '需要 ABI 2 的 quirewise 动态库',
      );
    }
  });

  group('隐藏 OCR 层与可见文本的差异', () {
    test(
      '隐藏 OCR：有文字/可搜索但不可见；普通文字可见且可搜索',
      () async {
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);

        await source.open(fixture('02-hidden-ocr.pdf'));
        final hidden = await source.pageInfo(0, detectContent: true);
        final hiddenText = await source.pageText(0);
        expect(
          hiddenText.runs.where((run) => !run.isImage && run.text.isNotEmpty),
          isNotEmpty,
        );
        if (hasFlags) {
          expect(hidden.hasText, isTrue);
          expect(hidden.hasVisibleText, isFalse);
          expect(hidden.hasSearchableText, isTrue);
          expect(hidden.hasTransparency, isFalse);
        } else {
          expect(hidden.hasText, isNull);
          expect(hidden.hasVisibleText, isNull);
          expect(hidden.hasSearchableText, isNull);
          expect(hidden.hasTransparency, isNull);
        }

        await source.open(fixture('03-normal-text.pdf'));
        final visible = await source.pageInfo(0, detectContent: true);
        if (hasFlags) {
          expect(visible.hasText, isTrue);
          expect(visible.hasVisibleText, isTrue);
          expect(visible.hasSearchableText, isTrue);
          expect(visible.hasTransparency, isFalse);
        } else {
          expect(visible.hasText, isNull);
          expect(visible.hasVisibleText, isNull);
        }
      },
      skip: libraryReady ? false : '需要 ABI 2 的 quirewise 动态库',
    );
  });

  group('旧 ABI 2 动态库回退', () {
    test(
      '缺 qwv_page_content_flags 时内容字段保持未知，不转成 false/true',
      () async {
        expect(library, isNotNull);
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);

        await source.open(fixture('01-scan-only.pdf'));
        final scanPage = await source.pageInfo(0, detectContent: true);
        expect(scanPage.width, 300);

        await source.open(fixture('04-transparent.pdf'));
        final transparent = await source.pageInfo(0, detectContent: true);

        if (hasFlags) {
          expect(library!.supportsPageContentFlags, isTrue);
          expect(scanPage.hasTextKnown, isTrue);
          expect(scanPage.hasText, isFalse);
          expect(scanPage.hasTransparencyKnown, isTrue);
          expect(scanPage.hasTransparency, isFalse);
          expect(transparent.hasTransparencyKnown, isTrue);
          expect(transparent.hasTransparency, isTrue);
        } else {
          expect(library!.supportsPageContentFlags, isFalse);
          expect(scanPage.hasTextKnown, isFalse);
          expect(scanPage.hasTransparencyKnown, isFalse);
          expect(transparent.hasTextKnown, isFalse);
          expect(transparent.hasTransparencyKnown, isFalse);
          expect(scanPage.hasText, isNull);
          expect(scanPage.hasVisibleText, isNull);
          expect(scanPage.hasSearchableText, isNull);
          expect(scanPage.hasTransparency, isNull);
          expect(transparent.hasText, isNull);
          expect(transparent.hasVisibleText, isNull);
          expect(transparent.hasSearchableText, isNull);
          expect(transparent.hasTransparency, isNull);
          expect(
            scanPage.contentUnknownReason & pageContentUnknownUnavailable,
            isNot(0),
          );
          expect(
            transparent.contentUnknownReason & pageContentUnknownUnavailable,
            isNot(0),
          );
        }
      },
      skip: libraryReady ? false : '需要 ABI 2 的 quirewise 动态库',
    );
  });
}
