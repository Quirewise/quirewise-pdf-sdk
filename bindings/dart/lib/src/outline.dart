/// 目录与页面文本：产品用来做侧栏目录、搜索与高亮。
library;

/// PDF 用户空间里的矩形（pt，原点左下，y 向上）。
final class PdfRect {
  const PdfRect(this.x0, this.y0, this.x1, this.y1);

  final double x0;
  final double y0;
  final double x1;
  final double y1;

  double get width => (x1 - x0).abs();
  double get height => (y1 - y0).abs();

  @override
  String toString() => 'PdfRect($x0, $y0, $x1, $y1)';
}

/// 书签树压平后的一项；`depth` 用于缩进。
final class OutlineEntry {
  const OutlineEntry({
    required this.title,
    required this.pageIndex,
    this.depth = 0,
    this.hasDestination = true,
  });

  final String title;
  final int pageIndex;
  final int depth;
  final bool hasDestination;

  @override
  String toString() => 'OutlineEntry($title -> $pageIndex, depth $depth)';
}

/// 一段文本（或图片占位）及其边界框。
final class TextRun {
  const TextRun({
    required this.rect,
    required this.text,
    this.fontName,
    this.fontSize = 0,
    this.color = 0,
    this.lineId = 0,
    this.isImage = false,
  });

  final PdfRect rect;
  final String text;
  final String? fontName;
  final double fontSize;
  final int color;
  final int lineId;
  final bool isImage;
}

/// 一页的文本快照。
final class PageText {
  const PageText({required this.page, required this.runs});

  final int page;
  final List<TextRun> runs;

  bool get isEmpty => runs.isEmpty;

  /// 把同一行（line_id）的 run 拼起来，行内不再插入换行。
  String get plainText {
    final buffer = StringBuffer();
    var currentLine = -1;
    for (final run in runs) {
      if (run.isImage || run.text.isEmpty) continue;
      if (currentLine != -1 && run.lineId != currentLine) buffer.write('\n');
      buffer.write(run.text);
      currentLine = run.lineId;
    }
    return buffer.toString();
  }
}

/// 搜索命中：页号 + 所在行文本 + 命中 run 的边界框（用于高亮）。
final class SearchHit {
  const SearchHit({
    required this.page,
    required this.snippet,
    required this.rect,
    required this.runIndex,
  });

  final int page;
  final String snippet;
  final PdfRect rect;
  final int runIndex;
}
