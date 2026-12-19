// Unified raster entry, pixel checks, region/budget/truncation, print
// permission enforcement, cooperative cancellation and operation lifecycle.
// Real ABI 3 library only.
import 'dart:ffi';
import 'dart:isolate';

import 'package:ffi/ffi.dart';
import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:quirewise_pdf/src/ffi_types.dart';
import 'package:test/test.dart';

import 'support.dart';

QuirewiseDocument _open(String name, {String? password}) =>
    QuirewiseDocument.open(
      fixture(name),
      password: password,
      native: testNative(),
    );

/// Cancels [operationId] from a background isolate that loads its own binding.
///
/// Kept as a top-level function so the isolate closure captures only the
/// library path and id, never the document or a native library object.
Future<int> _cancelInBackground(String path, int operationId) {
  return Isolate.run(() async {
    await Future<void>.delayed(const Duration(milliseconds: 80));
    final library = QuirewiseNative.load(libraryPath: path);
    return RasterOperation.cancelById(library, operationId);
  });
}

void main() {
  group('raster modes, regions, budgets and invalid requests', () {
    test('default raster, explicit VIEW and PRINT agree pixel for pixel', () {
      final doc = _open('text/helvetica-16.pdf');
      addTearDown(doc.close);

      final full = doc.raster(0);
      expect(full.width, 300);
      expect(full.height, 120);
      expect(full.bytes, 144000);
      expect(full.bytes, 300 * 120 * 4);
      expect(full.pixels, hasLength(144000));
      expect(full.purpose, RasterPurpose.view);
      expect(full.truncated, isFalse);
      expect(full.opsApplied, greaterThan(0));
      expect(full.coverage, isNot(0));
      expect(full.nonWhitePixelCount(), greaterThan(100));

      final explicit = doc.raster(
        0,
        request: const RasterRequest(purpose: RasterPurpose.view, scale: 1.0),
      );
      expect(explicit.width, full.width);
      expect(explicit.height, full.height);
      expect(explicit.bytes, full.bytes);
      expect(explicit.pixels, orderedEquals(full.pixels));
      expect(explicit.purpose, RasterPurpose.view);

      final print = doc.raster(
        0,
        request: const RasterRequest(purpose: RasterPurpose.print, scale: 1.0),
      );
      expect(print.purpose, RasterPurpose.print);
      expect(print.bytes, full.bytes);
      expect(print.pixels, orderedEquals(full.pixels));
    });

    test('display-space region matches the same crop of the full page', () {
      final doc = _open('text/helvetica-16.pdf');
      addTearDown(doc.close);
      final full = doc.raster(0);
      final region = doc.raster(
        0,
        request: const RasterRequest(
          scale: 1.0,
          region: PdfRect(20, 20, 120, 70),
        ),
      );
      expect(region.width, 100);
      expect(region.height, 50);
      expect(region.bytes, 100 * 50 * 4);
      for (var row = 0; row < 50; row++) {
        final actual = region.pixels.sublist(
          row * 100 * 4,
          (row + 1) * 100 * 4,
        );
        final expectedStart = ((row + 20) * 300 + 20) * 4;
        final expected = full.pixels.sublist(
          expectedStart,
          expectedStart + 100 * 4,
        );
        expect(actual, orderedEquals(expected), reason: 'region row $row');
      }
    });

    test('hard budget failure allocates no pixels; truncation is opt-in', () {
      final doc = _open('text/helvetica-16.pdf');
      addTearDown(doc.close);
      expect(
        () => doc.raster(
          0,
          request: const RasterRequest(scale: 2.0, maxPixels: 10000),
        ),
        throwsStatus(QwvStatus.resourceLimit),
      );

      final truncated = doc.raster(
        0,
        request: const RasterRequest(
          scale: 2.0,
          maxPixels: 10000,
          allowTruncated: true,
        ),
      );
      expect(truncated.truncated, isTrue);
      expect(truncated.pixels, isNotEmpty);
      expect(truncated.width * truncated.height, lessThanOrEqualTo(10000));
      expect(truncated.bytes, truncated.width * truncated.height * 4);
      expect(truncated.pixels, hasLength(truncated.bytes));
    });

    test('empty or invalid regions, scale and page indexes are rejected', () {
      final doc = _open('text/helvetica-16.pdf');
      addTearDown(doc.close);
      expect(
        () => doc.raster(
          0,
          request: const RasterRequest(region: PdfRect(10, 10, 10, 60)),
        ),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => doc.raster(
          0,
          request: const RasterRequest(region: PdfRect(10, 10, 50, 10)),
        ),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => doc.raster(0, request: const RasterRequest(scale: 0)),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(
        () => doc.raster(0, request: const RasterRequest(scale: -1)),
        throwsStatus(QwvStatus.invalidArgument),
      );
      expect(() => doc.raster(99), throwsStatus(QwvStatus.invalidArgument));
      expect(
        () => doc.raster(0, request: const RasterRequest(maxPixels: 1)),
        anyOf(
          throwsStatus(QwvStatus.resourceLimit),
          throwsStatus(QwvStatus.invalidArgument),
        ),
      );
    });

    test(
      'raw raster request rejects an ABI 2 purpose, unknown flags and bad gate',
      () {
        final doc = _open('text/helvetica-16.pdf');
        addTearDown(doc.close);
        final native = testNative();
        final request = calloc<QwvRasterRequest>();
        final report = calloc<QwvRasterReport>();
        addTearDown(() {
          calloc.free(request);
          calloc.free(report);
        });
        void reset() {
          request.ref
            ..structSize = sizeOf<QwvRasterRequest>()
            ..abiVersion = 3
            ..reserved = 0
            ..reserved2 = 0
            ..purpose = RasterPurpose.view.value
            ..flags = 0
            ..scale = 1.0
            ..maxPixels = 0
            ..hasRegion = 0
            ..operationId = 0;
          report.ref
            ..structSize = sizeOf<QwvRasterReport>()
            ..abiVersion = 3
            ..reserved = 0
            ..reserved2 = 0
            ..reserved3 = 0
            ..pixels = nullptr;
        }

        reset();
        request.ref.purpose = 2;
        expect(
          native.raster(doc.handle, 0, request, report),
          QwvStatus.invalidArgument,
        );
        expect(report.ref.pixels, nullptr);
        reset();
        request.ref.flags = 0x80;
        expect(
          native.raster(doc.handle, 0, request, report),
          QwvStatus.invalidArgument,
        );
        reset();
        request.ref.hasRegion = 1;
        request.ref.regionWidth = 0;
        expect(
          native.raster(doc.handle, 0, request, report),
          QwvStatus.invalidArgument,
        );
        reset();
        expect(native.raster(doc.handle, 0, request, report), QwvStatus.ok);
        expect(report.ref.pixels, isNot(nullptr));
        native.rasterFree(report);
        native.rasterFree(nullptr);
      },
    );

    test(
      'invisible text paints no ink; mixed invisible page paints only visible glyphs',
      () {
        final hidden = _open('raster/type3-invisible.pdf');
        addTearDown(hidden.close);
        final hiddenRaster = hidden.raster(0);
        expect(hiddenRaster.width, greaterThan(0));
        expect(hiddenRaster.height, greaterThan(0));
        expect(hiddenRaster.nonWhitePixelCount(), 0);

        final mixed = _open('raster/invisible.pdf');
        addTearDown(mixed.close);
        final mixedRaster = mixed.raster(0);
        expect(mixedRaster.nonWhitePixelCount(), 29);
      },
    );

    test('pixel accessors validate coordinates and report alpha', () {
      final doc = _open('text/helvetica-16.pdf');
      addTearDown(doc.close);
      final image = doc.raster(0);
      final (r, g, b, a) = image.pixelAt(0, 0);
      expect(r, inInclusiveRange(0, 255));
      expect(g, inInclusiveRange(0, 255));
      expect(b, inInclusiveRange(0, 255));
      expect(a, inInclusiveRange(0, 255));
      expect(image.pixelAt(0, 0), (255, 255, 255, 255));
      expect(() => image.pixelAt(-1, 0), throwsRangeError);
      expect(() => image.pixelAt(image.width, 0), throwsRangeError);
      expect(() => image.pixelAt(0, image.height), throwsRangeError);
    });
  });

  group('print permission and raster failure modes', () {
    test(
      'VIEW stays available on a user-unlocked denied document; PRINT fails closed',
      () {
        final doc = _open('permissions-print-denied.pdf', password: 'user');
        addTearDown(doc.close);
        expect(doc.securityInfo.printPermission, PrintPermission.denied);
        final view = doc.raster(0);
        expect(view.pixels, isNotEmpty);
        expect(view.purpose, RasterPurpose.view);

        expect(
          () => doc.raster(
            0,
            request: const RasterRequest(purpose: RasterPurpose.print),
          ),
          throwsStatus(QwvStatus.security),
        );
      },
    );

    test('owner, allowed and reduced-quality sessions can PRINT', () {
      final owner = _open('permissions-print-denied.pdf', password: 'owner');
      addTearDown(owner.close);
      expect(owner.securityInfo.printPermission, PrintPermission.allowed);
      final ownerPrint = owner.raster(
        0,
        request: const RasterRequest(purpose: RasterPurpose.print),
      );
      expect(ownerPrint.purpose, RasterPurpose.print);
      expect(ownerPrint.pixels, isNotEmpty);

      final allowed = _open('permissions-print-allowed.pdf', password: 'user');
      addTearDown(allowed.close);
      expect(allowed.securityInfo.printPermission, PrintPermission.allowed);
      expect(
        allowed
            .raster(
              0,
              request: const RasterRequest(purpose: RasterPurpose.print),
            )
            .purpose,
        RasterPurpose.print,
      );

      final reduced = _open('permissions-print-reduced.pdf', password: 'user');
      addTearDown(reduced.close);
      expect(
        reduced.securityInfo.printPermission,
        PrintPermission.reducedQuality,
      );
      expect(
        reduced
            .raster(
              0,
              request: const RasterRequest(purpose: RasterPurpose.print),
            )
            .purpose,
        RasterPurpose.print,
      );
    });

    test(
      '/PrintScaling /None does not grant PRINT; empty user password allows it',
      () {
        final scaling = _open(
          'permissions-print-denied-scaling-none.pdf',
          password: 'user',
        );
        addTearDown(scaling.close);
        expect(scaling.viewPreferences.printScalingNone, isTrue);
        expect(scaling.securityInfo.printPermission, PrintPermission.denied);
        expect(
          () => scaling.raster(
            0,
            request: const RasterRequest(purpose: RasterPurpose.print),
          ),
          throwsStatus(QwvStatus.security),
        );

        final emptyUser = _open('permissions-empty-user.pdf');
        addTearDown(emptyUser.close);
        expect(emptyUser.securityInfo.printPermission, PrintPermission.allowed);
        expect(emptyUser.securityInfo.session, DocumentSession.user);
        expect(
          emptyUser
              .raster(
                0,
                request: const RasterRequest(purpose: RasterPurpose.print),
              )
              .purpose,
          RasterPurpose.print,
        );
      },
    );

    test(
      'REDUCED_QUALITY PRINT is capped at 150 dpi; VIEW and owner are not',
      () {
        final reduced = _open(
          'permissions-print-reduced.pdf',
          password: 'user',
        );
        addTearDown(reduced.close);
        expect(
          reduced.securityInfo.printPermission,
          PrintPermission.reducedQuality,
        );

        // The policy constants and the exact 150 dpi boundary are usable: a
        // caller can print at scale 150/72 without losing the float edge.
        expect(PrintPolicy.reducedQualityMaxDpi, 150.0);
        expect(PrintPolicy.pointsPerInch, 72.0);
        expect(
          PrintPolicy.reducedQualityMaxScale * PrintPolicy.pointsPerInch,
          closeTo(150.0, 1e-9),
        );
        final atLimit = reduced.raster(
          0,
          request: RasterRequest(
            purpose: RasterPurpose.print,
            scale: PrintPolicy.reducedQualityMaxScale,
          ),
        );
        expect(atLimit.purpose, RasterPurpose.print);
        expect(atLimit.pixels, isNotEmpty);
        final belowLimit = reduced.raster(
          0,
          request: const RasterRequest(
            purpose: RasterPurpose.print,
            scale: 2.0,
          ),
        );
        expect(belowLimit.purpose, RasterPurpose.print);

        // Above 150 dpi is refused before the native call with a typed,
        // actionable error, including through the low-level capture entry.
        for (final scale in <double>[2.09, 4.0, 150.1 / 72.0]) {
          expect(
            () => reduced.raster(
              0,
              request: RasterRequest(
                purpose: RasterPurpose.print,
                scale: scale,
              ),
            ),
            throwsA(
              isA<QuirewiseReducedQualityPrintException>()
                  .having(
                    (QuirewiseReducedQualityPrintException error) =>
                        error.scale,
                    'scale',
                    scale,
                  )
                  .having(
                    (QuirewiseReducedQualityPrintException error) =>
                        error.requestedDpi,
                    'requestedDpi',
                    closeTo(scale * 72.0, 1e-9),
                  )
                  .having(
                    (QuirewiseReducedQualityPrintException error) =>
                        error.maxDpi,
                    'maxDpi',
                    150.0,
                  )
                  .having(
                    (QuirewiseReducedQualityPrintException error) =>
                        error.message,
                    'message',
                    allOf(contains('150 dpi'), contains('VIEW')),
                  ),
            ),
          );
        }
        expect(
          () => RasterImage.capture(
            testNative(),
            reduced.handle,
            0,
            const RasterRequest(purpose: RasterPurpose.print, scale: 4.0),
          ),
          throwsA(isA<QuirewiseReducedQualityPrintException>()),
        );

        // VIEW at the same scale is unaffected and the handle stays usable.
        final highView = reduced.raster(
          0,
          request: const RasterRequest(purpose: RasterPurpose.view, scale: 4.0),
        );
        expect(highView.purpose, RasterPurpose.view);
        expect(highView.pixels, isNotEmpty);
        final snapshot = reduced.textSnapshot(0);
        addTearDown(snapshot.close);

        // A denied session still fails closed with the native security status;
        // an owner session is allowed beyond the reduced-quality ceiling.
        final denied = _open('permissions-print-denied.pdf', password: 'user');
        addTearDown(denied.close);
        expect(denied.securityInfo.printPermission, PrintPermission.denied);
        expect(
          () => denied.raster(
            0,
            request: const RasterRequest(
              purpose: RasterPurpose.print,
              scale: 4.0,
            ),
          ),
          throwsStatus(QwvStatus.security),
        );
        final owner = _open('permissions-print-reduced.pdf', password: 'owner');
        addTearDown(owner.close);
        expect(owner.securityInfo.printPermission, PrintPermission.allowed);
        expect(
          owner
              .raster(
                0,
                request: const RasterRequest(
                  purpose: RasterPurpose.print,
                  scale: 4.0,
                ),
              )
              .purpose,
          RasterPurpose.print,
        );
      },
    );

    test(
      'locked handles deny raster until unlocked; wrong passwords do not grant access',
      () {
        final doc = _open('permissions-print-denied.pdf');
        addTearDown(doc.close);
        expect(doc.lockState, DocumentLockState.locked);
        expect(() => doc.raster(0), throwsStatus(QwvStatus.security));
        expect(
          () => doc.raster(
            0,
            request: const RasterRequest(purpose: RasterPurpose.print),
          ),
          throwsStatus(QwvStatus.security),
        );
        expect(() => doc.unlock('wrong'), throwsStatus(QwvStatus.security));
        expect(doc.lockState, DocumentLockState.wrongPassword);
        expect(() => doc.raster(0), throwsStatus(QwvStatus.security));
        doc.unlock('user');
        expect(doc.raster(0).pixels, isNotEmpty);
        expect(
          () => doc.raster(
            0,
            request: const RasterRequest(purpose: RasterPurpose.print),
          ),
          throwsStatus(QwvStatus.security),
        );
      },
    );

    test('encrypted RC4 document renders only after unlock', () {
      final doc = _open('encrypted-rc4.pdf');
      addTearDown(doc.close);
      expect(doc.lockState, DocumentLockState.locked);
      expect(() => doc.raster(0), throwsStatus(QwvStatus.security));
      doc.unlock('secret');
      final image = doc.raster(0);
      expect(image.width, 595);
      expect(image.height, 842);
      expect(image.pixels, isNotEmpty);
    });
  });

  group('cooperative cancellation and operation lifecycle', () {
    test('pre-cancel, idempotent cancel, state query and release', () {
      final doc = _open('text/helvetica-16.pdf');
      addTearDown(doc.close);
      final native = testNative();
      final op = RasterOperation.begin(native);
      expect(op.id, isNot(0));
      expect(op.isReleased, isFalse);
      expect(op.cancel(), CancelResult.accepted);
      expect(op.cancel(), CancelResult.alreadyRequested);
      final state = op.state();
      expect(state, isNotNull);
      expect(state!.state, OperationState.cancelled);

      expect(
        () => doc.raster(0, request: RasterRequest(operationId: op.id)),
        throwsStatus(QwvStatus.cancelled),
      );
      expect(op.release(), ReleaseResult.done);
      expect(op.isReleased, isTrue);
      expect(op.state(), isNull);
      expect(op.release(), ReleaseResult.unknown);
      expect(
        RasterOperation.cancelById(native, op.id),
        CancelResult.unknownOperation,
      );
      expect(
        RasterOperation.cancelById(native, 999999999),
        CancelResult.unknownOperation,
      );
      expect(RasterOperation.stateById(native, 999999999), isNull);
      expect(
        RasterOperation.releaseById(native, 999999999),
        ReleaseResult.unknown,
      );

      // The handle stays usable after a cancelled call.
      final snapshot = doc.textSnapshot(0);
      addTearDown(snapshot.close);
      expect(snapshot.sourceText, isNotEmpty);
      final image = doc.raster(0);
      expect(image.pixels, isNotEmpty);
    });

    test('completed operation state and late cancel', () {
      final doc = _open('text/helvetica-16.pdf');
      addTearDown(doc.close);
      final op = RasterOperation.begin(testNative());
      addTearDown(() => op.release());
      final image = doc.raster(0, request: RasterRequest(operationId: op.id));
      expect(image.pixels, isNotEmpty);
      final state = op.state();
      expect(state, isNotNull);
      expect(state!.state, OperationState.completed);
      expect(state.status, QwvStatus.ok);
      expect(op.cancel(), CancelResult.tooLate);
      expect(op.release(), ReleaseResult.done);
    });

    test('pre-cancel outranks an otherwise-denied PRINT permission', () {
      final doc = _open('permissions-print-denied.pdf', password: 'user');
      addTearDown(doc.close);
      final op = RasterOperation.begin(testNative());
      addTearDown(() => op.release());
      expect(op.cancel(), CancelResult.accepted);
      expect(
        () => doc.raster(
          0,
          request: RasterRequest(
            purpose: RasterPurpose.print,
            operationId: op.id,
          ),
        ),
        throwsStatus(QwvStatus.cancelled),
      );
      final state = op.state();
      expect(state!.state, OperationState.cancelled);
      expect(op.release(), ReleaseResult.done);
    });

    test('a running render can be cancelled from another isolate', () async {
      final doc = _open('reading/two-column.pdf');
      addTearDown(doc.close);
      final op = RasterOperation.begin(testNative());
      addTearDown(() => op.release());
      final operationId = op.id;
      final path = libraryPath();
      final cancelFuture = _cancelInBackground(path, operationId);

      RasterImage? image;
      QuirewiseStatusException? error;
      try {
        image = doc.raster(
          0,
          request: RasterRequest(
            scale: 5.0,
            maxPixels: 30000000,
            operationId: operationId,
          ),
        );
      } on QuirewiseStatusException catch (caught) {
        error = caught;
      }
      final cancelResult = await cancelFuture;
      final state = op.state();
      expect(state, isNotNull);
      expect(
        cancelResult,
        anyOf(
          CancelResult.accepted,
          CancelResult.alreadyRequested,
          CancelResult.tooLate,
        ),
      );
      if (error != null) {
        expect(error.status, QwvStatus.cancelled);
        expect(image, isNull);
        expect(state!.state, OperationState.cancelled);
        expect(state.status, QwvStatus.cancelled);
      } else {
        expect(image, isNotNull);
        expect(image!.pixels, isNotEmpty);
        expect(state!.state, OperationState.completed);
        expect(state.status, QwvStatus.ok);
      }
      // Cancellation never invalidates the handle.
      final snapshot = doc.textSnapshot(0);
      addTearDown(snapshot.close);
      expect(snapshot.sourceText, isNotEmpty);
    });
  });
}
