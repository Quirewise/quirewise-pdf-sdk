// Loads one native library through the ABI 3 binding and reports the outcome
// with a stable exit code. Used by permission-denied tests (for example when
// the suite runs as root and a child process must drop privileges) and by
// release verification:
//
//   0 loaded, 2 missing, 3 load failed, 4 incompatible ABI, 64 usage.
import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';

void main(List<String> arguments) {
  if (arguments.length != 1) {
    stderr.writeln('usage: load_probe.dart <library-path>');
    exitCode = 64;
    return;
  }
  final path = arguments.single;
  try {
    final native = QuirewiseNative.load(libraryPath: path);
    stdout.writeln(
      'LOADED abi=${native.abiVersion} version=${native.version} '
      'path=${native.libraryPath} sha256=${native.librarySha256}',
    );
    exitCode = 0;
  } on QuirewiseLibraryMissingException catch (error) {
    stdout.writeln('MISSING ${error.message}');
    exitCode = 2;
  } on QuirewiseLibraryLoadException catch (error) {
    stdout.writeln('LOAD_FAILED ${error.message}');
    exitCode = 3;
  } on QuirewiseIncompatibleLibraryException catch (error) {
    stdout.writeln(
      'INCOMPATIBLE reported=${error.reportedAbi} '
      'expected=${error.expectedAbi} ${error.message}',
    );
    exitCode = 4;
  } on QuirewiseException catch (error) {
    stdout.writeln('ERROR ${error.message}');
    exitCode = 5;
  }
}
