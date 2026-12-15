// Migration example for quirewise_pdf 0.63.0 -> 0.64.0.
//
// Run from bindings/dart against a built native library:
//
//   dart run example/migration_064.dart <pdf>... [--password PW]
//       [--page N] [--allow-reduced]
//
// The script is also a smoke check of the 0.64.0 surface: it exits non-zero
// when a documented migration invariant is violated. Against a legacy native
// library it exercises the documented fallback (unknown/unsupported, never
// false/allowed); against a 0.64.0 library it exercises the new queries.
//
// See ../MIGRATION-0.64.md for the full before/after guide.

import 'dart:io';
import 'dart:math' as math;

import 'package:quirewise_pdf/quirewise_pdf.dart';

final List<String> _failures = <String>[];
int _checks = 0;

void _check(bool condition, String label) {
  _checks += 1;
  if (condition) {
    stdout.writeln('  PASS  $label');
  } else {
    _failures.add(label);
    stdout.writeln('  FAIL  $label');
  }
}

/// A custom [DocumentSource] written against the 0.64.0 interface.
///
/// Existing implementations must add [viewerPreferences] and [pageLabels] and
/// update the optional parameters of [pageInfo] and [rasterize]. Delegating to
/// [QuirewiseDocumentSource] keeps this wrapper small; a real consumer may
/// implement caching, logging or a different native library. The compiler
/// checks these signatures, so this class doubles as a migration example.
class MigrationDocumentSource implements DocumentSource {
  MigrationDocumentSource() : _delegate = QuirewiseDocumentSource();

  final QuirewiseDocumentSource _delegate;

  @override
  Future<DocumentInfo> open(String path, {String? password}) =>
      _delegate.open(path, password: password);

  @override
  Future<PageInfo> pageInfo(int page, {bool detectContent = false}) =>
      _delegate.pageInfo(page, detectContent: detectContent);

  @override
  Future<ViewerPreferences?> viewerPreferences() =>
      _delegate.viewerPreferences();

  @override
  Future<PageLabels?> pageLabels() => _delegate.pageLabels();

  @override
  Future<Raster> rasterize(
    RasterRequest request, {
    RasterOperation? operation,
  }) => _delegate.rasterize(request, operation: operation);

  @override
  Future<List<OutlineEntry>> outline() => _delegate.outline();

  @override
  Future<PageText> pageText(int page) => _delegate.pageText(page);

  @override
  Future<void> close() => _delegate.close();

  @override
  bool get isOpen => _delegate.isOpen;
}

String _triState(bool? value) => value == null ? 'unknown' : '$value';

Future<({Raster? raster, EngineErrorCode? error})> _attemptRaster(
  DocumentSource source,
  RasterRequest request, {
  RasterOperation? operation,
}) async {
  try {
    final raster = await source.rasterize(request, operation: operation);
    return (raster: raster, error: null);
  } on EngineException catch (error) {
    return (raster: null, error: error.code);
  }
}

Future<void> _expectError(
  Future<Object?> Function() action,
  EngineErrorCode expected,
  String label,
) async {
  try {
    await action();
    _check(false, '$label (expected ${expected.name}, got success)');
  } on EngineException catch (error) {
    _check(error.code == expected, '$label (${error.code.name})');
  }
}

/// D2/D5: the `encrypted` constructor parameter was replaced by `security:`.
void _checkDocumentInfoMigration() {
  stdout.writeln('\n== DocumentInfo construction (D2 / D5) ==');
  const encrypted = DocumentInfo(
    path: 'memory',
    pageCount: 1,
    security: DocumentSecurity(encryption: DocumentEncryption.encrypted),
  );
  const unknown = DocumentInfo(path: 'memory', pageCount: 1);
  const plain = DocumentInfo(
    path: 'memory',
    pageCount: 1,
    security: DocumentSecurity(encryption: DocumentEncryption.none),
  );
  _check(
    encrypted.encrypted == true,
    'D2: security: encrypted -> encrypted == true',
  );
  _check(
    unknown.encrypted == null,
    'D2: default security: leaves encrypted unknown (null), not false',
  );
  _check(plain.encrypted == false, 'D2: security: none -> encrypted == false');
  _check(
    encrypted.security.encryption == DocumentEncryption.encrypted,
    'D2: read security.encryption directly',
  );
}

void _usage() {
  stderr.writeln(
    'usage: dart run example/migration_064.dart <pdf>... '
    '[--password PW] [--page N] [--allow-reduced]',
  );
}

Future<void> main(List<String> args) async {
  var allowReduced = false;
  var pageIndex = 0;
  String? password;
  final paths = <String>[];

  for (var i = 0; i < args.length; i++) {
    final arg = args[i];
    if (arg == '--allow-reduced') {
      allowReduced = true;
    } else if (arg == '--password') {
      if (i + 1 >= args.length) {
        stderr.writeln('--password needs a value');
        exitCode = 64;
        return;
      }
      password = args[++i];
    } else if (arg == '--page') {
      if (i + 1 >= args.length) {
        stderr.writeln('--page needs a value');
        exitCode = 64;
        return;
      }
      final parsed = int.tryParse(args[++i]);
      if (parsed == null || parsed < 0) {
        stderr.writeln('--page must be a non-negative integer');
        exitCode = 64;
        return;
      }
      pageIndex = parsed;
    } else if (arg == '--help' || arg == '-h') {
      _usage();
      return;
    } else if (arg.startsWith('--')) {
      stderr.writeln('unknown option: $arg');
      _usage();
      exitCode = 64;
      return;
    } else {
      paths.add(arg);
    }
  }
  if (paths.isEmpty) {
    final env = Platform.environment['QUIREWISE_TEST_PDF'];
    if (env != null && env.isNotEmpty) paths.add(env);
  }
  if (paths.isEmpty) {
    _usage();
    exitCode = 64;
    return;
  }

  final bindings = QuirewiseBindings.tryLoad();
  if (bindings == null) {
    stderr.writeln(
      'cannot load the quirewise native library; set QUIREWISE_DLL to its path',
    );
    exitCode = 2;
    return;
  }

  final capabilities = <String, bool>{
    'security': bindings.supportsSecurityInfo,
    'metadata': bindings.supportsMetadata,
    'pageInfoEx': bindings.supportsPageInfoEx,
    'viewerPreferences': bindings.supportsViewerPreferences,
    'pageLabels': bindings.supportsPageLabels,
    'contentFlags': bindings.supportsPageContentFlags,
    'rasterReport': bindings.supportsRasterReport,
    'rasterRegionEx': bindings.supportsRasterRegion,
    'cancel': bindings.supportsCancel,
  };
  stdout
    ..writeln('== Native library ==')
    ..writeln(
      'abiVersion=${bindings.abiVersion()} '
      'rasterAbiVersion=${bindings.rasterAbiVersion}',
    )
    ..writeln(
      'present: ${capabilities.entries.where((e) => e.value).map((e) => e.key).join(', ')}',
    )
    ..writeln(
      'absent:  ${capabilities.entries.where((e) => !e.value).map((e) => e.key).join(', ')}',
    );
  _check(
    bindings.abiVersion() == 2,
    'qwv ABI stays 2 for both new and legacy libraries',
  );
  if (bindings.supportsRasterRegion) {
    _check(
      (bindings.rasterAbiVersion ?? 0) >= 3,
      'unified entry reports raster ABI >= 3',
    );
  }

  _checkDocumentInfoMigration();

  for (final path in paths) {
    stdout.writeln('\n=== $path ===');
    final source = MigrationDocumentSource();
    try {
      await _inspectDocument(
        source,
        path,
        password: password,
        pageIndex: pageIndex,
        allowReduced: allowReduced,
        bindings: bindings,
      );
    } finally {
      await source.close();
    }
  }

  stdout.writeln('\nchecks: $_checks, failures: ${_failures.length}');
  if (_failures.isNotEmpty) {
    for (final failure in _failures) {
      stderr.writeln('FAILED: $failure');
    }
    exitCode = 1;
  }
}

Future<void> _inspectDocument(
  DocumentSource source,
  String path, {
  required String? password,
  required int pageIndex,
  required bool allowReduced,
  required QuirewiseBindings bindings,
}) async {
  final DocumentInfo info;
  try {
    info = await source.open(path, password: password);
  } on EngineException catch (error) {
    _check(false, 'open failed: ${error.code.name}: ${error.message}');
    return;
  }
  stdout.writeln(
    'opened: pages=${info.pageCount} '
    'encrypted=${_triState(info.encrypted)} '
    'security=${info.security}',
  );
  _check(info.pageCount > 0, 'document has at least one page');

  // D2: encrypted is tri-state; null means the library cannot report it.
  if (bindings.supportsSecurityInfo) {
    _check(
      info.encrypted != null,
      'D2: supporting library reports encrypted as true/false, never null',
    );
    _check(
      info.security.printPermission != DocumentPrintPermission.unknown ||
          info.security.lockState != DocumentLockState.unlocked,
      'D6: unlocked supporting library reports a concrete print permission',
    );
  } else {
    _check(
      info.encrypted == null,
      'D2: legacy library leaves encrypted null (unknown, not false)',
    );
    _check(
      info.security.encryption == DocumentEncryption.unknown &&
          info.security.printPermission == DocumentPrintPermission.unknown &&
          info.security.session == DocumentSession.unknown,
      'D2: legacy library leaves encryption/permission/session unknown',
    );
    _check(
      info.security.lockState != DocumentLockState.unknown,
      'D2: lockState still comes from qwv_lock_state on a legacy library',
    );
  }

  // D5: metadata is present on a 0.64 library and unknown on a legacy one.
  final metadata = info.metadata;
  stdout.writeln(
    'metadata: infoState=${metadata.infoState.name} '
    'title=${metadata.title.state.name} author=${metadata.author.state.name}',
  );
  if (bindings.supportsMetadata) {
    _check(
      metadata.infoState != MetadataInfoState.unknown,
      'D5: supporting library fills the metadata snapshot',
    );
  } else {
    _check(
      metadata.infoState == MetadataInfoState.unknown &&
          metadata.title.state == MetadataState.unknown &&
          info.title == null &&
          info.author == null,
      'D5: legacy library keeps metadata and title/author unknown',
    );
  }

  if (pageIndex >= info.pageCount) {
    _check(false, 'page $pageIndex is out of range (${info.pageCount} pages)');
    return;
  }

  // D1: the fast path must not scan content; detectContent opts in.
  final page = await source.pageInfo(pageIndex);
  stdout.writeln(
    'page $pageIndex: ${page.width}x${page.height}pt rotate=${page.rotation} '
    'userUnit=${page.userUnit} label=${page.label}',
  );
  _check(page.width > 0 && page.height > 0, 'page has a positive display size');
  _check(
    page.hasText == null && page.hasTransparency == null,
    'D1: pageInfo() fast path leaves content flags unknown (null)',
  );
  _check(
    !page.hasTextKnown && !page.hasTransparencyKnown,
    'D1: has*Known is false before detectContent',
  );

  final detected = await source.pageInfo(pageIndex, detectContent: true);
  stdout.writeln(
    'detectContent: hasText=${_triState(detected.hasText)} '
    'hasTransparency=${_triState(detected.hasTransparency)} '
    'hasVisibleText=${_triState(detected.hasVisibleText)} '
    'hasSearchableText=${_triState(detected.hasSearchableText)} '
    'unknownReason=0x${detected.contentUnknownReason.toRadixString(16)}',
  );
  if (bindings.supportsPageContentFlags) {
    _check(
      (detected.contentUnknownReason & pageContentUnknownUnavailable) == 0,
      'D1: 0.64 library reports content flags without the unavailable bit',
    );
  } else {
    _check(
      detected.hasText == null &&
          detected.hasTransparency == null &&
          detected.hasVisibleText == null &&
          detected.hasSearchableText == null,
      'D1: legacy library keeps every content flag null (unknown)',
    );
    _check(
      (detected.contentUnknownReason & pageContentUnknownUnavailable) != 0,
      'D1: legacy library sets pageContentUnknownUnavailable',
    );
  }

  // Migration patterns: never read a nullable flag as a plain bool.
  final searchable = detected.hasSearchableText == true;
  final explicitlyNoText = detected.hasText == false;
  final textOrFalse = detected.hasText ?? false; // unknown -> conservative
  final textKnown = detected.hasTextKnown;
  stdout.writeln(
    'patterns: searchable=$searchable explicitlyNoText=$explicitlyNoText '
    'hasText??false=$textOrFalse hasTextKnown=$textKnown',
  );
  _check(
    !explicitlyNoText || textKnown,
    'D1: false is only reported when content was actually detected',
  );

  // D4: new abstract methods; null on a legacy library, never a guessed default.
  final prefs = await source.viewerPreferences();
  final labels = await source.pageLabels();
  stdout.writeln(
    'viewerPreferences=${prefs == null ? 'null (unknown)' : 'printScalingNone=${prefs.printScalingNone}'} '
    'pageLabels=${labels == null ? 'null (unknown)' : '${labels.ranges.length} range(s), label($pageIndex)=${labels.labelFor(pageIndex)}'}',
  );
  if (bindings.supportsViewerPreferences) {
    _check(prefs != null, 'D4: viewerPreferences() returns a value');
  } else {
    _check(
      prefs == null,
      'D4: viewerPreferences() is null on a legacy library',
    );
  }
  if (bindings.supportsPageLabels) {
    _check(labels != null, 'D4: pageLabels() returns a value');
  } else {
    _check(labels == null, 'D4: pageLabels() is null on a legacy library');
  }

  // D3: region semantics.
  final wholeRequest = RasterRequest(
    page: pageIndex,
    scale: 1,
    outWidth: 0,
    outHeight: 0,
  );
  _check(
    wholeRequest.isFullPage && !wholeRequest.hasRegion,
    'D3: width==0 && height==0 is a full-page request',
  );
  final wholeAttempt = await _attemptRaster(source, wholeRequest);
  final whole = wholeAttempt.raster;
  _check(
    wholeAttempt.error == null && whole != null,
    'whole-page render succeeds',
  );
  if (whole != null) {
    stdout.writeln(
      'whole page: ${whole.width}x${whole.height} '
      'opsSkipped=${whole.opsSkipped} truncated=${whole.truncated} '
      'completeness=${whole.completeness.name} '
      'coverage=${whole.diagnostics?.coverage}',
    );
    if (bindings.supportsRasterRegion) {
      _check(
        whole.diagnostics != null,
        'U02/U03: unified entry returns a diagnostics report',
      );
    } else {
      _check(
        whole.diagnostics?.coverage.completeAccounting == false,
        'legacy fallback does not claim complete accounting',
      );
      _check(
        whole.completeness == RasterCompleteness.unknown,
        'legacy fallback leaves completeness unknown',
      );
    }
  }

  final regionWidth = math.min(50.0, page.width);
  final regionHeight = math.min(30.0, page.height);
  final regionRequest = RasterRequest(
    page: pageIndex,
    scale: 1,
    outWidth: 0,
    outHeight: 0,
    x: 0,
    y: 0,
    width: regionWidth,
    height: regionHeight,
  );
  _check(
    !regionRequest.isFullPage && regionRequest.hasRegion,
    'D3: width>0 && height>0 is a region request (hasRegion)',
  );
  final regionAttempt = await _attemptRaster(source, regionRequest);
  if (bindings.supportsRasterRegion) {
    final region = regionAttempt.raster;
    _check(
      regionAttempt.error == null && region != null,
      'region request succeeds on the unified entry',
    );
    if (region != null) {
      stdout.writeln(
        'region: ${region.width}x${region.height} '
        '(requested ${regionWidth}x$regionHeight)',
      );
      _check(
        region.width > 0 &&
            region.height > 0 &&
            region.width <= regionWidth.ceil() &&
            region.height <= regionHeight.ceil(),
        'region output stays inside the requested box',
      );
    }
  } else {
    _check(
      regionAttempt.error == EngineErrorCode.unsupported &&
          regionAttempt.raster == null,
      'D3: region request raises unsupported on a legacy library '
      '(never a whole page)',
    );
  }

  // D3: invalid region combinations are argument errors even on a legacy
  // library, before any capability fallback.
  await _expectError(
    () => source.rasterize(
      RasterRequest(
        page: pageIndex,
        scale: 1,
        outWidth: 0,
        outHeight: 0,
        width: 10,
      ),
    ),
    EngineErrorCode.argument,
    'D3: single side (width>0, height==0) is argument',
  );
  await _expectError(
    () => source.rasterize(
      RasterRequest(
        page: pageIndex,
        scale: 1,
        outWidth: 0,
        outHeight: 0,
        width: -1,
        height: 10,
      ),
    ),
    EngineErrorCode.argument,
    'D3: negative region side is argument',
  );
  await _expectError(
    () => source.rasterize(
      RasterRequest(page: pageIndex, scale: 1, outWidth: 0, outHeight: 0, x: 5),
    ),
    EngineErrorCode.argument,
    'D3: full page with a non-zero origin is argument',
  );

  // D6: permission, purpose and diagnostics are independent. Check permission
  // before requesting a print-purpose render.
  final permission = info.security.printPermission;
  var printAllowed = false;
  switch (permission) {
    case DocumentPrintPermission.allowed:
      printAllowed = true;
      break;
    case DocumentPrintPermission.reducedQuality:
      if (allowReduced) {
        printAllowed = true;
        stdout.writeln(
          'print: REDUCED_QUALITY -> low-quality path (<=150 dpi) enabled '
          'by --allow-reduced',
        );
      } else {
        stdout.writeln(
          'print: REDUCED_QUALITY -> refusing; pass --allow-reduced only when '
          'the consumer enforces <=150 dpi and never exports the original '
          'document or a full-resolution bitmap',
        );
      }
      break;
    case DocumentPrintPermission.denied:
    case DocumentPrintPermission.unknown:
      stdout.writeln(
        'print: refusing (${permission.name} is not permission to print; '
        'unknown is not allowed)',
      );
      break;
  }
  if (printAllowed) {
    // A compliant reduced-quality path must stay at or below 150 dpi.
    final scale = permission == DocumentPrintPermission.reducedQuality
        ? 150.0 / 72.0
        : 1.0;
    final printAttempt = await _attemptRaster(
      source,
      RasterRequest(
        page: pageIndex,
        scale: scale,
        outWidth: 0,
        outHeight: 0,
        purpose: RasterPurpose.print,
      ),
    );
    if (bindings.supportsRasterRegion) {
      final printRaster = printAttempt.raster;
      _check(
        printAttempt.error == null && printRaster != null,
        'D6: explicit print render succeeds on the unified entry',
      );
      if (printRaster != null) {
        final diagnostics = printRaster.diagnostics;
        _check(
          diagnostics != null,
          'D6: print diagnostics are reported independently of the permission',
        );
        stdout.writeln(
          'print: ${printRaster.width}x${printRaster.height} '
          'completeness=${printRaster.completeness.name} '
          'missingAppearances=${diagnostics?.missingAppearances} '
          'missingWidgets=${diagnostics?.missingWidgets} '
          'needsAppearances=${diagnostics?.needsAppearances} '
          'opsSkipped=${printRaster.opsSkipped}',
        );
      }
    } else {
      _check(
        printAttempt.error == EngineErrorCode.unsupported,
        'D6: print purpose raises unsupported on a legacy library',
      );
    }
  } else if (!bindings.supportsRasterRegion) {
    // Capability fallback check: a legacy library must never pass legacy
    // output off as a PRINT render, regardless of the permission question.
    final probe = await _attemptRaster(
      source,
      RasterRequest(
        page: pageIndex,
        scale: 1,
        outWidth: 0,
        outHeight: 0,
        purpose: RasterPurpose.print,
      ),
    );
    _check(
      probe.error == EngineErrorCode.unsupported && probe.raster == null,
      'D6/D7: print purpose is never downgraded to a legacy render',
    );
  }

  // D7: allowTruncated needs the U02 report entry or the unified entry.
  if (!bindings.supportsRasterReport && !bindings.supportsRasterRegion) {
    final truncate = await _attemptRaster(
      source,
      RasterRequest(
        page: pageIndex,
        scale: 1,
        outWidth: 0,
        outHeight: 0,
        allowTruncated: true,
      ),
    );
    _check(
      truncate.error == EngineErrorCode.unsupported && truncate.raster == null,
      'D7: allowTruncated raises unsupported on a legacy library without '
      'a report entry',
    );
  }

  // U07: cancellation lifecycle. Legacy libraries must report unsupported.
  if (bindings.supportsCancel) {
    final operation = RasterOperation.begin();
    _check(
      operation.state == RasterOperationState.queued,
      'U07: a fresh operation is queued',
    );
    _check(
      operation.cancel() == RasterCancelResult.accepted,
      'U07: cancelling a queued operation is accepted',
    );
    _check(
      operation.state == RasterOperationState.cancelled,
      'U07: queued cancellation marks the operation cancelled',
    );
    final cancelled = await _attemptRaster(
      source,
      wholeRequest,
      operation: operation,
    );
    _check(
      cancelled.error == EngineErrorCode.canceled && cancelled.raster == null,
      'U07: a pre-cancelled render raises canceled without pixels',
    );
    _check(operation.release() == 0, 'U07: release after cancellation');
    final afterCancel = await _attemptRaster(source, wholeRequest);
    _check(
      afterCancel.error == null && afterCancel.raster != null,
      'U07: the handle stays usable after a cancelled call',
    );

    final second = RasterOperation.begin();
    final completed = await _attemptRaster(
      source,
      wholeRequest,
      operation: second,
    );
    _check(
      completed.error == null && completed.raster != null,
      'U07: a cancellable render completes',
    );
    _check(
      second.cancel() == RasterCancelResult.tooLate,
      'U07: cancelling a finished operation returns tooLate',
    );
    _check(second.release() == 0, 'U07: release after completion');
  } else {
    var unsupported = false;
    try {
      RasterOperation.begin();
    } on EngineException catch (error) {
      unsupported = error.code == EngineErrorCode.unsupported;
    }
    _check(
      unsupported,
      'U07: RasterOperation.begin() raises unsupported on a legacy library',
    );
  }
}
