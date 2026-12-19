// Shared helpers for the ABI 3 test suite.
//
// Tests run against real shared libraries only. The library under test is
// selected with `QUIREWISE_DLL`; an ABI 2 library for rejection tests is
// selected with `QUIREWISE_ABI2_LIBRARY`; a directory containing a user font
// for policy tests is selected with `QUIREWISE_TEST_FONT_DIR`. Missing
// configuration is an explicit test failure, never a skipped test.
import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

/// Reads a required environment variable or fails the calling test loudly.
String requireEnv(String name) {
  final value = Platform.environment[name];
  if (value == null || value.isEmpty) {
    throw StateError(
      'Environment variable $name is required for this test suite. '
      'Set it to the real artefact path as described in README.md.',
    );
  }
  return value;
}

/// Absolute path of the ABI 3 library under test.
String libraryPath() => File(requireEnv('QUIREWISE_DLL')).absolute.path;

/// Absolute path of a real ABI 2 library used only for rejection tests.
String abi2LibraryPath() =>
    File(requireEnv('QUIREWISE_ABI2_LIBRARY')).absolute.path;

/// Absolute path of a directory holding at least one usable font file.
String fontDirectory() {
  final path = Directory(requireEnv('QUIREWISE_TEST_FONT_DIR')).absolute.path;
  if (!Directory(path).existsSync()) {
    throw StateError('QUIREWISE_TEST_FONT_DIR does not exist: $path');
  }
  return path;
}

/// Locates a fixture relative to the package's `test/fixtures` directory.
String fixture(String relative) {
  final candidates = <String>[
    'test/fixtures/$relative',
    'bindings/dart/test/fixtures/$relative',
  ];
  for (final candidate in candidates) {
    final file = File(candidate);
    if (file.existsSync()) return file.absolute.path;
  }
  throw StateError(
    'fixture not found: $relative (run tests from bindings/dart)',
  );
}

/// Absolute path of the package directory.
String packageDirectory() {
  for (final candidate in <String>['.', 'bindings/dart']) {
    if (File('$candidate/pubspec.yaml').existsSync()) {
      return Directory(candidate).absolute.path;
    }
  }
  return Directory.current.absolute.path;
}

/// Cached ABI 3 binding for the library under test.
QuirewiseNative testNative() =>
    _sharedNative ??= QuirewiseNative.load(libraryPath: libraryPath());

QuirewiseNative? _sharedNative;

/// Verifies that [native] is the library configured for the run.
///
/// When `QUIREWISE_EXPECT_SHA256` is set, the reported SHA-256 must match it
/// exactly; the value is reported by the reader example and recorded in the
/// acceptance evidence.
void expectLibraryIdentity(QuirewiseNative native) {
  final expected = Platform.environment['QUIREWISE_EXPECT_SHA256'];
  if (expected != null && expected.isNotEmpty) {
    if (native.librarySha256 != expected.toLowerCase()) {
      throw StateError(
        'library SHA-256 mismatch for ${native.libraryPath}: '
        'reported ${native.librarySha256}, expected ${expected.toLowerCase()}',
      );
    }
  }
}

/// Matches a [QuirewiseStatusException] with exactly [status].
Matcher throwsStatus(int status) => throwsA(
  isA<QuirewiseStatusException>().having(
    (QuirewiseStatusException error) => error.status,
    'status',
    status,
  ),
);
