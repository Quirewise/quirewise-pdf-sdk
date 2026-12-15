import 'dart:convert';
import 'dart:typed_data';

/// A valid 64x48 JPEG with red/green/blue/yellow quadrants. Tests truncate it
/// to make the PDF open successfully while the raster image decode fails.
const _quadrantsBase64 =
    '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAICAgICAQICAgIDAgIDAwYEAwMDAwcFBQQGCAcJCAgHCAgJ'
    'Cg0LCQoMCggICw8LDA0ODg8OCQsQERAOEQ0ODg7/2wBDAQIDAwMDAwcEBAcOCQgJDg4ODg4ODg4ODg4O'
    'Dg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg7/wAARCAAwAEADAREAAhEBAxEB/8QA'
    'FwABAQEBAAAAAAAAAAAAAAAAAAkKCP/EABQQAQAAAAAAAAAAAAAAAAAAAAD/xAAXAQEBAQEAAAAAAAAA'
    'AAAAAAAACAoJ/8QAFBEBAAAAAAAAAAAAAAAAAAAAAP/aAAwDAQACEQMRAD8A4vSm7+AAAKUJbYVwAAE1'
    '1SN1AAAClCW2FcAABNdUjdQAAApQlthXAAAQbbTHVgAABsUYA1UAAAMdbf4lcAABsUYA1UAAAMdbf4lc'
    'AABsUYA1UAAAP//Z';

/// Synthetic single-page PDF with no images. Rasterization should report zero
/// skipped operations on every library that supports the ABI 2 page call.
Uint8List normalPagePdf() {
  return _buildPdf([
    _ascii('<< /Type /Catalog /Pages 2 0 R >>'),
    _ascii('<< /Type /Pages /Kids [3 0 R] /Count 1 >>'),
    _ascii(
      '<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] '
      '/Contents 4 0 R >>',
    ),
    _stream(_ascii('0 0 200 300 re f')),
  ]);
}

/// The PDF itself opens fine, but its DCT image stream is deliberately
/// truncated so the rasterizer must skip the draw operation and count it.
Uint8List corruptJpegPagePdf() {
  final jpeg = base64Decode(_quadrantsBase64).sublist(0, 40);
  return _buildPdf([
    _ascii('<< /Type /Catalog /Pages 2 0 R >>'),
    _ascii('<< /Type /Pages /Kids [3 0 R] /Count 1 >>'),
    _ascii(
      '<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] '
      '/Contents 4 0 R /Resources << /XObject << /Im0 5 0 R >> >> >>',
    ),
    _stream(_ascii('q 200 0 0 300 0 0 cm /Im0 Do Q')),
    _stream(
      jpeg,
      '/Type /XObject /Subtype /Image /Width 64 /Height 48 '
      '/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode',
    ),
  ]);
}

List<int> _ascii(String text) => ascii.encode(text);

List<int> _stream(List<int> payload, [String attrs = '']) {
  final out = BytesBuilder(copy: false);
  out.add(_ascii('<< $attrs /Length ${payload.length} >>\nstream\n'));
  out.add(payload);
  out.add(_ascii('\nendstream'));
  return out.takeBytes();
}

Uint8List _buildPdf(List<List<int>> objects) {
  final out = BytesBuilder(copy: false);
  out.add(_ascii('%PDF-1.5\n'));
  out.add(const [0x25, 0x80, 0x90, 0xa0, 0xb0, 0x0a]);
  final offsets = <int>[];
  for (var i = 0; i < objects.length; i++) {
    offsets.add(out.length);
    out.add(_ascii('${i + 1} 0 obj\n'));
    out.add(objects[i]);
    out.add(_ascii('\nendobj\n'));
  }
  final xref = out.length;
  out.add(_ascii('xref\n0 ${objects.length + 1}\n'));
  out.add(_ascii('0000000000 65535 f \n'));
  for (final offset in offsets) {
    out.add(_ascii('${offset.toString().padLeft(10, '0')} 00000 n \n'));
  }
  out.add(
    _ascii(
      'trailer\n<< /Size ${objects.length + 1} /Root 1 0 R >>\n'
      'startxref\n$xref\n%%EOF\n',
    ),
  );
  return out.takeBytes();
}
