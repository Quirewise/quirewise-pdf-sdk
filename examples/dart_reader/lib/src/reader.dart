// Minimal standalone reader session on top of the Quirewise ABI 3 bindings.
//
// It performs the full reader sequence against the real shared library:
// open -> page turn -> zoom/rotate -> hit test -> reverse selection -> copy ->
// search -> project the highlight back onto the rendered page -> cancel ->
// reopen. Each step records explicit checks and the annotated page is saved as
// a PNG. No LumaLeaf code, no mocks and no skipped steps are involved.
import 'dart:io';
import 'dart:typed_data';

import 'package:quirewise_pdf/quirewise_pdf.dart';

import 'image_ops.dart';

/// Options for one reader session.
class ReaderOptions {
  const ReaderOptions({
    required this.pdfPath,
    required this.outDirectory,
    this.libraryPath,
    this.page = 0,
    this.zoom = 2.0,
    this.rotate = 0,
    this.query,
    this.password,
    this.expectSha256,
    this.defaultQueryLength = 4,
    this.reportPath,
  });

  final String pdfPath;
  final String outDirectory;
  final String? libraryPath;
  final int page;
  final double zoom;
  final int rotate;
  final String? query;
  final String? password;
  final String? expectSha256;
  final int defaultQueryLength;

  /// Optional explicit report path; the CLI defaults to `out/report.json`.
  final String? reportPath;
}

/// One recorded assertion of the reader session.
class ReaderCheck {
  const ReaderCheck({
    required this.step,
    required this.name,
    required this.ok,
    this.detail,
  });

  final String step;
  final String name;
  final bool ok;
  final String? detail;

  Map<String, Object?> toJson() => <String, Object?>{
    'step': step,
    'name': name,
    'ok': ok,
    if (detail != null) 'detail': detail,
  };
}

/// Outcome of a reader session: data for the report plus explicit checks.
class ReaderResult {
  ReaderResult({
    required this.data,
    required this.checks,
    required this.stepOrder,
  });

  final Map<String, Object?> data;
  final List<ReaderCheck> checks;
  final List<String> stepOrder;

  int get failedChecks => checks.where((ReaderCheck c) => !c.ok).length;

  bool get ok => failedChecks == 0;

  List<Map<String, Object?>> get steps => <Map<String, Object?>>[
    for (final step in stepOrder)
      <String, Object?>{
        'name': step,
        'ok': checks
            .where((ReaderCheck c) => c.step == step)
            .every((ReaderCheck c) => c.ok),
        'checks': checks.where((ReaderCheck c) => c.step == step).length,
      },
  ];

  Map<String, Object?> toJson() => <String, Object?>{
    ...data,
    'steps': steps,
    'checks': checks.map((ReaderCheck c) => c.toJson()).toList(),
    'failedChecks': failedChecks,
    'ok': ok,
  };
}

/// Runs the reader sequence for [options] and returns the report.
class ReaderSession {
  ReaderSession(this.options);

  final ReaderOptions options;

  final List<ReaderCheck> _checks = <ReaderCheck>[];
  final List<String> _stepOrder = <String>[];
  final Map<String, Object?> _data = <String, Object?>{};

  QuirewiseDocument? _doc;
  TextSnapshot? _snapshot;
  TextMapping? _mapping;
  TextSelection? _reverseSelection;
  TextSelection? _searchSelection;

  void _step(String name) {
    if (!_stepOrder.contains(name)) _stepOrder.add(name);
  }

  void _check(String step, String name, bool ok, [String? detail]) {
    _step(step);
    _checks.add(ReaderCheck(step: step, name: name, ok: ok, detail: detail));
  }

  /// Runs the session. Hard failures are recorded as a failed `error` check and
  /// reported through [ReaderResult.ok] instead of escaping as an exception.
  ReaderResult run() {
    try {
      _run();
    } on QuirewiseException catch (error) {
      _check('error', 'native', false, error.toString());
    } on StateError catch (error) {
      _check('error', 'state', false, error.message);
    } on FormatException catch (error) {
      _check('error', 'format', false, error.message);
    } on PathNotFoundException catch (error) {
      _check('error', 'io', false, error.toString());
    } on FileSystemException catch (error) {
      _check('error', 'io', false, error.toString());
    } catch (error) {
      _check('error', 'unexpected', false, error.toString());
    } finally {
      _cleanup();
    }
    return ReaderResult(
      data: Map<String, Object?>.unmodifiable(_data),
      checks: List<ReaderCheck>.unmodifiable(_checks),
      stepOrder: List<String>.unmodifiable(_stepOrder),
    );
  }

  void _run() {
    // ---- open ------------------------------------------------------------
    final native = QuirewiseNative.load(libraryPath: options.libraryPath);
    _data['library'] = <String, Object?>{
      'path': native.libraryPath,
      'sha256': native.librarySha256,
      'abi': native.abiVersion,
      'version': native.version,
      'capabilities': native.capabilities,
      'boundSymbols': native.boundSymbolCount,
    };
    _check('open', 'abi_version_is_3', native.abiVersion == 3);
    _check('open', 'version_is_reported', native.version.isNotEmpty);
    _check(
      'open',
      'library_file_exists',
      File(native.libraryPath).existsSync(),
    );
    final expectedSha = options.expectSha256;
    if (expectedSha != null && expectedSha.isNotEmpty) {
      _check(
        'open',
        'library_sha256_matches_expected',
        native.librarySha256 == expectedSha.toLowerCase(),
        'reported ${native.librarySha256}',
      );
    }
    final pdfFile = File(options.pdfPath);
    _check('open', 'pdf_file_exists', pdfFile.existsSync());
    final doc = QuirewiseDocument.open(
      options.pdfPath,
      password: options.password,
      native: native,
    );
    _doc = doc;
    final pageCount = doc.pageCount;
    final security = doc.securityInfo;
    final metadata = doc.metadata;
    _data['document'] = <String, Object?>{
      'path': pdfFile.absolute.path,
      'pageCount': pageCount,
      'bytes': doc.documentBytes,
      'repairCount': doc.repairCount,
      'encryption': security.encryption.name,
      'printPermission': security.printPermission.name,
      'session': security.session.name,
      'title': metadata.title.value,
      'author': metadata.author.value,
      'outlineEntries': doc.outline.length,
    };
    _check('open', 'page_count_positive', pageCount > 0, 'pages=$pageCount');
    _check('open', 'document_bytes_positive', doc.documentBytes > 0);
    _check(
      'open',
      'security_reported',
      security.lockState == DocumentLockState.unlocked,
    );

    // ---- page turn -------------------------------------------------------
    final startPage = options.page.clamp(0, pageCount - 1);
    final visited = <int>[startPage];
    if (pageCount > 1) {
      final next = (startPage + 1) % pageCount;
      final nextGeometry = doc.pageGeometry(next);
      _check(
        'pageTurn',
        'next_page_geometry',
        nextGeometry.index == next && nextGeometry.width > 0,
        'page $next ${nextGeometry.width}x${nextGeometry.height}',
      );
      visited.add(next);
      final back = doc.pageGeometry(startPage);
      _check(
        'pageTurn',
        'back_to_start_page',
        back.index == startPage,
        'page $startPage',
      );
      visited.add(startPage);
    }
    _data['pageTurn'] = <String, Object?>{'visited': visited};
    _check(
      'pageTurn',
      'stayed_in_range',
      visited.every((i) => i >= 0 && i < pageCount),
    );

    // ---- zoom / rotate ---------------------------------------------------
    final pageIndex = startPage;
    final geometry = doc.pageGeometry(pageIndex);
    final zoom = options.zoom;
    final raster = doc.raster(pageIndex, request: RasterRequest(scale: zoom));
    final mapping = TextMapping.init(native, geometry, scale: zoom);
    _mapping = mapping;
    final frame = ViewFrame(
      deviceWidth: raster.width,
      deviceHeight: raster.height,
      rotation: options.rotate,
    );
    final rotated = rotateRgbaPixels(
      raster.pixels,
      raster.width,
      raster.height,
      options.rotate,
    );
    final screenWidth = rotated.width;
    final screenHeight = rotated.height;
    _check(
      'zoomRotate',
      'mapping_matches_raster',
      mapping.width == raster.width && mapping.height == raster.height,
      'mapping ${mapping.width}x${mapping.height}, raster ${raster.width}x${raster.height}',
    );
    _check(
      'zoomRotate',
      'screen_matches_frame',
      screenWidth == frame.screenWidth && screenHeight == frame.screenHeight,
    );
    _check(
      'zoomRotate',
      'raster_has_pixels',
      raster.width > 0 &&
          raster.height > 0 &&
          raster.bytes == raster.width * raster.height * 4,
      '${raster.width}x${raster.height} zoom=$zoom',
    );
    if (options.rotate == 90 || options.rotate == 270) {
      _check(
        'zoomRotate',
        'rotation_swaps_dimensions',
        screenWidth == raster.height && screenHeight == raster.width,
      );
    }
    _data['zoomRotate'] = <String, Object?>{
      'page': pageIndex,
      'pageWidth': geometry.width,
      'pageHeight': geometry.height,
      'pageRotation': geometry.rotation,
      'zoom': zoom,
      'viewRotation': options.rotate,
      'raster': <String, Object?>{
        'width': raster.width,
        'height': raster.height,
        'bytes': raster.bytes,
        'purpose': raster.purpose.name,
        'truncated': raster.truncated,
        'coverage': raster.coverage,
      },
      'screen': <String, Object?>{'width': screenWidth, 'height': screenHeight},
    };

    // ---- text snapshot ---------------------------------------------------
    final snapshot = doc.textSnapshot(
      pageIndex,
      flags: TextSnapshotFlags.readingOrder,
    );
    _snapshot = snapshot;
    final info = snapshot.info;
    final sourceText = snapshot.sourceText;
    _data['text'] = <String, Object?>{
      'lineCount': info.lineCount,
      'clusterCount': info.clusterCount,
      'readingOrderMode': info.readingOrderMode,
      'readingOrderFlags': info.readingOrderFlags,
      'refinement': info.refinement,
      'sourceUtf16Units': snapshot.sourceUtf16Units,
      'sourceBytes': snapshot.sourceByteLength,
      'sourceText': sourceText,
    };
    _check(
      'text',
      'snapshot_has_clusters',
      snapshot.clusterCount >= 2,
      'clusters=${snapshot.clusterCount}',
    );
    _check('text', 'reading_order_mode', info.readingOrderMode == 1);
    _check(
      'text',
      'source_text_decodes',
      snapshot.sourceTextForU16Range(0, snapshot.sourceUtf16Units) ==
          sourceText,
    );

    // ---- hit testing -----------------------------------------------------
    final firstCluster = snapshot.cluster(0);
    final secondCluster = snapshot.cluster(1);
    (double, double) leadingPoint(PdfQuad quad) => (
      quad.originX +
          0.25 * (quad.advanceX - quad.originX) +
          0.5 * (quad.upX - quad.originX),
      quad.originY +
          0.25 * (quad.advanceY - quad.originY) +
          0.5 * (quad.upY - quad.originY),
    );
    (double, double) trailingPoint(PdfQuad quad) => (
      quad.originX +
          0.75 * (quad.advanceX - quad.originX) +
          0.5 * (quad.upX - quad.originX),
      quad.originY +
          0.75 * (quad.advanceY - quad.originY) +
          0.5 * (quad.upY - quad.originY),
    );
    (double, double) screenOfUser(double userX, double userY) {
      final device = mapping.point(
        TextSpace.user,
        userX,
        userY,
        TextSpace.device,
      );
      return frame.deviceToScreen(device.$1, device.$2);
    }

    (double, double) deviceOfScreen(double screenX, double screenY) =>
        frame.screenToDevice(screenX, screenY);

    final firstUser = leadingPoint(firstCluster.quad);
    final firstScreen = screenOfUser(firstUser.$1, firstUser.$2);
    final clickDevice = deviceOfScreen(firstScreen.$1, firstScreen.$2);
    final hit = snapshot.hitTestSpace(
      mapping,
      TextSpace.device,
      clickDevice.$1,
      clickDevice.$2,
    );
    final directHit = snapshot.hitTest(firstUser.$1, firstUser.$2);
    _check(
      'hit',
      'hit_test_space_finds_cluster',
      hit.isHit,
      'kind=${hit.kind}',
    );
    _check(
      'hit',
      'hit_cluster_matches_first',
      hit.cluster == firstCluster.cluster,
      'hit=${hit.cluster}, expected=${firstCluster.cluster}',
    );
    _check(
      'hit',
      'direct_hit_agrees',
      directHit.isHit && directHit.cluster == hit.cluster,
    );
    final blankCandidates = <(double, double)>[
      (screenWidth - 2.0, screenHeight - 2.0),
      (2.0, 2.0),
      (screenWidth / 2.0, screenHeight - 2.0),
      (screenWidth - 2.0, screenHeight / 2.0),
    ];
    TextHit? blankHit;
    (double, double) blankScreen = blankCandidates.first;
    for (final candidate in blankCandidates) {
      final device = deviceOfScreen(candidate.$1, candidate.$2);
      final probe = snapshot.hitTestSpace(
        mapping,
        TextSpace.device,
        device.$1,
        device.$2,
      );
      if (probe.isMiss) {
        blankHit = probe;
        blankScreen = candidate;
        break;
      }
    }
    _check(
      'hit',
      'blank_point_misses',
      blankHit != null &&
          blankHit.isMiss &&
          blankHit.cluster == TextHit.noIndex,
      'screen=${blankScreen.$1.toStringAsFixed(1)},${blankScreen.$2.toStringAsFixed(1)}',
    );
    _data['hit'] = <String, Object?>{
      'screenPoint': <double>[firstScreen.$1, firstScreen.$2],
      'cluster': hit.cluster,
      'line': hit.line,
      'caretU16': hit.caretU16,
      'caretAfter': hit.caretAfter,
      'blankMiss': blankHit != null,
      'blankScreenPoint': <double>[blankScreen.$1, blankScreen.$2],
    };

    // ---- reverse selection ----------------------------------------------
    // The anchor sits in the trailing half of the second cluster so its caret
    // lands at the cluster end; the focus sits in the leading half of the first
    // cluster. Dragging from the second cluster back to the first therefore
    // produces a reversed selection covering both clusters.
    final secondUser = trailingPoint(secondCluster.quad);
    final secondScreen = screenOfUser(secondUser.$1, secondUser.$2);
    final anchorDevice = deviceOfScreen(secondScreen.$1, secondScreen.$2);
    final focusDevice = deviceOfScreen(firstScreen.$1, firstScreen.$2);
    final anchorHit = snapshot.hitTestSpace(
      mapping,
      TextSpace.device,
      anchorDevice.$1,
      anchorDevice.$2,
    );
    _check(
      'reverseSelect',
      'anchor_hits_second_cluster',
      anchorHit.isHit &&
          anchorHit.cluster == secondCluster.cluster &&
          anchorHit.caretAfter,
      'cluster=${anchorHit.cluster}, caret=${anchorHit.caretU16}',
    );
    final reverse = snapshot.selectPointsSpace(
      mapping,
      TextSpace.device,
      anchorDevice.$1,
      anchorDevice.$2,
      focusDevice.$1,
      focusDevice.$2,
    );
    _reverseSelection = reverse;
    final expectedReverse = snapshot.sourceTextForU16Range(
      firstCluster.u16Start,
      secondCluster.u16End,
    );
    _check('reverseSelect', 'selection_reversed', reverse.reversed);
    _check(
      'reverseSelect',
      'anchor_after_focus',
      reverse.anchorU16 > reverse.focusU16,
      'anchor=${reverse.anchorU16} focus=${reverse.focusU16}',
    );
    _check(
      'reverseSelect',
      'cluster_ids_match',
      reverse.clusterIds.length >= 2 &&
          reverse.clusterIds.first == firstCluster.cluster &&
          reverse.clusterIds.last == secondCluster.cluster,
      'clusters=${reverse.clusterIds}',
    );
    _check(
      'reverseSelect',
      'text_matches_logical_range',
      reverse.text == expectedReverse,
      'text="$expectedReverse"',
    );
    _check(
      'reverseSelect',
      'utf16_length_matches',
      reverse.utf16Units == reverse.text.length,
    );
    _check(
      'reverseSelect',
      'start_before_end',
      reverse.startU16 <= reverse.endU16 &&
          reverse.startU16 <= reverse.anchorU16 &&
          reverse.anchorU16 <= reverse.endU16,
    );
    _data['reverseSelect'] = <String, Object?>{
      'text': reverse.text,
      'clusterIds': reverse.clusterIds,
      'anchorU16': reverse.anchorU16,
      'focusU16': reverse.focusU16,
      'startU16': reverse.startU16,
      'endU16': reverse.endU16,
      'reversed': reverse.reversed,
      'anchorScreen': <double>[secondScreen.$1, secondScreen.$2],
      'focusScreen': <double>[firstScreen.$1, firstScreen.$2],
    };

    // ---- copy ------------------------------------------------------------
    final copied = reverse.copyText();
    _check('copy', 'copy_matches_selection', copied == reverse.text);
    _check('copy', 'copy_is_non_empty', copied.isNotEmpty);
    _check(
      'copy',
      'copy_matches_source_slice',
      copied ==
          snapshot.sourceTextForU16Range(reverse.startU16, reverse.endU16),
    );
    _data['copy'] = <String, Object?>{
      'text': copied,
      'bytes': utf8Length(copied),
    };

    // ---- search ----------------------------------------------------------
    final query =
        options.query ??
        _defaultQuery(snapshot.normalizedText, options.defaultQueryLength);
    final search = snapshot.search(query);
    TextSelection highlightSelection;
    String selectionSource;
    if (search.found) {
      final selected = snapshot.selectNormalized(
        search.normStartU16,
        search.normEndU16,
      );
      _searchSelection = selected;
      highlightSelection = selected;
      selectionSource = 'search';
      _check(
        'search',
        'selection_expands_to_clusters',
        selected.clusterCount > 0,
        'clusters=${selected.clusterCount}',
      );
      _check(
        'search',
        'selection_text_matches_source_slice',
        selected.text ==
            snapshot.sourceTextForU16Range(selected.startU16, selected.endU16),
      );
      final logical = snapshot.normalizedRangeToLogical(
        search.normStartU16,
        search.normEndU16,
      );
      _check(
        'search',
        'normalized_range_maps_to_logical',
        logical.$1 == selected.startU16 && logical.$2 == selected.endU16,
        'normalized ${search.normStartU16}..${search.normEndU16} -> '
            '${logical.$1}..${logical.$2}',
      );
    } else {
      highlightSelection = reverse;
      selectionSource = 'reverse';
    }
    _check('search', 'query_was_searched', query.isNotEmpty, 'query="$query"');
    _data['search'] = <String, Object?>{
      'query': query,
      'found': search.found,
      'normStartU16': search.normStartU16,
      'normEndU16': search.normEndU16,
      'selectionSource': selectionSource,
      'highlightText': highlightSelection.text,
      'logicalStartU16': highlightSelection.startU16,
      'logicalEndU16': highlightSelection.endU16,
      'clusterIds': highlightSelection.clusterIds,
    };

    // ---- highlight projection and annotated image ------------------------
    final reversePolys = projectQuads(mapping, frame, reverse.quads);
    final highlightPolys = projectQuads(
      mapping,
      frame,
      highlightSelection.quads,
    );
    _check(
      'highlight',
      'reverse_quad_count_matches_clusters',
      reversePolys.length == reverse.clusterCount,
      'quads=${reversePolys.length}, clusters=${reverse.clusterCount}',
    );
    _check(
      'highlight',
      'highlight_quad_count_matches_clusters',
      highlightPolys.length == highlightSelection.clusterCount,
      'quads=${highlightPolys.length}, clusters=${highlightSelection.clusterCount}',
    );
    bool inBounds(List<List<(double, double)>> polygons) {
      for (final polygon in polygons) {
        for (final point in polygon) {
          if (point.$1 < -1e-6 ||
              point.$2 < -1e-6 ||
              point.$1 > screenWidth + 1e-6 ||
              point.$2 > screenHeight + 1e-6) {
            return false;
          }
        }
      }
      return true;
    }

    _check(
      'highlight',
      'highlight_in_screen_bounds',
      inBounds(highlightPolys),
      'screen ${screenWidth}x$screenHeight',
    );
    _check('highlight', 'reverse_in_screen_bounds', inBounds(reversePolys));

    final basePixels = rotated.pixels;
    final annotated = Uint8List.fromList(basePixels);
    final blueWrites = fillPolygons(
      annotated,
      screenWidth,
      screenHeight,
      reversePolys,
      r: 0,
      g: 120,
      b: 255,
      alpha: 0.30,
    );
    final yellowWrites = fillPolygons(
      annotated,
      screenWidth,
      screenHeight,
      highlightPolys,
      r: 255,
      g: 214,
      b: 0,
      alpha: 0.45,
    );
    final markerWrites = drawCross(
      annotated,
      screenWidth,
      screenHeight,
      firstScreen.$1,
      firstScreen.$2,
    );
    _check(
      'highlight',
      'overlay_wrote_pixels',
      blueWrites > 0 && yellowWrites > 0 && markerWrites > 0,
      'blue=$blueWrites yellow=$yellowWrites marker=$markerWrites',
    );

    final changed = countChangedPixels(basePixels, annotated);
    _check('highlight', 'pixels_changed', changed > 0, 'changed=$changed');

    int changedAtCenters(List<List<(double, double)>> polygons, String label) {
      var changedCount = 0;
      for (final polygon in polygons) {
        var minX = double.infinity;
        var maxX = double.negativeInfinity;
        var minY = double.infinity;
        var maxY = double.negativeInfinity;
        for (final point in polygon) {
          if (point.$1 < minX) minX = point.$1;
          if (point.$1 > maxX) maxX = point.$1;
          if (point.$2 < minY) minY = point.$2;
          if (point.$2 > maxY) maxY = point.$2;
        }
        final x = ((minX + maxX) / 2).floor().clamp(0, screenWidth - 1);
        final y = ((minY + maxY) / 2).floor().clamp(0, screenHeight - 1);
        final offset = (y * screenWidth + x) * 4;
        final differs =
            basePixels[offset] != annotated[offset] ||
            basePixels[offset + 1] != annotated[offset + 1] ||
            basePixels[offset + 2] != annotated[offset + 2];
        if (differs) changedCount += 1;
      }
      _check(
        'highlight',
        '${label}_centers_changed',
        polygons.isEmpty || changedCount == polygons.length,
        'changed=$changedCount/${polygons.length}',
      );
      return changedCount;
    }

    changedAtCenters(reversePolys, 'reverse');
    changedAtCenters(highlightPolys, 'highlight');

    // A pixel far from every overlay must stay untouched.
    const cornerX = 1;
    const cornerY = 1;
    bool coveredByOverlay(int x, int y) {
      for (final polygon in <List<(double, double)>>[
        ...reversePolys,
        ...highlightPolys,
      ]) {
        var minX = double.infinity;
        var maxX = double.negativeInfinity;
        var minY = double.infinity;
        var maxY = double.negativeInfinity;
        for (final point in polygon) {
          if (point.$1 < minX) minX = point.$1;
          if (point.$1 > maxX) maxX = point.$1;
          if (point.$2 < minY) minY = point.$2;
          if (point.$2 > maxY) maxY = point.$2;
        }
        if (x >= minX.floor() &&
            x <= maxX.ceil() &&
            y >= minY.floor() &&
            y <= maxY.ceil()) {
          return true;
        }
      }
      final dx = (x + 0.5) - firstScreen.$1;
      final dy = (y + 0.5) - firstScreen.$2;
      return dx.abs() <= 7 && dy.abs() <= 7;
    }

    final cornerOffset = (cornerY * screenWidth + cornerX) * 4;
    final cornerUnchanged =
        basePixels[cornerOffset] == annotated[cornerOffset] &&
        basePixels[cornerOffset + 1] == annotated[cornerOffset + 1] &&
        basePixels[cornerOffset + 2] == annotated[cornerOffset + 2];
    _check(
      'highlight',
      'untouched_corner_unchanged',
      coveredByOverlay(cornerX, cornerY) || cornerUnchanged,
    );

    final pngBytes = encodeRgbaPng(annotated, screenWidth, screenHeight);
    final outDir = Directory(options.outDirectory)..createSync(recursive: true);
    final annotatedPath =
        '${outDir.path}${Platform.pathSeparator}page-$pageIndex-annotated.png';
    final plainPath =
        '${outDir.path}${Platform.pathSeparator}page-$pageIndex-plain.png';
    File(annotatedPath).writeAsBytesSync(pngBytes);
    File(
      plainPath,
    ).writeAsBytesSync(encodeRgbaPng(basePixels, screenWidth, screenHeight));
    final pngSignature =
        pngBytes.length >= 8 &&
        pngBytes[0] == 0x89 &&
        pngBytes[1] == 0x50 &&
        pngBytes[2] == 0x4E &&
        pngBytes[3] == 0x47;
    _check(
      'highlight',
      'annotated_png_written',
      File(annotatedPath).existsSync() && pngSignature,
      '$annotatedPath (${pngBytes.length} bytes)',
    );
    _data['highlight'] = <String, Object?>{
      'selectionSource': selectionSource,
      'highlightText': highlightSelection.text,
      'logicalRange': <int>[
        highlightSelection.startU16,
        highlightSelection.endU16,
      ],
      'clusterIds': highlightSelection.clusterIds,
      'highlightQuads': highlightPolys
          .map((polygon) => polygon.map((p) => <double>[p.$1, p.$2]).toList())
          .toList(),
      'reverseQuads': reversePolys
          .map((polygon) => polygon.map((p) => <double>[p.$1, p.$2]).toList())
          .toList(),
      'hitMarker': <double>[firstScreen.$1, firstScreen.$2],
      'changedPixels': changed,
      'blueWrites': blueWrites,
      'yellowWrites': yellowWrites,
      'markerWrites': markerWrites,
      'annotatedImage': <String, Object?>{
        'path': annotatedPath,
        'bytes': pngBytes.length,
        'sha256': sha256Hex(pngBytes),
        'width': screenWidth,
        'height': screenHeight,
      },
      'plainImage': <String, Object?>{
        'path': plainPath,
        'bytes': File(plainPath).lengthSync(),
        'sha256': sha256Hex(File(plainPath).readAsBytesSync()),
      },
    };

    // ---- cancellation ----------------------------------------------------
    final operation = RasterOperation.begin(native);
    final firstCancel = operation.cancel();
    final secondCancel = operation.cancel();
    final cancelledState = operation.state();
    var cancelledStatus = QwvStatus.ok;
    try {
      doc.raster(
        pageIndex,
        request: RasterRequest(scale: zoom, operationId: operation.id),
      );
    } on QuirewiseStatusException catch (error) {
      cancelledStatus = error.status;
    }
    final afterCancelState = operation.state();
    final release = operation.release();
    final releasedState = operation.state();
    _check('cancel', 'operation_opened', operation.id != 0);
    _check(
      'cancel',
      'pre_cancel_accepted',
      firstCancel == CancelResult.accepted,
    );
    _check(
      'cancel',
      'cancel_idempotent',
      secondCancel == CancelResult.alreadyRequested,
    );
    _check(
      'cancel',
      'state_cancelled_before_call',
      cancelledState?.state == OperationState.cancelled,
    );
    _check(
      'cancel',
      'raster_returns_cancelled',
      cancelledStatus == QwvStatus.cancelled,
      'status=$cancelledStatus',
    );
    _check(
      'cancel',
      'state_cancelled_after_call',
      afterCancelState?.state == OperationState.cancelled &&
          afterCancelState?.status == QwvStatus.cancelled,
    );
    _check('cancel', 'release_done', release == ReleaseResult.done);
    _check('cancel', 'released_operation_unknown', releasedState == null);
    final afterCancelSnapshot = doc.textSnapshot(pageIndex);
    final afterCancelText = afterCancelSnapshot.sourceText;
    afterCancelSnapshot.close();
    _check(
      'cancel',
      'handle_usable_after_cancel',
      afterCancelText == sourceText,
    );
    _data['cancel'] = <String, Object?>{
      'operationId': operation.id,
      'cancelResults': <int>[firstCancel, secondCancel],
      'preCancelState': cancelledState?.state.name,
      'rasterStatus': cancelledStatus,
      'afterCallState': afterCancelState?.state.name,
      'releaseResult': release,
      'releasedState': releasedState?.state.name,
      'handleUsable': afterCancelText == sourceText,
    };

    // ---- reopen ----------------------------------------------------------
    reverse.close();
    _reverseSelection = null;
    _searchSelection?.close();
    _searchSelection = null;
    snapshot.close();
    _snapshot = null;
    mapping.dispose();
    _mapping = null;
    doc.close();
    _doc = null;

    final reopened = QuirewiseDocument.open(
      options.pdfPath,
      password: options.password,
      native: native,
    );
    _doc = reopened;
    final reopenedGeometry = reopened.pageGeometry(pageIndex);
    final reopenedSnapshot = reopened.textSnapshot(
      pageIndex,
      flags: TextSnapshotFlags.readingOrder,
    );
    _snapshot = reopenedSnapshot;
    final reopenedText = reopenedSnapshot.sourceText;
    _check('reopen', 'page_count_matches', reopened.pageCount == pageCount);
    _check(
      'reopen',
      'geometry_matches',
      reopenedGeometry.width == geometry.width &&
          reopenedGeometry.height == geometry.height &&
          reopenedGeometry.rotation == geometry.rotation,
    );
    _check('reopen', 'text_matches', reopenedText == sourceText);
    _check(
      'reopen',
      'raster_still_renders',
      reopened.raster(pageIndex, request: RasterRequest(scale: zoom)).bytes ==
          raster.bytes,
    );
    _data['reopen'] = <String, Object?>{
      'pageCount': reopened.pageCount,
      'textMatches': reopenedText == sourceText,
    };
  }

  void _cleanup() {
    try {
      _reverseSelection?.close();
    } catch (_) {}
    try {
      _searchSelection?.close();
    } catch (_) {}
    try {
      _snapshot?.close();
    } catch (_) {}
    try {
      _mapping?.dispose();
    } catch (_) {}
    try {
      _doc?.close();
    } catch (_) {}
  }
}

String _defaultQuery(String normalized, int length) {
  final trimmed = normalized.trim();
  if (trimmed.isEmpty) return '';
  final token = trimmed.split(RegExp(r'\s+')).first;
  final runes = token.runes.toList();
  if (runes.length <= length) return token;
  return String.fromCharCodes(runes.take(length));
}
