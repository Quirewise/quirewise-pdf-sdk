// Real-library Dart consumer for the optional PDF SDK view edit/scan API.
//
// This suite is opt-in because it needs a shared Quirewise::PdfView built with
// QUIREWISE_PDF_SDK_BUILD_EDIT=ON.  Set QUIREWISE_PDF_VIEW_DLL to that DLL/so;
// when the variable is absent the group is skipped explicitly, while a
// present but broken library fails.  The existing ABI 3 suite remains strict
// about QUIREWISE_DLL and is unaffected.
import 'dart:io';
import 'dart:typed_data';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

final String? _viewLibrary = Platform.environment['QUIREWISE_PDF_VIEW_DLL'];

String _fixture(String name) {
  for (final candidate in <String>[
    '../../view/tests/data/edit/$name',
    'view/tests/data/edit/$name',
  ]) {
    final file = File(candidate);
    if (file.existsSync()) return file.absolute.path;
  }
  throw StateError('fixture not found: $name');
}

ViewEditDocument _open(String name, ViewEditNative native) {
  final bytes = File(_fixture(name)).readAsBytesSync();
  return ViewEditDocument.open(bytes, native: native);
}

Matcher _status(int status, String code) => throwsA(
  isA<ViewEditStatusException>()
      .having((ViewEditStatusException error) => error.status, 'status', status)
      .having((ViewEditStatusException error) => error.code, 'code', code),
);

void main() {
  final viewLibrary = _viewLibrary;
  group(
    'optional PDF SDK view edit/scan Dart consumer',
    () {
      late ViewEditNative native;

      setUpAll(() {
        native = ViewEditNative.load();
      });

      test('native structure layouts match the C ABI', () {
        expect(ViewEditNative.nativeStructSizes, <String, int>{
          'error': 976,
          'draw_info': 48,
          'scan_detection': 136,
          'scan_preview': 168,
          'scan_apply': 64,
          'scan_reframe': 248,
          'scan_quad': 272,
        });
      });

      test('expanded scan, page-box reframe and image8 rewrite', () {
        final doc = _open('scan-skew-gray.pdf', native);
        try {
          final cropped = doc.scanPreview(0);
          final expanded = doc.scanPreviewExpanded(0);
          expect(expanded.width, 165);
          expect(expanded.height, 127);
          expect(expanded.pixels.length, 165 * 127);
          expect(expanded.cropX, 0);
          expect(expanded.cropY, 0);
          expect(expanded.rotatedWidth, 165);
          expect(expanded.rotatedHeight, 127);
          expect(expanded.reason, 'scan.preview_expanded_ready');
          expect(expanded.pixels, isNot(equals(cropped.pixels)));
          final baseline = doc.writeBytes();

          final apply = doc.scanApplyExpanded(0);
          expect(apply.width, 165);
          expect(apply.height, 127);
          final applied = doc.writeBytes();
          expect(applied, isNot(equals(baseline)));

          final reframe = doc.scanReframeExpanded(0);
          expect(reframe.reason, 'scan.reframe_ready');
          expect(reframe.mediaExpanded, 1);
          expect(reframe.cropExpanded, 0);
          expect(reframe.cropWritten, 0);
          expect(reframe.placedX0, closeTo(-2.5, 1e-4));
          expect(reframe.placedY0, closeTo(-3.50004, 1e-4));
          expect(reframe.placedX1, closeTo(162.5, 1e-4));
          expect(reframe.placedY1, closeTo(123.49992, 1e-4));
          expect(reframe.mediaBox, <double>[0.0, 0.0, 160.0, 120.0]);
          expect(reframe.newMediaBox[0], closeTo(-2.5, 1e-4));
          expect(reframe.newMediaBox[2], closeTo(162.5, 1e-4));
          final framed = doc.writeBytes();
          expect(
            String.fromCharCodes(framed),
            contains('/MediaBox [-2.5 -3.50004 162.5 123.49992]'),
          );
          final again = doc.scanReframeExpanded(0);
          expect(again.reason, 'scan.reframe_unchanged');
          expect(again.mediaExpanded, 0);
          expect(doc.writeBytes(), equals(framed));
          doc.undo();
          expect(doc.writeBytes(), equals(applied));
          doc.undo();
          expect(doc.writeBytes(), equals(baseline));
          doc.redo();
          doc.redo();
          expect(doc.writeBytes(), equals(framed));
        } finally {
          doc.close();
        }

        final rgbDoc = _open('rgb-and-gray.pdf', native);
        try {
          expect(rgbDoc.drawCount, 2);
          var draw = rgbDoc.drawAt(0);
          if (draw.components != 3) draw = rgbDoc.drawAt(1);
          expect(draw.components, 3);
          expect(draw.editable, 1);
          final w = draw.width;
          final h = draw.height;
          final samples = Uint8List(w * h * 3);
          for (var i = 0; i < samples.length; i++) {
            samples[i] = (i * 7 + 3) & 0xFF;
          }
          final base = rgbDoc.writeBytes();
          rgbDoc.replaceDrawImage8(draw.instanceId, w, h, 3, samples);
          expect(rgbDoc.readPixels(draw.instanceId), equals(samples));
          expect(
            () => rgbDoc.replaceDrawImage8(
              draw.instanceId,
              w,
              h,
              3,
              samples,
              encoding: 1,
            ),
            _status(-5, 'pdf/edit_lossy_not_allowed'),
          );
          expect(rgbDoc.readPixels(draw.instanceId), equals(samples));
          rgbDoc.replaceDrawImage8(
            draw.instanceId,
            w,
            h,
            3,
            samples,
            encoding: 1,
            allowLossy: true,
          );
          final jpegPixels = rgbDoc.readPixels(draw.instanceId);
          expect(jpegPixels.length, samples.length);
          expect(jpegPixels, isNot(equals(samples)));
          final edited = rgbDoc.writeBytes();
          expect(edited, isNot(equals(base)));
          expect(String.fromCharCodes(edited), contains('/DCTDecode'));
          final reopened = ViewEditDocument.open(edited, native: native);
          try {
            expect(reopened.readPixels(draw.instanceId), equals(jpegPixels));
          } finally {
            reopened.close();
          }
          rgbDoc.undo();
          expect(rgbDoc.readPixels(draw.instanceId), equals(samples));
          rgbDoc.undo();
          expect(rgbDoc.writeBytes(), equals(base));
        } finally {
          rgbDoc.close();
        }
      });

      test(
        'scan deskew detect/preview/apply/undo/redo through the real library',
        () {
          final doc = _open('scan-skew-gray.pdf', native);
          try {
            expect(doc.pageCount, 1);
            expect(doc.drawCount, 1);
            final draw = doc.drawAt(0);
            expect(draw.width, 160);
            expect(draw.height, 120);
            expect(draw.components, 1);
            expect(draw.editable, 1);
            expect(draw.bitsPerComponent, 8);
            final found = doc.findDraw(draw.instanceId);
            expect(found.instanceId, draw.instanceId);

            final source = doc.readPixels(draw.instanceId);
            expect(source.length, 160 * 120);
            final baseline = doc.writeBytes();
            expect(baseline, isNotEmpty);

            final detect = doc.scanDetect(0);
            expect(detect.eligible, 1);
            expect(detect.detected, 1);
            expect(detect.detectionState, 2);
            expect(detect.reason, 'scan.detected');
            expect(detect.baselineAngleDegrees, closeTo(2.35, 0.5));
            expect(
              detect.correctionAngleDegrees,
              closeTo(-detect.baselineAngleDegrees, 1e-9),
            );
            expect(detect.confidence, greaterThan(0.0));
            expect(detect.inkPixels, greaterThan(100));
            expect(detect.width, 160);
            expect(detect.height, 120);
            expect(detect.drawInstanceId, draw.instanceId);

            final preview = doc.scanPreview(0);
            expect(preview.pixels.length, 160 * 120);
            expect(preview.width, 160);
            expect(preview.height, 120);
            expect(preview.sourceWidth, 160);
            expect(preview.sourceHeight, 120);
            expect(preview.rotatedWidth, greaterThanOrEqualTo(160));
            expect(preview.rotatedHeight, greaterThanOrEqualTo(120));
            expect(preview.reason, 'scan.preview_ready');
            expect(preview.pixels, isNot(equals(source)));
            expect(doc.writeBytes(), equals(baseline));

            final apply = doc.scanApply(0);
            expect(apply.width, 160);
            expect(apply.height, 120);
            expect(apply.drawInstanceId, draw.instanceId);
            expect(
              apply.correctionAngleDegrees,
              closeTo(detect.correctionAngleDegrees, 1e-9),
            );
            expect(doc.canUndo, isTrue);
            expect(doc.readPixels(draw.instanceId), equals(preview.pixels));
            final edited = doc.writeBytes();
            expect(edited, isNot(equals(baseline)));

            doc.undo();
            expect(doc.canRedo, isTrue);
            expect(doc.writeBytes(), equals(baseline));
            doc.redo();
            expect(doc.readPixels(draw.instanceId), equals(preview.pixels));

            doc.undo();
            doc.rotateDraw(draw.instanceId, 90);
            expect(doc.writeBytes(), isNotEmpty);
            doc.undo();
            doc.rotatePage(0, 90);
            expect(doc.writeBytes(), isNotEmpty);
            doc.undo();
            expect(doc.writeBytes(), equals(baseline));
          } finally {
            doc.close();
          }
        },
      );

      test(
        'RGBA and Gray+alpha pixel replacement with real SMask behavior',
        () {
          final doc = _open('rgb-and-gray.pdf', native);
          try {
            expect(doc.drawCount, 2);
            ViewEditDrawInfo? rgb;
            ViewEditDrawInfo? gray;
            for (var i = 0; i < 2; i++) {
              final item = doc.drawAt(i);
              if (item.components == 3 && item.editable == 1) rgb = item;
              if (item.components == 1 && item.editable == 1) gray = item;
            }
            expect(rgb, isNotNull);
            expect(gray, isNotNull);
            final rgbDraw = rgb!;
            final grayDraw = gray!;

            final rgbPixels = doc.readPixels(rgbDraw.instanceId);
            expect(rgbPixels.length, rgbDraw.width * rgbDraw.height * 3);
            final rgba = Uint8List(rgbDraw.width * rgbDraw.height * 4);
            for (var i = 0; i < rgbDraw.width * rgbDraw.height; i++) {
              rgba[i * 4] = rgbPixels[i * 3];
              rgba[i * 4 + 1] = rgbPixels[i * 3 + 1];
              rgba[i * 4 + 2] = rgbPixels[i * 3 + 2];
              rgba[i * 4 + 3] = 255;
            }
            doc.replaceDrawRgba8(
              rgbDraw.instanceId,
              rgbDraw.width,
              rgbDraw.height,
              rgba,
            );
            expect(doc.readPixels(rgbDraw.instanceId), equals(rgbPixels));
            expect(doc.writeBytes(), isNotEmpty);
            doc.undo();

            final grayPixels = doc.readPixels(grayDraw.instanceId);
            expect(grayPixels.length, grayDraw.width * grayDraw.height);
            final alpha = Uint8List(grayPixels.length);
            for (var i = 0; i < alpha.length; i++) {
              alpha[i] = i % 7 == 0 ? 0 : 128;
            }
            doc.replaceDrawGray8Alpha(
              grayDraw.instanceId,
              grayDraw.width,
              grayDraw.height,
              grayPixels,
              alpha: alpha,
            );
            expect(doc.writeBytes(), isNotEmpty);
            expect(
              () => doc.readPixels(grayDraw.instanceId),
              _status(-5, 'pdf/edit_image_unsupported'),
            );
            doc.undo();
            expect(doc.readPixels(grayDraw.instanceId), equals(grayPixels));
          } finally {
            doc.close();
          }
        },
      );

      test('negative scan and API error paths', () {
        final blank = _open('scan-blank-gray.pdf', native);
        try {
          final detect = blank.scanDetect(0);
          expect(detect.eligible, 1);
          expect(detect.detected, 0);
          expect(detect.reason, isNot('scan.detected'));
          expect(
            () => blank.scanPreview(0),
            _status(-5, 'pdf/scan_not_detected'),
          );
          expect(
            () => blank.scanApply(0),
            _status(-5, 'pdf/scan_not_detected'),
          );
          expect(blank.canUndo, isFalse);
          expect(
            () => blank.drawAt(99),
            throwsA(isA<ViewEditStatusException>()),
          );
        } finally {
          blank.close();
        }

        final rgb = _open('scan-rgb.pdf', native);
        try {
          final detect = rgb.scanDetect(0);
          expect(detect.eligible, 1);
          expect(detect.width, 64);
          expect(detect.height, 64);
          if (detect.detected == 1) {
            final preview = rgb.scanPreview(0);
            expect(preview.pixels.length, 64 * 64 * 3);
            expect(preview.reason, 'scan.preview_ready');
          } else {
            expect(
              () => rgb.scanPreview(0),
              throwsA(isA<ViewEditStatusException>()),
            );
          }
        } finally {
          rgb.close();
        }

        final mixed = _open('rgb-and-gray.pdf', native);
        try {
          final detect = mixed.scanDetect(0);
          expect(detect.eligible, 0);
          expect(detect.reason, 'scan.no_page_covering_image');
          expect(
            () => mixed.scanPreview(0),
            _status(-5, 'pdf/scan_not_eligible'),
          );
          expect(mixed.canUndo, isFalse);
        } finally {
          mixed.close();
        }

        expect(
          () => ViewEditNative.load(libraryPath: '/definitely/not/a/library'),
          throwsA(isA<ViewEditLibraryException>()),
        );
        if (Platform.isWindows) {
          final systemDll =
              '${Platform.environment['SystemRoot']}\\System32\\version.dll';
          if (File(systemDll).existsSync()) {
            expect(
              () => ViewEditNative.load(libraryPath: systemDll),
              throwsA(isA<ViewEditSymbolMissingException>()),
            );
          }
        }
      });

      test('capture correction: quad, perspective, dewarp and crop', () {
        for (final entry in <MapEntry<String, int>>[
          const MapEntry<String, int>('scan-quad-gray.pdf', 1),
          const MapEntry<String, int>('scan-quad-rgb.pdf', 3),
        ]) {
          final components = entry.value;
          final doc = _open(entry.key, native);
          try {
            final quad = doc.scanDetectQuad(0);
            expect(quad.eligible, 1);
            expect(quad.detected, 1);
            expect(quad.detectionState, 2);
            expect(quad.reason, 'scan.quad_detected');
            expect(quad.sourceWidth, 260);
            expect(quad.sourceHeight, 220);
            expect(quad.rectWidth, inInclusiveRange(140, 180));
            expect(quad.rectHeight, inInclusiveRange(100, 140));
            expect(quad.confidence, greaterThan(0.5));
            expect(quad.areaFraction, inExclusiveRange(0.2, 0.5));
            expect(quad.corners, hasLength(8));
            expect(quad.homography, hasLength(9));
            expect(quad.homography[8], closeTo(1.0, 1e-9));
            final draw = doc.drawAt(0);
            expect(draw.instanceId, quad.drawInstanceId);
            final baseline = doc.writeBytes();

            final perspective = doc.scanPreviewPerspective(0);
            expect(perspective.width, quad.rectWidth);
            expect(perspective.height, quad.rectHeight);
            expect(
              perspective.pixels.length,
              quad.rectWidth * quad.rectHeight * components,
            );
            expect(perspective.detectionState, 2);
            expect(perspective.reason, 'scan.preview_perspective_ready');
            expect(doc.writeBytes(), equals(baseline));
            final applied = doc.scanApplyPerspective(0);
            expect(applied.width, quad.rectWidth);
            expect(applied.height, quad.rectHeight);
            expect(applied.detectionState, 2);
            expect(applied.drawInstanceId, quad.drawInstanceId);
            expect(doc.drawAt(0).width, quad.rectWidth);
            expect(
              doc.readPixels(quad.drawInstanceId),
              equals(perspective.pixels),
            );
            expect(doc.writeBytes(), isNot(equals(baseline)));
            doc.undo();
            expect(doc.writeBytes(), equals(baseline));

            final dewarp = doc.scanPreviewDewarp(0);
            expect(dewarp.width, 260);
            expect(dewarp.height, 220);
            expect(dewarp.pixels.length, 260 * 220 * components);
            expect(dewarp.reason, 'scan.preview_dewarp_ready');
            final dewarped = doc.scanApplyDewarp(0);
            expect(dewarped.width, 260);
            expect(dewarped.height, 220);
            expect(doc.drawAt(0).width, 260);
            expect(doc.readPixels(quad.drawInstanceId), equals(dewarp.pixels));
            doc.undo();
            expect(doc.writeBytes(), equals(baseline));

            final crop = doc.scanPreviewCrop(0, 10, 20, 64, 48);
            expect(crop.width, 64);
            expect(crop.height, 48);
            expect(crop.cropX, 10);
            expect(crop.cropY, 20);
            expect(crop.pixels.length, 64 * 48 * components);
            expect(crop.reason, 'scan.preview_crop_ready');
            expect(
              () => doc.scanPreviewCrop(0, 200, 20, 64, 48),
              _status(-1, 'pdf/scan_crop_out_of_range'),
            );
            expect(
              () => doc.scanPreviewCrop(0, 0, 0, 0, 10),
              _status(-1, 'pdf/edit_invalid_argument'),
            );
            final cropped = doc.scanApplyCrop(0, 10, 20, 64, 48);
            expect(cropped.width, 64);
            expect(cropped.height, 48);
            expect(doc.drawAt(0).width, 64);
            expect(doc.readPixels(quad.drawInstanceId), equals(crop.pixels));
            doc.undo();
            expect(doc.writeBytes(), equals(baseline));
          } finally {
            doc.close();
          }
        }

        final wave = _open('scan-dewarp-gray.pdf', native);
        try {
          final detect = wave.scanDetectQuad(0);
          expect(detect.eligible, 1);
          expect(detect.detected, 0);
          expect(detect.detectionState, 1);
          expect(detect.reason, 'scan.quad_low_confidence');
          expect(
            () => wave.scanPreviewPerspective(0),
            _status(-5, 'pdf/scan_quad_low_confidence'),
          );
          expect(
            () => wave.scanPreviewDewarp(0),
            _status(-5, 'pdf/scan_dewarp_not_detected'),
          );
          expect(
            () => wave.scanApplyDewarp(0),
            _status(-5, 'pdf/scan_dewarp_not_detected'),
          );
          expect(wave.canUndo, isFalse);
        } finally {
          wave.close();
        }

        final multi = _open('rgb-and-gray.pdf', native);
        try {
          final detect = multi.scanDetectQuad(0);
          expect(detect.eligible, 0);
          expect(detect.detected, 0);
          expect(
            () => multi.scanPreviewPerspective(0),
            _status(-5, 'pdf/scan_not_eligible'),
          );
          expect(
            () => multi.scanPreviewDewarp(0),
            _status(-5, 'pdf/scan_not_eligible'),
          );
          expect(
            () => multi.scanPreviewCrop(0, 0, 0, 8, 8),
            _status(-5, 'pdf/scan_not_eligible'),
          );
          expect(
            () => multi.scanApplyCrop(0, 0, 0, 8, 8),
            _status(-5, 'pdf/scan_not_eligible'),
          );
          expect(multi.canUndo, isFalse);
        } finally {
          multi.close();
        }
      });
    },
    skip: viewLibrary == null || viewLibrary.isEmpty
        ? 'QUIREWISE_PDF_VIEW_DLL is not set (optional view edit Dart suite)'
        : false,
  );
}
