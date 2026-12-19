// Minimal quick start for the Quirewise Dart binding (shared-library ABI 3).
//
//   dart run example/quickstart.dart <file.pdf> [library-path]
//
// Set QUIREWISE_DLL instead of passing a library path, or put quirewise.dll /
// libquirewise.so next to the executable.
import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';

void main(List<String> arguments) {
  if (arguments.isEmpty) {
    stderr.writeln(
      'usage: dart run example/quickstart.dart <file.pdf> [library]',
    );
    exitCode = 64;
    return;
  }
  final native = QuirewiseNative.load(
    libraryPath: arguments.length > 1 ? arguments[1] : null,
  );
  stdout.writeln(
    'library=${native.libraryPath} sha256=${native.librarySha256} '
    'abi=${native.abiVersion} version=${native.version}',
  );

  final document = QuirewiseDocument.open(arguments.first, native: native);
  try {
    final security = document.securityInfo;
    stdout.writeln(
      'pages=${document.pageCount} encryption=${security.encryption.name} '
      'print=${security.printPermission.name} title=${document.title ?? '-'}',
    );
    for (var index = 0; index < document.pageCount; index++) {
      final page = document.pageGeometry(index);
      stdout.writeln(
        'page $index: ${page.width}x${page.height} pt '
        'rotate=${page.rotation} label=${document.pageLabels.labelFor(index)}',
      );
    }

    final pageIndex = 0;
    final snapshot = document.textSnapshot(
      pageIndex,
      flags: TextSnapshotFlags.readingOrder,
    );
    try {
      final info = snapshot.info;
      stdout.writeln(
        'text: ${info.lineCount} lines, ${info.clusterCount} clusters, '
        'ordering=${info.readingOrderMode}',
      );
      final preview = snapshot.sourceText.length > 120
          ? '${snapshot.sourceText.substring(0, 120)}...'
          : snapshot.sourceText;
      stdout.writeln('preview: ${preview.replaceAll('\n', ' | ')}');
    } finally {
      snapshot.close();
    }

    final image = document.raster(pageIndex);
    stdout.writeln(
      'raster: ${image.width}x${image.height} RGBA bytes=${image.bytes} '
      'ink=${image.nonWhitePixelCount()}',
    );

    final page = document.pageGeometry(pageIndex);
    final mapping = TextMapping.init(native, page);
    try {
      final center = mapping.point(
        TextSpace.user,
        page.effectiveCropBox.centerX,
        page.effectiveCropBox.centerY,
        TextSpace.device,
      );
      stdout.writeln(
        'mapping: page centre -> device '
        '(${center.$1.toStringAsFixed(2)}, ${center.$2.toStringAsFixed(2)})',
      );
    } finally {
      mapping.dispose();
    }
  } finally {
    document.close();
  }
}
