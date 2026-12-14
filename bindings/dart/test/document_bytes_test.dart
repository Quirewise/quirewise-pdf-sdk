import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

void main() {
  final library = QuirewiseBindings.tryLoad();
  final fixture = Platform.environment['QUIREWISE_TEST_PDF'];
  test(
    'document bytes follow the open handle and stay optional on old builds',
    () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      expect(source.documentBytes, isNull);
      await source.open(fixture!);
      if (library!.supportsDocumentBytes) {
        expect(
          source.documentBytes,
          greaterThanOrEqualTo(File(fixture).lengthSync()),
        );
      } else {
        expect(source.documentBytes, isNull);
      }
      await source.close();
      expect(source.documentBytes, isNull);
    },
    skip: library == null || fixture == null,
  );
}
