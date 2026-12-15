import 'dart:io';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

String fixture(String name) {
  for (final candidate in [
    'test/fixtures/$name',
    'bindings/dart/test/fixtures/$name',
  ]) {
    if (File(candidate).existsSync()) return File(candidate).absolute.path;
  }
  return File('test/fixtures/$name').absolute.path;
}

void main() {
  final library = QuirewiseBindings.tryLoad();

  test(
    'security facts are optional on older ABI 2 libraries',
    () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      final hasSecurity = library?.supportsSecurityInfo ?? false;

      // The lock state always comes from qwv_lock_state; the encryption fact,
      // print permission and session exist only when qwv_security_info does.
      final info = await source.open(fixture('print-scaling-none.pdf'));
      expect(info.security.lockState, DocumentLockState.unlocked);
      expect(
        info.security.encryption,
        hasSecurity ? DocumentEncryption.none : DocumentEncryption.unknown,
      );
      expect(info.encrypted, hasSecurity ? isFalse : isNull);
      expect(
        info.security.printPermission,
        hasSecurity
            ? DocumentPrintPermission.allowed
            : DocumentPrintPermission.unknown,
      );
      expect(
        info.security.session,
        hasSecurity ? DocumentSession.none : DocumentSession.unknown,
      );
      expect(info.pageCount, 1);

      final locked = await source.open(fixture('permissions-print-denied.pdf'));
      expect(
        locked.security.encryption,
        hasSecurity ? DocumentEncryption.encrypted : DocumentEncryption.unknown,
      );
      expect(locked.encrypted, hasSecurity ? isTrue : isNull);
      expect(locked.security.lockState, DocumentLockState.locked);
      expect(locked.security.printPermission, DocumentPrintPermission.unknown);

      final unlocked = await source.open(
        fixture('permissions-print-allowed.pdf'),
        password: 'user',
      );
      expect(
        unlocked.security.encryption,
        hasSecurity ? DocumentEncryption.encrypted : DocumentEncryption.unknown,
      );
      expect(unlocked.encrypted, hasSecurity ? isTrue : isNull);
      expect(unlocked.security.lockState, DocumentLockState.unlocked);
      expect(
        unlocked.security.printPermission,
        hasSecurity
            ? DocumentPrintPermission.allowed
            : DocumentPrintPermission.unknown,
      );
      expect(
        unlocked.security.session,
        hasSecurity ? DocumentSession.user : DocumentSession.unknown,
      );
      expect((await source.pageInfo(0)).width, 200);
    },
    skip: library == null ? '需要 ABI 2 的 quirewise 动态库' : false,
  );

  if (library == null || !library.supportsSecurityInfo) return;

  group('encryption facts and effective print permission', () {
    test('unencrypted document is allowed and has no session', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      final info = await source.open(fixture('print-scaling-none.pdf'));
      expect(info.security.encryption, DocumentEncryption.none);
      expect(info.encrypted, isFalse);
      expect(info.security.lockState, DocumentLockState.unlocked);
      expect(info.security.printPermission, DocumentPrintPermission.allowed);
      expect(info.security.session, DocumentSession.none);
      expect(info.pageCount, 1);
    });

    test(
      'empty user password opens unlocked as user, still encrypted',
      () async {
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        final info = await source.open(fixture('permissions-empty-user.pdf'));
        expect(info.security.encryption, DocumentEncryption.encrypted);
        expect(info.encrypted, isTrue);
        expect(info.security.lockState, DocumentLockState.unlocked);
        expect(info.security.printPermission, DocumentPrintPermission.allowed);
        expect(info.security.session, DocumentSession.user);
      },
    );

    test('locked document reports encrypted but permission unknown', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      final info = await source.open(fixture('permissions-print-denied.pdf'));
      expect(info.security.encryption, DocumentEncryption.encrypted);
      expect(info.encrypted, isTrue);
      expect(info.security.lockState, DocumentLockState.locked);
      expect(info.security.printPermission, DocumentPrintPermission.unknown);
      expect(info.security.session, DocumentSession.none);
    });

    test('wrong password is rejected with the wrong-password error', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      await expectLater(
        source.open(fixture('permissions-print-denied.pdf'), password: 'wrong'),
        throwsA(
          isA<EngineException>().having(
            (error) => error.code,
            'code',
            EngineErrorCode.wrongPassword,
          ),
        ),
      );
      expect(source.isOpen, isFalse);
    });

    test('unlock keeps the encryption fact and changes permission', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      final locked = await source.open(fixture('permissions-print-denied.pdf'));
      expect(locked.encrypted, isTrue);
      expect(locked.security.lockState, DocumentLockState.locked);

      final unlocked = await source.open(
        fixture('permissions-print-denied.pdf'),
        password: 'user',
      );
      expect(unlocked.security.encryption, DocumentEncryption.encrypted);
      expect(unlocked.encrypted, isTrue);
      expect(unlocked.security.lockState, DocumentLockState.unlocked);
      expect(unlocked.security.session, DocumentSession.user);
      expect(unlocked.security.printPermission, DocumentPrintPermission.denied);
    });

    test('ordinary user is denied print while owner is allowed', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      final user = await source.open(
        fixture('permissions-print-denied.pdf'),
        password: 'user',
      );
      expect(user.security.printPermission, DocumentPrintPermission.denied);
      expect(user.security.session, DocumentSession.user);

      final owner = await source.open(
        fixture('permissions-print-denied.pdf'),
        password: 'owner',
      );
      expect(owner.security.printPermission, DocumentPrintPermission.allowed);
      expect(owner.security.session, DocumentSession.owner);
      expect(owner.security.encryption, DocumentEncryption.encrypted);
    });

    test('only reduced-quality printing is exposed for the user', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      final user = await source.open(
        fixture('permissions-print-reduced.pdf'),
        password: 'user',
      );
      expect(
        user.security.printPermission,
        DocumentPrintPermission.reducedQuality,
      );
      expect(user.security.session, DocumentSession.user);

      final owner = await source.open(
        fixture('permissions-print-reduced.pdf'),
        password: 'owner',
      );
      expect(owner.security.printPermission, DocumentPrintPermission.allowed);
      expect(owner.security.session, DocumentSession.owner);
    });

    test('print scaling preference does not change print permission', () async {
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      final info = await source.open(
        fixture('permissions-print-denied-scaling-none.pdf'),
        password: 'user',
      );
      expect(info.security.printPermission, DocumentPrintPermission.denied);
      expect(info.security.encryption, DocumentEncryption.encrypted);
    });
  });
}
