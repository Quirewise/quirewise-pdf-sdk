// Minimal RGBA8 PNG encoder used by the reader example and annotated-image
// tests. It writes a standard 8-bit truecolour-with-alpha PNG using the
// platform zlib implementation from `dart:io`; no external package is needed.
import 'dart:io';
import 'dart:typed_data';

/// Encodes top-down, tightly packed RGBA8 pixels as a PNG file.
///
/// [pixels] must hold `width * height * 4` bytes in RGBA order. Throws
/// [ArgumentError] for invalid dimensions or a short buffer.
Uint8List encodeRgbaPng(Uint8List pixels, int width, int height) {
  if (width <= 0 || height <= 0) {
    throw ArgumentError('PNG dimensions must be positive: ${width}x$height');
  }
  final expected = width * height * 4;
  if (pixels.length != expected) {
    throw ArgumentError(
      'RGBA buffer has ${pixels.length} bytes; expected $expected',
    );
  }
  final raw = Uint8List(height * (1 + width * 4));
  var src = 0;
  var dst = 0;
  for (var y = 0; y < height; y++) {
    raw[dst++] = 0; // filter type 0 (None)
    raw.setRange(dst, dst + width * 4, pixels, src);
    src += width * 4;
    dst += width * 4;
  }
  final compressed = ZLibCodec().encode(raw);
  final out = BytesBuilder(copy: false);
  out.add(const <int>[0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]);

  final header = ByteData(13)
    ..setUint32(0, width)
    ..setUint32(4, height)
    ..setUint8(8, 8) // bit depth
    ..setUint8(9, 6) // colour type: RGBA
    ..setUint8(10, 0) // compression
    ..setUint8(11, 0) // filter
    ..setUint8(12, 0); // interlace
  out.add(_chunk('IHDR', header.buffer.asUint8List()));
  out.add(_chunk('IDAT', Uint8List.fromList(compressed)));
  out.add(_chunk('IEND', const <int>[]));
  return out.takeBytes();
}

Uint8List _chunk(String type, List<int> data) {
  final out = BytesBuilder(copy: false);
  final length = ByteData(4)..setUint32(0, data.length);
  out.add(length.buffer.asUint8List());
  final typeBytes = Uint8List.fromList(type.codeUnits);
  out.add(typeBytes);
  out.add(data);
  var crc = 0xffffffff;
  crc = _crc32(crc, typeBytes);
  crc = _crc32(crc, data);
  final crcBytes = ByteData(4)..setUint32(0, crc ^ 0xffffffff);
  out.add(crcBytes.buffer.asUint8List());
  return out.takeBytes();
}

int _crc32(int crc, List<int> bytes) {
  for (final byte in bytes) {
    crc ^= byte;
    for (var bit = 0; bit < 8; bit++) {
      crc = (crc & 1) != 0 ? (crc >>> 1) ^ 0xedb88320 : crc >>> 1;
    }
  }
  return crc;
}
