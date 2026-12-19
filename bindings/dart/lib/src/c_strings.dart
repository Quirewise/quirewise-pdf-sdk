// UTF-8 C-string allocation helpers. Strings are validated as strict UTF-8
// (no unpaired surrogates, no embedded NUL) before crossing the ABI, so a
// malformed Dart string cannot be silently truncated at a NUL byte.
import 'dart:ffi';

import 'package:ffi/ffi.dart';

import 'offsets.dart';

/// Allocates a NUL-terminated UTF-8 copy of [value] with `calloc`.
///
/// Throws [ArgumentError] when [value] contains an embedded NUL and
/// [FormatException] on an unpaired surrogate. Callers release the result
/// with [freeUtf8].
Pointer<Utf8> allocUtf8(String value, {String label = 'string'}) {
  if (value.contains('\u0000')) {
    throw ArgumentError.value(value, label, 'must not contain a NUL byte');
  }
  final bytes = strictUtf8Encode(value);
  final buffer = calloc<Uint8>(bytes.length + 1);
  for (var i = 0; i < bytes.length; i++) {
    buffer[i] = bytes[i];
  }
  buffer[bytes.length] = 0;
  return buffer.cast<Utf8>();
}

/// Releases a pointer produced by [allocUtf8].
void freeUtf8(Pointer<Utf8> pointer) {
  if (pointer != nullptr) {
    calloc.free(pointer.cast<Uint8>());
  }
}

/// Reads a NUL-terminated UTF-8 C string. Returns `null` for a NULL pointer.
String? readUtf8(Pointer<Utf8> pointer) {
  if (pointer == nullptr) return null;
  return pointer.toDartString();
}

/// Reads a UTF-8 C string with an explicit byte length (excluding the NUL).
/// Returns the empty string for a NULL pointer and zero length.
String readUtf8Length(Pointer<Utf8> pointer, int bytes) {
  if (pointer == nullptr) return '';
  if (bytes <= 0) return '';
  return pointer.toDartString(length: bytes);
}

/// Copies a NUL-terminated UTF-8 string when the pointer is non-NULL.
String? copyOwnedUtf8(Pointer<Utf8> pointer) {
  if (pointer == nullptr) return null;
  return pointer.toDartString();
}

/// Allocates an array of NUL-terminated UTF-8 strings for `char *const *`.
///
/// The returned array and its strings stay alive until [freeUtf8Array] is
/// called. `null` is returned for an empty list so callers can pass a NULL
/// pointer, which the ABI treats as "no directories".
Pointer<Pointer<Utf8>>? allocUtf8Array(
  List<String> values, {
  String label = 'paths',
}) {
  if (values.isEmpty) return null;
  final array = calloc<Pointer<Utf8>>(values.length);
  for (var i = 0; i < values.length; i++) {
    (array + i).value = allocUtf8(values[i], label: '$label[$i]');
  }
  return array;
}

/// Releases an array created by [allocUtf8Array].
void freeUtf8Array(Pointer<Pointer<Utf8>>? array, int count) {
  if (array == null) return;
  for (var i = 0; i < count; i++) {
    freeUtf8((array + i).value);
  }
  calloc.free(array);
}

/// Encodes [value] into a raw byte buffer for negative tests that feed
/// deliberately malformed UTF-8 to the native API. Caller frees with
/// `calloc.free`.
Pointer<Uint8> allocRawBytes(List<int> bytes) {
  final buffer = calloc<Uint8>(bytes.length + 1);
  for (var i = 0; i < bytes.length; i++) {
    buffer[i] = bytes[i] & 0xff;
  }
  buffer[bytes.length] = 0;
  return buffer;
}
