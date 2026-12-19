// Strict UTF-8 / UTF-16 helpers used around the ABI 3 text model.
//
// The native snapshot already converts between UTF-8 bytes and UTF-16 code
// units without splitting surrogate pairs. These helpers add the Dart-side
// validation a reader needs before it maps a selection to a byte slice or a
// substring: they reject negative lengths, reversed or out-of-range spans,
// offsets that fall inside a surrogate pair, offsets that fall inside a
// multi-byte UTF-8 sequence, malformed UTF-8 and unpaired surrogates.
import 'dart:convert';
import 'dart:typed_data';

/// Validates a Dart UTF-16 `[start, end)` range over [text].
///
/// Throws [RangeError] for negative, reversed or out-of-range values and
/// [ArgumentError] when an endpoint falls between a high and a low surrogate.
void checkUtf16Range(String text, int start, int end, {String name = 'range'}) {
  if (start < 0) {
    throw RangeError.value(start, '$name.start', 'must not be negative');
  }
  if (end < start) {
    throw RangeError.value(end, '$name.end', 'must not be before start');
  }
  if (end > text.length) {
    throw RangeError.value(
      end,
      '$name.end',
      'must not exceed the UTF-16 length ${text.length}',
    );
  }
  if (start > 0 &&
      start < text.length &&
      _isLowSurrogate(text.codeUnitAt(start))) {
    throw ArgumentError.value(
      start,
      '$name.start',
      'splits a surrogate pair; use the scalar boundary',
    );
  }
  if (end > 0 && end < text.length && _isLowSurrogate(text.codeUnitAt(end))) {
    throw ArgumentError.value(
      end,
      '$name.end',
      'splits a surrogate pair; use the scalar boundary',
    );
  }
}

/// Returns the Dart substring for the validated UTF-16 `[start, end)` span.
String sliceUtf16(String text, int start, int end) {
  checkUtf16Range(text, start, end);
  return text.substring(start, end);
}

/// Validates a UTF-8 byte `[start, end)` range over [bytes].
///
/// Throws [RangeError] for negative, reversed or out-of-range values and
/// [ArgumentError] when an endpoint falls inside a multi-byte sequence.
void checkUtf8Range(
  List<int> bytes,
  int start,
  int end, {
  String name = 'range',
}) {
  if (start < 0) {
    throw RangeError.value(start, '$name.start', 'must not be negative');
  }
  if (end < start) {
    throw RangeError.value(end, '$name.end', 'must not be before start');
  }
  if (end > bytes.length) {
    throw RangeError.value(
      end,
      '$name.end',
      'must not exceed the UTF-8 byte length ${bytes.length}',
    );
  }
  if (start < bytes.length && (bytes[start] & 0xC0) == 0x80) {
    throw ArgumentError.value(
      start,
      '$name.start',
      'falls inside a multi-byte UTF-8 sequence',
    );
  }
  if (end < bytes.length && (bytes[end] & 0xC0) == 0x80) {
    throw ArgumentError.value(
      end,
      '$name.end',
      'falls inside a multi-byte UTF-8 sequence',
    );
  }
}

/// Decodes the validated UTF-8 byte `[start, end)` span strictly.
String sliceUtf8(List<int> bytes, int start, int end) {
  checkUtf8Range(bytes, start, end);
  return strictUtf8Decode(bytes, start: start, end: end);
}

/// Strictly decodes UTF-8 bytes in `[start, end)` into a Dart string.
///
/// Rejects truncated sequences, overlong forms, encoded surrogates and values
/// above U+10FFFF with a [FormatException]; invalid input is never replaced
/// with U+FFFD.
String strictUtf8Decode(List<int> bytes, {int start = 0, int? end}) {
  final stop = end ?? bytes.length;
  if (start < 0 || stop < start || stop > bytes.length) {
    throw RangeError('invalid UTF-8 decode range [$start, $stop)');
  }
  final units = <int>[];
  var i = start;
  while (i < stop) {
    final b0 = bytes[i];
    int scalar;
    if (b0 < 0x80) {
      scalar = b0;
      i += 1;
    } else if ((b0 & 0xE0) == 0xC0) {
      if (i + 1 >= stop) {
        throw const FormatException('truncated 2-byte sequence');
      }
      final b1 = bytes[i + 1];
      if ((b1 & 0xC0) != 0x80) {
        throw const FormatException('invalid continuation byte');
      }
      scalar = ((b0 & 0x1F) << 6) | (b1 & 0x3F);
      if (scalar < 0x80) {
        throw const FormatException('overlong 2-byte sequence');
      }
      i += 2;
    } else if ((b0 & 0xF0) == 0xE0) {
      if (i + 2 >= stop) {
        throw const FormatException('truncated 3-byte sequence');
      }
      final b1 = bytes[i + 1];
      final b2 = bytes[i + 2];
      if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) {
        throw const FormatException('invalid continuation byte');
      }
      scalar = ((b0 & 0x0F) << 12) | ((b1 & 0x3F) << 6) | (b2 & 0x3F);
      if (scalar < 0x800) {
        throw const FormatException('overlong 3-byte sequence');
      }
      if (scalar >= 0xD800 && scalar <= 0xDFFF) {
        throw const FormatException('UTF-8 encodes a surrogate code point');
      }
      i += 3;
    } else if ((b0 & 0xF8) == 0xF0) {
      if (i + 3 >= stop) {
        throw const FormatException('truncated 4-byte sequence');
      }
      final b1 = bytes[i + 1];
      final b2 = bytes[i + 2];
      final b3 = bytes[i + 3];
      if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80) {
        throw const FormatException('invalid continuation byte');
      }
      scalar =
          ((b0 & 0x07) << 18) |
          ((b1 & 0x3F) << 12) |
          ((b2 & 0x3F) << 6) |
          (b3 & 0x3F);
      if (scalar < 0x10000 || scalar > 0x10FFFF) {
        throw const FormatException('invalid 4-byte scalar value');
      }
      i += 4;
    } else {
      throw FormatException(
        'invalid UTF-8 lead byte 0x${b0.toRadixString(16)}',
      );
    }
    if (scalar <= 0xFFFF) {
      units.add(scalar);
    } else {
      final v = scalar - 0x10000;
      units.add(0xD800 + (v >> 10));
      units.add(0xDC00 + (v & 0x3FF));
    }
  }
  return String.fromCharCodes(units);
}

/// Strictly encodes [text] as UTF-8. Throws [FormatException] on an unpaired
/// high or low surrogate instead of emitting replacement bytes.
Uint8List strictUtf8Encode(String text) {
  final out = BytesBuilder(copy: false);
  var i = 0;
  while (i < text.length) {
    final unit = text.codeUnitAt(i);
    int scalar;
    if (_isHighSurrogate(unit)) {
      if (i + 1 >= text.length || !_isLowSurrogate(text.codeUnitAt(i + 1))) {
        throw FormatException(
          'unpaired high surrogate U+${unit.toRadixString(16)} at $i',
        );
      }
      scalar =
          0x10000 + ((unit - 0xD800) << 10) + (text.codeUnitAt(i + 1) - 0xDC00);
      i += 2;
    } else if (_isLowSurrogate(unit)) {
      throw FormatException(
        'unpaired low surrogate U+${unit.toRadixString(16)} at $i',
      );
    } else {
      scalar = unit;
      i += 1;
    }
    if (scalar < 0x80) {
      out.addByte(scalar);
    } else if (scalar < 0x800) {
      out.addByte(0xC0 | (scalar >> 6));
      out.addByte(0x80 | (scalar & 0x3F));
    } else if (scalar < 0x10000) {
      out.addByte(0xE0 | (scalar >> 12));
      out.addByte(0x80 | ((scalar >> 6) & 0x3F));
      out.addByte(0x80 | (scalar & 0x3F));
    } else {
      out.addByte(0xF0 | (scalar >> 18));
      out.addByte(0x80 | ((scalar >> 12) & 0x3F));
      out.addByte(0x80 | ((scalar >> 6) & 0x3F));
      out.addByte(0x80 | (scalar & 0x3F));
    }
  }
  return out.takeBytes();
}

/// Number of UTF-16 code units [text] occupies (the Dart `String.length`).
int utf16Length(String text) => text.length;

/// Number of Unicode scalar values in [text]; surrogate pairs count once.
int scalarCount(String text) {
  var count = 0;
  for (var i = 0; i < text.length; i++) {
    final unit = text.codeUnitAt(i);
    if (_isHighSurrogate(unit) && i + 1 < text.length) {
      final next = text.codeUnitAt(i + 1);
      if (_isLowSurrogate(next)) i += 1;
    }
    count += 1;
  }
  return count;
}

/// Number of UTF-8 bytes [text] encodes to without allocating.
int utf8Length(String text) {
  var bytes = 0;
  for (var i = 0; i < text.length; i++) {
    final unit = text.codeUnitAt(i);
    if (unit < 0x80) {
      bytes += 1;
    } else if (unit < 0x800) {
      bytes += 2;
    } else if (_isHighSurrogate(unit)) {
      if (i + 1 >= text.length || !_isLowSurrogate(text.codeUnitAt(i + 1))) {
        throw FormatException('unpaired high surrogate at $i');
      }
      bytes += 4;
      i += 1;
    } else if (unit >= 0xD800 && unit <= 0xDFFF) {
      throw FormatException('unpaired surrogate U+${unit.toRadixString(16)}');
    } else {
      bytes += 3;
    }
  }
  return bytes;
}

/// Converts a UTF-16 code-unit offset in [text] to its UTF-8 byte offset.
///
/// An interior offset inside a surrogate pair maps to the start of its scalar;
/// it never splits a pair. Throws [RangeError] for out-of-range offsets and
/// [FormatException] for unpaired surrogates before the offset.
int utf16OffsetToUtf8Byte(String text, int u16) {
  if (u16 < 0 || u16 > text.length) {
    throw RangeError.value(u16, 'u16', 'must be within 0..${text.length}');
  }
  var bytes = 0;
  var i = 0;
  while (i < u16) {
    final unit = text.codeUnitAt(i);
    if (unit < 0x80) {
      bytes += 1;
    } else if (unit < 0x800) {
      bytes += 2;
    } else if (_isHighSurrogate(unit)) {
      if (i + 1 < text.length && _isLowSurrogate(text.codeUnitAt(i + 1))) {
        if (u16 == i + 1) {
          // An interior offset maps to the start of its scalar.
          return bytes;
        }
        bytes += 4;
        i += 2;
        continue;
      }
      throw FormatException('unpaired high surrogate at $i');
    } else if (_isLowSurrogate(unit)) {
      throw FormatException('unpaired low surrogate at $i');
    } else {
      bytes += 3;
    }
    i += 1;
  }
  return bytes;
}

/// Decodes [bytes] as UTF-8 without throwing; returns `null` on malformed input.
String? tryStrictUtf8Decode(List<int> bytes, {int start = 0, int? end}) {
  try {
    return strictUtf8Decode(bytes, start: start, end: end);
  } on FormatException {
    return null;
  } on RangeError {
    return null;
  }
}

/// Convenience wrapper used by tests and examples to report a byte count.
int utf8ByteCount(String text) => utf8.encode(text).length;

bool _isHighSurrogate(int unit) => unit >= 0xD800 && unit <= 0xDBFF;
bool _isLowSurrogate(int unit) => unit >= 0xDC00 && unit <= 0xDFFF;
