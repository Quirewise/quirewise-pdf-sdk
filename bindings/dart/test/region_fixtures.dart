import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

/// One synthetic geometry fixture: (label, r, g, b, ux0, uy0, ux1, uy1) in
/// PDF user space.
typedef Block = (
  String,
  double,
  double,
  double,
  double,
  double,
  double,
  double,
);

const List<Block> coordsBlocks = [
  ('red', 1.0, 0.0, 0.0, 30, 40, 90, 120),
  ('green', 0.2, 0.7, 0.2, 150, 240, 210, 320),
  ('blue', 0.0, 0.0, 1.0, 20, 200, 70, 330),
  ('black', 0.0, 0.0, 0.0, 100, 30, 140, 90),
  ('yellow', 1.0, 0.85, 0.0, 100, 150, 220, 180),
];

const List<Block> userUnit2Blocks = [
  ('red', 1.0, 0.0, 0.0, 20, 30, 50, 60),
  ('blue', 0.0, 0.0, 1.0, 70, 25, 100, 45),
  ('black', 0.0, 0.0, 0.0, 10, 20, 14, 24),
];

const List<Block> crossBandBlocks = [
  ('red', 1.0, 0.0, 0.0, 10, 10, 20, 20),
  ('green', 0.2, 0.7, 0.2, 10, 40, 20, 50),
  ('blue', 0.0, 0.0, 1.0, 10, 70, 20, 80),
  // Rules whose display top-down spans are [30,31), [60,61), and x [40,41).
  ('rule-y30', 0.0, 0.0, 0.0, 0, 59, 120, 60),
  ('rule-y60', 0.0, 0.0, 0.0, 0, 29, 120, 30),
  ('rule-x40', 0.0, 0.0, 0.0, 40, 0, 41, 90),
];

String _content(List<Block> blocks) {
  final parts = <String>[];
  for (final b in blocks) {
    parts.add(
      '${b.$2} ${b.$3} ${b.$4} rg '
      '${b.$5} ${b.$6} ${b.$7 - b.$5} ${b.$8 - b.$6} re f',
    );
  }
  return '${parts.join('\n')}\n';
}

/// Builds a deterministic minimal one-page PDF.
Uint8List buildPdf({
  required List<double> media,
  required List<double> crop,
  required int rotate,
  double userUnit = 1,
  required String content,
}) {
  final page =
      '<< /Type /Page /Parent 2 0 R '
      '/MediaBox [${media.join(' ')}] '
      '/CropBox [${crop.join(' ')}] '
      '/Rotate $rotate'
      '${userUnit == 1 ? '' : ' /UserUnit ${userUnit.toStringAsFixed(1)}'} '
      '/Contents 4 0 R /Resources << >> >>';
  final objects = <String>[
    '<< /Type /Catalog /Pages 2 0 R >>',
    '<< /Type /Pages /Kids [3 0 R] /Count 1 >>',
    page,
    '<< /Length ${content.length} >>\nstream\n$content\nendstream',
  ];
  final out = BytesBuilder();
  out.add(latin1.encode('%PDF-1.4\n'));
  final offsets = <int>[];
  for (var i = 0; i < objects.length; i++) {
    offsets.add(out.length);
    out.add(latin1.encode('${i + 1} 0 obj\n${objects[i]}\nendobj\n'));
  }
  final xref = out.length;
  final sb = StringBuffer('xref\n0 ${objects.length + 1}\n');
  sb.write('0000000000 65535 f \n');
  for (final off in offsets) {
    sb.write('${off.toString().padLeft(10, '0')} 00000 n \n');
  }
  sb.write(
    'trailer\n<< /Size ${objects.length + 1} /Root 1 0 R >>\n'
    'startxref\n$xref\n%%EOF\n',
  );
  out.add(latin1.encode(sb.toString()));
  return out.toBytes();
}

/// Expected display rectangle `[x0, y0, x1, y1]` with top-left origin, y down,
/// in display points (user points × UserUnit). This is an independent spec
/// oracle for the tests, not production code.
List<double> displayRect({
  required List<double> crop,
  required int rotate,
  double userUnit = 1,
  required List<double> userRect,
}) {
  final cx0 = crop[0], cy0 = crop[1], cx1 = crop[2], cy1 = crop[3];
  final ux0 = userRect[0], uy0 = userRect[1];
  final ux1 = userRect[2], uy1 = userRect[3];
  final cw = cx1 - cx0;
  final ch = cy1 - cy0;
  double rx0, rx1, ry0, ry1;
  switch (rotate) {
    case 90:
      rx0 = uy0 - cy0;
      rx1 = uy1 - cy0;
      ry0 = cx1 - ux1;
      ry1 = cx1 - ux0;
    case 180:
      rx0 = cx1 - ux1;
      rx1 = cx1 - ux0;
      ry0 = cy1 - uy1;
      ry1 = cy1 - uy0;
    case 270:
      rx0 = cy1 - uy1;
      rx1 = cy1 - uy0;
      ry0 = ux0 - cx0;
      ry1 = ux1 - cx0;
    default:
      rx0 = ux0 - cx0;
      rx1 = ux1 - cx0;
      ry0 = uy0 - cy0;
      ry1 = uy1 - cy0;
  }
  final hPt = (rotate == 90 || rotate == 270 ? cw : ch) * userUnit;
  return [
    rx0 * userUnit,
    hPt - ry1 * userUnit,
    rx1 * userUnit,
    hPt - ry0 * userUnit,
  ];
}

/// Writes the shared U04 fixtures under [dir] and returns name → path.
Map<String, String> writeFixtures(Directory dir) {
  final paths = <String, String>{};
  void add(
    String name,
    List<double> media,
    List<double> crop,
    int rotate,
    double userUnit,
    String content,
  ) {
    final file = File('${dir.path}${Platform.pathSeparator}$name');
    file.writeAsBytesSync(
      buildPdf(
        media: media,
        crop: crop,
        rotate: rotate,
        userUnit: userUnit,
        content: content,
      ),
      flush: true,
    );
    paths[name] = file.path;
  }

  for (final rotate in [0, 90, 180, 270]) {
    add(
      'coords-rot$rotate.pdf',
      [0, 0, 300, 400],
      [20, 30, 220, 330],
      rotate,
      1,
      _content(coordsBlocks),
    );
    add(
      'userunit2-rot$rotate.pdf',
      [0, 0, 120, 80],
      [10, 20, 110, 70],
      rotate,
      2,
      _content(userUnit2Blocks),
    );
  }
  add(
    'cross-band.pdf',
    [0, 0, 120, 90],
    [0, 0, 120, 90],
    0,
    1,
    _content(crossBandBlocks),
  );
  add('empty-100x60.pdf', [0, 0, 100, 60], [0, 0, 100, 60], 0, 1, '');
  return paths;
}
