/// Single-page printing through Windows' local Microsoft Print to PDF driver.
library;

import 'dart:ffi';
import 'dart:io';

import 'package:ffi/ffi.dart';
import 'package:quirewise_pdf/quirewise_pdf.dart';

import 'src/pdf_queue.dart';

/// Prints one complete page to a new PDF file and returns the Windows job ID.
///
/// The source is always a PRINT raster. The reader never sends the input PDF,
/// an original font or a VIEW bitmap to the spooler.
/// Restricted documents remain subject to the binding's 150 dpi limit.
Future<int> printPageToPdf(
  QuirewiseDocument document,
  File output, {
  int page = 0,
  int dpi = 144,
}) async {
  RangeError.checkValueInInterval(dpi, 1, 600, 'dpi');
  final path = output.absolute.path;
  if (Platform.isWindows) requireLocalPath(path);
  if (!path.toLowerCase().endsWith('.pdf') ||
      FileSystemEntity.typeSync(path, followLinks: false) !=
          FileSystemEntityType.notFound) {
    throw FileSystemException('Choose a new .pdf file', path);
  }
  if ((document.native.capabilities & CapabilityBits.rasterPrint) == 0) {
    throw UnsupportedError('This library does not provide PRINT rasters');
  }
  final permission = document.securityInfo.printPermission;
  final image = document.raster(
    page,
    request: RasterRequest(
      purpose: RasterPurpose.print,
      scale: dpi / PrintPolicy.pointsPerInch,
    ),
  );
  if (image.purpose != RasterPurpose.print ||
      image.truncated ||
      image.width <= 0 ||
      image.height <= 0 ||
      (permission != PrintPermission.allowed &&
          permission != PrintPermission.reducedQuality)) {
    throw StateError('A complete, permitted PRINT raster is required');
  }
  if (!Platform.isWindows || sizeOf<IntPtr>() != 8) {
    throw UnsupportedError('This example requires 64-bit Windows');
  }
  final parent = output.absolute.parent.resolveSymbolicLinksSync();
  requireLocalPath(parent);
  final dir = Directory(parent).createTempSync('qw-print-');
  final staged = File('${dir.path}\\page.pdf');
  try {
    final job = using(
      (arena) => submitPrintJob(
        arena,
        image,
        dpi,
        staged.path,
        fit:
            permission == PrintPermission.allowed &&
            !document.viewPreferences.printScalingNone,
      ),
    );
    // EndDoc can return before the spooler has finished writing the PDF.
    final clock = Stopwatch()..start();
    while (!_finished(staged)) {
      if (clock.elapsed > const Duration(seconds: 60)) {
        throw FileSystemException('Timed out waiting for print job $job', path);
      }
      await Future<void>.delayed(const Duration(milliseconds: 100));
    }
    final check = QuirewiseDocument.open(staged.path, native: document.native);
    try {
      if (check.pageCount != 1 || check.repairCount != 0) {
        throw StateError('Expected a single, complete PDF page');
      }
      check.pageGeometry(0);
    } finally {
      check.close();
    }
    publishPdf(staged.path, path);
    return job;
  } finally {
    if (staged.existsSync()) staged.deleteSync();
    dir.deleteSync();
  }
}

bool _finished(File pdf) {
  try {
    final file = pdf.openSync();
    try {
      final size = file.lengthSync();
      if (size < 8) return false;
      file.setPositionSync(size > 64 ? size - 64 : 0);
      return String.fromCharCodes(
        file.readSync(64),
      ).trimRight().endsWith('%%EOF');
    } finally {
      file.closeSync();
    }
  } on FileSystemException {
    // Driver may still own an exclusive handle or not have created the file.
    return false;
  }
}
