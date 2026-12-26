// ABI 3 version/layout gates, library identity, removed ABI 2 surface and
// real failure modes (missing library, corrupt library, ABI 2 library,
// permission denied). No test here mocks or skips the native library.
import 'dart:ffi';
import 'dart:io';

import 'package:ffi/ffi.dart';
import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:quirewise_pdf/src/ffi_types.dart';
import 'package:test/test.dart';

import 'support.dart';

const List<String> _removedAbi2Symbols = <String>[
  'qwv_open_file',
  'qwv_open_file_with_repair',
  'qwv_page_info',
  'qwv_page_info_ex',
  'qwv_page_text',
  'qwv_page_text_free',
  'qwv_raster_page',
  'qwv_raster_page_for_purpose',
  'qwv_raster_page_ex',
  'qwv_raster_page_report',
  'qwv_raster_page_cancellable',
  'qwv_raster_purpose_mask',
  'qwv_raster_abi_version',
  'qwv_raster_diagnostic_coverage',
  'qwv_free_pixels',
  'qwv_raster_report_free',
  'qwv_cancel_capabilities',
];

void main() {
  final native = testNative();

  group('ABI 3 gate and surface', () {
    test('reports ABI 3, version 0.66.0 and all 86 public symbols', () {
      expect(native.abiVersion, 3);
      expect(native.version, '0.66.0');
      expect(native.boundSymbols, hasLength(86));
      expect(native.boundSymbols.toSet(), hasLength(86));
      expect(native.boundSymbolCount, 86);
      expect(native.hasCapability(CapabilityBits.rasterView), isTrue);
    });

    test('verifies all 23 frozen structure sizes on this platform', () {
      expect(native.structSizes, hasLength(23));
      expect(native.structSizes, equals(qwvAbi3StructSizes));
      expect(native.structSizes['QwvRect'], 32);
      expect(native.structSizes['QwvQuad'], 64);
      expect(native.structSizes['QwvOpenOptions'], 40);
      expect(native.structSizes['QwvFontOptions'], 56);
      expect(native.structSizes['QwvPageInfo'], 120);
      expect(native.structSizes['QwvTextCluster'], 192);
      expect(native.structSizes['QwvImageInfo'], 272);
      expect(native.structSizes['QwvTextMapping'], 136);
      expect(native.structSizes['QwvRasterRequest'], 88);
      expect(native.structSizes['QwvRasterReport'], 96);
      expect(sizeOf<QwvPageInfo>(), 120);
      expect(sizeOf<QwvTextCluster>(), 192);
      expect(sizeOf<QwvRasterRequest>(), 88);
      expect(sizeOf<QwvRasterReport>(), 96);
    });

    test('scalar ABI check and capability bits cover the full surface', () {
      expect(native.abiCheck(3), QwvStatus.ok);
      expect(native.abiCheck(2), QwvStatus.abiMismatch);
      expect(native.abiCheck(0), QwvStatus.abiMismatch);
      expect(
        native.capabilities,
        equals((1 << 14) - 1),
        reason: 'all 14 documented capability bits are set',
      );
      for (var bit = 0; bit < 14; bit++) {
        expect(
          native.hasCapability(1 << bit),
          isTrue,
          reason: 'capability bit $bit',
        );
      }
      expect(native.hasCapability(1 << 14), isFalse);
    });

    test('status names and unknown codes use stable tokens', () {
      const expected = <int, String>{
        0: 'ok',
        -1: 'invalid_argument',
        -2: 'out_of_memory',
        -3: 'io',
        -4: 'format',
        -5: 'unsupported',
        -6: 'decode',
        -8: 'empty',
        -9: 'external_decoder_required',
        -11: 'resource_limit',
        -12: 'cancelled',
        -13: 'security',
        -14: 'internal',
        -15: 'abi_mismatch',
        -16: 'struct_size',
      };
      for (final entry in expected.entries) {
        expect(native.statusName(entry.key), entry.value);
      }
      expect(native.statusName(99), 'unknown');
      expect(native.statusName(-999), 'unknown');
    });

    test('reports the real library path and SHA-256 of the tested binary', () {
      final file = File(native.libraryPath);
      expect(file.existsSync(), isTrue);
      expect(native.libraryPath, libraryPath());
      expect(native.libraryPath, isNot(contains('..')));
      expect(native.librarySha256, hasLength(64));
      expect(
        native.librarySha256,
        sha256Hex(file.readAsBytesSync()),
        reason: 'reported hash must match the bytes on disk',
      );
      expectLibraryIdentity(native);
      final bytes = file.lengthSync();
      expect(bytes, greaterThan(1024 * 1024));
    });

    test('SHA-256 implementation matches NIST vectors', () {
      expect(
        sha256Hex(const <int>[]),
        'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855',
      );
      expect(
        sha256Hex('abc'.codeUnits),
        'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad',
      );
      expect(
        sha256Hex(
          'abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq'.codeUnits,
        ),
        '248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1',
      );
    });

    test(
      'exports the 86 ABI 3 symbols and none of the removed ABI 2 symbols',
      () {
        final dynamicLibrary = DynamicLibrary.open(native.libraryPath);
        for (final name in native.boundSymbols) {
          expect(
            () => dynamicLibrary.lookup<NativeFunction<Void Function()>>(name),
            returnsNormally,
            reason: 'symbol $name must be exported',
          );
        }
        for (final name in _removedAbi2Symbols) {
          expect(
            () => dynamicLibrary.lookup<NativeFunction<Void Function()>>(name),
            throwsArgumentError,
            reason: 'removed ABI 2 symbol $name must not be exported',
          );
        }
      },
    );
  });

  group('real failure modes', () {
    test('missing library fails explicitly with the requested path', () {
      final dir = Directory.systemTemp.createTempSync('qwv-missing-');
      addTearDown(() => dir.deleteSync(recursive: true));
      final missing =
          '${dir.path}${Platform.pathSeparator}quirewise-missing'
          '${Platform.isWindows ? '.dll' : '.so'}';
      expect(
        () => QuirewiseNative.load(libraryPath: missing),
        throwsA(
          isA<QuirewiseLibraryMissingException>().having(
            (error) => error.path,
            'path',
            missing,
          ),
        ),
      );
    });

    test('a non-library file is rejected as a load failure, not a crash', () {
      final dir = Directory.systemTemp.createTempSync('qwv-wrong-');
      addTearDown(() => dir.deleteSync(recursive: true));
      final bogus =
          File(
            '${dir.path}${Platform.pathSeparator}not-a-library'
            '${Platform.isWindows ? '.dll' : '.so'}',
          )..writeAsBytesSync(
            List<int>.generate(2048, (i) => (i * 37 + 11) & 0xff),
          );
      expect(
        () => QuirewiseNative.load(libraryPath: bogus.path),
        throwsA(
          isA<QuirewiseLibraryLoadException>().having(
            (error) => error.path,
            'path',
            bogus.absolute.path,
          ),
        ),
      );
    });

    test('a real ABI 2 library is rejected at the version gate', () {
      final oldPath = abi2LibraryPath();
      expect(File(oldPath).existsSync(), isTrue);
      // Prove the fixture really is an ABI 2 library: its own
      // qwv_abi_version() reports 2 and it still exports a removed symbol.
      final old = DynamicLibrary.open(oldPath);
      final versionFn = old.lookupFunction<Int32 Function(), int Function()>(
        'qwv_abi_version',
      );
      expect(versionFn(), 2, reason: 'old fixture must be a real ABI 2 build');
      expect(
        () => old.lookup<NativeFunction<Void Function()>>('qwv_open_file'),
        returnsNormally,
        reason: 'old fixture must export the removed ABI 2 entry point',
      );
      expect(
        () => QuirewiseNative.load(libraryPath: oldPath),
        throwsA(
          isA<QuirewiseIncompatibleLibraryException>()
              .having((error) => error.reportedAbi, 'reportedAbi', 2)
              .having((error) => error.expectedAbi, 'expectedAbi', 3)
              .having(
                (error) => error.path,
                'path',
                File(oldPath).absolute.path,
              )
              .having(
                (error) => error.message,
                'message',
                allOf(contains('ABI 2'), contains('ABI 3')),
              ),
        ),
      );
    });

    test(
      'permission denied fails as a load failure and succeeds after restore',
      () {
        final dir = Directory.systemTemp.createTempSync('qwv-perm-');
        final fileName = Platform.isWindows ? 'denied.dll' : 'denied.so';
        final denied = File('${dir.path}${Platform.pathSeparator}$fileName');
        File(libraryPath()).copySync(denied.path);
        var restored = false;
        void restore() {
          if (restored) return;
          restored = true;
          if (Platform.isWindows) {
            final user = Platform.environment['USERNAME'];
            if (user != null) {
              Process.runSync('icacls', <String>[
                denied.path,
                '/remove:d',
                user,
              ]);
            }
          } else {
            Process.runSync('chmod', <String>['644', denied.path]);
          }
        }

        addTearDown(() {
          try {
            restore();
          } finally {
            try {
              dir.deleteSync(recursive: true);
            } on FileSystemException {
              // A denied copy on Windows may survive if the ACL was not set.
            }
          }
        });

        if (Platform.isWindows) {
          final user = Platform.environment['USERNAME'];
          expect(
            user,
            isNotNull,
            reason: 'USERNAME must identify the test user',
          );
          final result = Process.runSync('icacls', <String>[
            denied.path,
            '/deny',
            '$user:(RD)',
          ]);
          expect(
            result.exitCode,
            0,
            reason: 'icacls deny failed: ${result.stderr}',
          );
          expect(
            () => QuirewiseNative.load(libraryPath: denied.path),
            throwsA(
              isA<QuirewiseLibraryLoadException>().having(
                (error) => error.cause.toString(),
                'cause',
                contains('errno = 5'),
              ),
            ),
          );
        } else {
          final root =
              Process.runSync('id', <String>['-u']).stdout.toString().trim() ==
              '0';
          if (!root) {
            Process.runSync('chmod', <String>['000', denied.path]);
            expect(
              () => QuirewiseNative.load(libraryPath: denied.path),
              throwsA(
                isA<QuirewiseLibraryLoadException>().having(
                  (error) => error.cause.toString(),
                  'cause',
                  anyOf(contains('errno = 13'), contains('Permission denied')),
                ),
              ),
            );
          } else {
            // root bypasses file permission bits; drop privileges in a child
            // process that loads the same library through the real binding.
            final probe = '${dir.path}${Platform.pathSeparator}load_probe';
            final compile = Process.runSync(
              Platform.resolvedExecutable,
              <String>['compile', 'exe', 'tool/load_probe.dart', '-o', probe],
              workingDirectory: packageDirectory(),
            );
            expect(
              compile.exitCode,
              0,
              reason: 'compiling load_probe failed: ${compile.stderr}',
            );
            Process.runSync('chmod', <String>['755', dir.path, probe]);
            Process.runSync('chmod', <String>['000', denied.path]);
            final setpriv = Process.runSync('which', <String>['setpriv']);
            expect(
              setpriv.exitCode,
              0,
              reason: 'setpriv is needed to test permission denial as root',
            );
            final deniedRun = Process.runSync('/usr/bin/setpriv', <String>[
              '--reuid=65534',
              '--regid=65534',
              '--clear-groups',
              probe,
              denied.path,
            ]);
            expect(deniedRun.exitCode, 3, reason: deniedRun.stdout.toString());
            final deniedOut = deniedRun.stdout.toString();
            expect(deniedOut, contains('LOAD_FAILED'));
            expect(deniedOut, contains('errno = 13'));
            Process.runSync('chmod', <String>['644', denied.path]);
            restored = true;
            final allowedRun = Process.runSync('/usr/bin/setpriv', <String>[
              '--reuid=65534',
              '--regid=65534',
              '--clear-groups',
              probe,
              denied.path,
            ]);
            expect(
              allowedRun.exitCode,
              0,
              reason: allowedRun.stdout.toString(),
            );
            expect(allowedRun.stdout.toString(), contains('LOADED'));
            return;
          }
        }

        restore();
        final loaded = QuirewiseNative.load(libraryPath: denied.path);
        expect(loaded.abiVersion, 3);
        expect(loaded.librarySha256, native.librarySha256);
      },
    );
  });

  group('layout gate rejections through Dart structures', () {
    test('open options reject wrong size, version and reserved', () {
      final pathPtr = fixture('bookmarks.pdf').toNativeUtf8();
      addTearDown(() => calloc.free(pathPtr));
      final out = calloc<Pointer<Void>>();
      addTearDown(() => calloc.free(out));

      Pointer<QwvOpenOptions> options() {
        final pointer = calloc<QwvOpenOptions>();
        native.openOptionsInit(pointer);
        return pointer;
      }

      void expectGate(void Function(QwvOpenOptions ref) mutate, int status) {
        final pointer = options();
        try {
          mutate(pointer.ref);
          out.value = nullptr;
          expect(native.openDocument(pathPtr, pointer, out), status);
          expect(out.value, nullptr);
        } finally {
          calloc.free(pointer);
        }
      }

      expectGate((ref) => ref.structSize -= 8, QwvStatus.structSize);
      expectGate((ref) => ref.abiVersion = 2, QwvStatus.abiMismatch);
      expectGate((ref) => ref.reserved = 1, QwvStatus.invalidArgument);
      expectGate((ref) => ref.flags = 1, QwvStatus.invalidArgument);
      expectGate((ref) => ref.repairLevel = 4, QwvStatus.invalidArgument);

      final pointer = options();
      addTearDown(() => calloc.free(pointer));
      expect(native.openDocument(pathPtr, pointer, out), QwvStatus.ok);
      expect(out.value, isNot(nullptr));
      native.close(out.value);
    });

    test(
      'page geometry, font options and security gates reject bad layouts',
      () {
        final doc = QuirewiseDocument.open(fixture('bookmarks.pdf'));
        addTearDown(doc.close);
        final handle = doc.handle;

        final page = calloc<QwvPageInfo>();
        addTearDown(() => calloc.free(page));
        void resetPage() {
          page.ref
            ..structSize = sizeOf<QwvPageInfo>()
            ..abiVersion = qwvAbiVersion
            ..reserved = 0;
        }

        resetPage();
        page.ref.structSize -= 8;
        expect(native.pageGeometry(handle, 0, page), QwvStatus.structSize);
        resetPage();
        page.ref.abiVersion = 2;
        expect(native.pageGeometry(handle, 0, page), QwvStatus.abiMismatch);
        resetPage();
        page.ref.reserved = 1;
        expect(native.pageGeometry(handle, 0, page), QwvStatus.invalidArgument);
        resetPage();
        expect(native.pageGeometry(handle, 0, page), QwvStatus.ok);
        expect(page.ref.width, 200);
        expect(page.ref.height, 200);

        final fonts = calloc<QwvFontOptions>();
        addTearDown(() => calloc.free(fonts));
        void resetFonts() {
          native.fontOptionsInit(fonts);
        }

        resetFonts();
        fonts.ref.structSize -= 8;
        expect(native.setFontOptions(handle, fonts), QwvStatus.structSize);
        resetFonts();
        fonts.ref.abiVersion = 2;
        expect(native.setFontOptions(handle, fonts), QwvStatus.abiMismatch);
        resetFonts();
        fonts.ref.reserved = 1;
        expect(native.setFontOptions(handle, fonts), QwvStatus.invalidArgument);
        resetFonts();
        fonts.ref.flags = 0x80;
        expect(native.setFontOptions(handle, fonts), QwvStatus.invalidArgument);
        resetFonts();
        fonts.ref.userDirCount = 1;
        fonts.ref.userDirs = nullptr;
        expect(native.setFontOptions(handle, fonts), QwvStatus.invalidArgument);

        final security = calloc<QwvSecurityInfo>();
        addTearDown(() => calloc.free(security));
        security.ref
          ..structSize = sizeOf<QwvSecurityInfo>()
          ..abiVersion = 3
          ..reserved = 0;
        security.ref.structSize -= 8;
        expect(native.securityInfo(handle, security), QwvStatus.structSize);
        security.ref.structSize += 8;
        security.ref.abiVersion = 2;
        expect(native.securityInfo(handle, security), QwvStatus.abiMismatch);
        security.ref.abiVersion = 3;
        security.ref.reserved = 1;
        expect(
          native.securityInfo(handle, security),
          QwvStatus.invalidArgument,
        );
      },
    );

    test(
      'search result, raster request and report gates reject bad layouts',
      () {
        final doc = QuirewiseDocument.open(fixture('bookmarks.pdf'));
        addTearDown(doc.close);
        final handle = doc.handle;

        final result = calloc<QwvTextSearchResult>();
        final query = 'x'.toNativeUtf8();
        addTearDown(() {
          calloc.free(result);
          calloc.free(query);
        });
        void resetResult() {
          result.ref
            ..structSize = sizeOf<QwvTextSearchResult>()
            ..abiVersion = qwvAbiVersion
            ..reserved = 0;
        }

        resetResult();
        result.ref.structSize -= 8;
        expect(
          native.textSearch(nullptr, query, 0, result),
          QwvStatus.structSize,
        );
        resetResult();
        result.ref.abiVersion = 2;
        expect(
          native.textSearch(nullptr, query, 0, result),
          QwvStatus.abiMismatch,
        );
        resetResult();
        expect(
          native.textSearch(nullptr, query, 0, result),
          QwvStatus.invalidArgument,
        );

        final request = calloc<QwvRasterRequest>();
        final report = calloc<QwvRasterReport>();
        addTearDown(() {
          calloc.free(request);
          calloc.free(report);
        });
        void resetRaster() {
          request.ref
            ..structSize = sizeOf<QwvRasterRequest>()
            ..abiVersion = qwvAbiVersion
            ..reserved = 0
            ..reserved2 = 0
            ..purpose = RasterPurpose.view.value
            ..scale = 1.0;
          report.ref
            ..structSize = sizeOf<QwvRasterReport>()
            ..abiVersion = qwvAbiVersion
            ..reserved = 0
            ..reserved2 = 0
            ..reserved3 = 0;
        }

        resetRaster();
        request.ref.structSize -= 8;
        expect(native.raster(handle, 0, request, report), QwvStatus.structSize);
        expect(report.ref.pixels, nullptr, reason: 'report payload untouched');
        resetRaster();
        report.ref.structSize -= 8;
        expect(native.raster(handle, 0, request, report), QwvStatus.structSize);
        native.rasterFree(report);
        resetRaster();
        request.ref.abiVersion = 2;
        expect(
          native.raster(handle, 0, request, report),
          QwvStatus.abiMismatch,
        );
        resetRaster();
        report.ref.abiVersion = 2;
        expect(
          native.raster(handle, 0, request, report),
          QwvStatus.abiMismatch,
        );
        resetRaster();
        request.ref.purpose = 2;
        expect(
          native.raster(handle, 0, request, report),
          QwvStatus.invalidArgument,
        );
        resetRaster();
        request.ref.reserved = 1;
        expect(
          native.raster(handle, 0, request, report),
          QwvStatus.invalidArgument,
        );
        resetRaster();
        request.ref.scale = 0;
        expect(
          native.raster(handle, 0, request, report),
          QwvStatus.invalidArgument,
        );
        resetRaster();
        expect(native.raster(handle, 0, request, report), QwvStatus.ok);
        expect(report.ref.pixels, isNot(nullptr));
        native.rasterFree(report);
      },
    );
  });
}
