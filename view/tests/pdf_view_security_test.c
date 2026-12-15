/*
 * Encryption facts and effective print permission matrix (U01).
 *
 * Kept in its own translation unit so the long-standing pdf_view_test.c
 * does not grow past its audited size budget.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_view/pdf_view.h"

static int failures;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_view_security_test: %s\n", message);
    }
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static QwPdfViewDoc *open_security_fixture(const char *name,
                                           const char *password) {
    char path[1024];
    QwPdfViewOptions options;
    QwPdfViewDoc *doc = NULL;
    QwError error;

    snprintf(path, sizeof(path), "%s/%s", data_dir(), name);
    qw_pdf_view_options_init(&options);
    options.password = password;
    qw_error_clear(&error);
    if (qw_pdf_view_open_file(path, &options, &doc, &error) != QW_STATUS_OK ||
        doc == NULL) {
        ++failures;
        fprintf(stderr, "pdf_view_security_test: cannot open security fixture %s (%d)\n",
                name, (int)error.status);
        return NULL;
    }
    return doc;
}

static void check_security_info(const char *label, const QwPdfViewDoc *doc,
                                QwPdfViewEncryption encryption,
                                QwPdfViewLockState lock,
                                QwPdfViewPrintPermission print_permission,
                                QwPdfViewSession session) {
    QwPdfViewSecurityInfo info;

    memset(&info, 0x7F, sizeof(info));
    if (qw_pdf_view_security_info(doc, &info) != QW_STATUS_OK) {
        ++failures;
        fprintf(stderr, "pdf_view_security_test: %s: security query failed\n", label);
        return;
    }
    if (info.struct_size != sizeof(info) || info.encryption != encryption ||
        info.lock_state != lock ||
        info.print_permission != print_permission ||
        info.session != session) {
        ++failures;
        fprintf(stderr,
                "pdf_view_security_test: %s: got enc=%d lock=%d print=%d session=%d "
                "(expected %d/%d/%d/%d)\n",
                label, (int)info.encryption, (int)info.lock_state,
                (int)info.print_permission, (int)info.session,
                (int)encryption, (int)lock, (int)print_permission,
                (int)session);
    }
}

static void test_security_matrix(void) {
    QwPdfViewDoc *doc;
    QwPdfViewSecurityInfo info;
    QwPdfViewPreferences prefs;
    QwPdfViewPageInfo page;
    QwError error;

    /* Unencrypted documents have no authentication session and are not
     * restricted by the permission bits. */
    doc = open_security_fixture("print-scaling-none.pdf", NULL);
    if (doc != NULL) {
        check_security_info("unencrypted", doc,
                            QW_PDF_VIEW_ENCRYPTION_NONE,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED,
                            QW_PDF_VIEW_SESSION_NONE);
        memset(&prefs, 0, sizeof(prefs));
        check(qw_pdf_view_preferences(doc, &prefs) == QW_STATUS_OK &&
                  prefs.print_scaling_none == 1,
              "PrintScaling preference is read independently");
        qw_pdf_view_close(doc);
    }

    /* An encrypted file with an empty user password opens unlocked as USER. */
    doc = open_security_fixture("permissions-empty-user.pdf", NULL);
    if (doc != NULL) {
        check_security_info("empty user password", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED,
                            QW_PDF_VIEW_SESSION_USER);
        qw_pdf_view_close(doc);
    }

    /* Before unlock the encryption fact is known, but no session exists and
     * the effective permission is unknown. */
    doc = open_security_fixture("permissions-print-denied.pdf", NULL);
    if (doc != NULL) {
        check_security_info("locked", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_LOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_UNKNOWN,
                            QW_PDF_VIEW_SESSION_NONE);
        qw_error_clear(&error);
        check(qw_pdf_view_unlock(doc, "wrong", &error) ==
                  QW_STATUS_ERR_SECURITY,
              "security matrix: wrong password rejected");
        check_security_info("wrong password", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_WRONG_PASSWORD,
                            QW_PDF_VIEW_PRINT_PERMISSION_UNKNOWN,
                            QW_PDF_VIEW_SESSION_NONE);
        qw_error_clear(&error);
        check(qw_pdf_view_unlock(doc, "owner", &error) == QW_STATUS_OK,
              "security matrix: owner unlocks after a rejected attempt");
        check_security_info("owner after unlock", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED,
                            QW_PDF_VIEW_SESSION_OWNER);
        memset(&page, 0, sizeof(page));
        check(qw_pdf_view_page_info(doc, 0u, &page) == QW_STATUS_OK &&
                  page.width == 200.0 && page.height == 300.0,
              "security matrix: page geometry after unlock");
        qw_pdf_view_close(doc);
    }

    /* The encryption fact survives unlocking; a user session uses /P. */
    doc = open_security_fixture("permissions-print-allowed.pdf", NULL);
    if (doc != NULL) {
        check_security_info("allowed: locked", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_LOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_UNKNOWN,
                            QW_PDF_VIEW_SESSION_NONE);
        qw_error_clear(&error);
        check(qw_pdf_view_unlock(doc, "user", &error) == QW_STATUS_OK,
              "security matrix: user unlocks");
        check_security_info("allowed: user", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED,
                            QW_PDF_VIEW_SESSION_USER);
        qw_pdf_view_close(doc);
    }

    doc = open_security_fixture("permissions-print-allowed.pdf", "owner");
    if (doc != NULL) {
        check_security_info("allowed: owner", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED,
                            QW_PDF_VIEW_SESSION_OWNER);
        qw_pdf_view_close(doc);
    }

    /* Empty password is a user-password attempt, never an owner credential. */
    doc = open_security_fixture("permissions-print-allowed.pdf", NULL);
    if (doc != NULL) {
        qw_error_clear(&error);
        check(qw_pdf_view_unlock(doc, "", &error) == QW_STATUS_ERR_SECURITY,
              "security matrix: empty password cannot unlock a user password");
        check_security_info("empty password attempt", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_WRONG_PASSWORD,
                            QW_PDF_VIEW_PRINT_PERMISSION_UNKNOWN,
                            QW_PDF_VIEW_SESSION_NONE);
        qw_pdf_view_close(doc);
    }

    /* Print denied for the user; the owner still gets every permission. */
    doc = open_security_fixture("permissions-print-denied.pdf", "user");
    if (doc != NULL) {
        check_security_info("print denied: user", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_DENIED,
                            QW_PDF_VIEW_SESSION_USER);
        qw_pdf_view_close(doc);
    }
    doc = open_security_fixture("permissions-print-denied.pdf", "owner");
    if (doc != NULL) {
        check_security_info("print denied: owner", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED,
                            QW_PDF_VIEW_SESSION_OWNER);
        qw_pdf_view_close(doc);
    }

    /* Bit 12 clear: reduced-quality printing for the user, full for the owner. */
    doc = open_security_fixture("permissions-print-reduced.pdf", "user");
    if (doc != NULL) {
        check_security_info("print reduced: user", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_REDUCED_QUALITY,
                            QW_PDF_VIEW_SESSION_USER);
        qw_pdf_view_close(doc);
    }
    doc = open_security_fixture("permissions-print-reduced.pdf", "owner");
    if (doc != NULL) {
        check_security_info("print reduced: owner", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED,
                            QW_PDF_VIEW_SESSION_OWNER);
        qw_pdf_view_close(doc);
    }

    /* /PrintScaling /None is a viewer preference, not a permission bit. */
    doc = open_security_fixture("permissions-print-denied-scaling-none.pdf",
                                "user");
    if (doc != NULL) {
        check_security_info("preference does not grant print", doc,
                            QW_PDF_VIEW_ENCRYPTION_ENCRYPTED,
                            QW_PDF_VIEW_UNLOCKED,
                            QW_PDF_VIEW_PRINT_PERMISSION_DENIED,
                            QW_PDF_VIEW_SESSION_USER);
        memset(&prefs, 0, sizeof(prefs));
        check(qw_pdf_view_preferences(doc, &prefs) == QW_STATUS_OK &&
                  prefs.print_scaling_none == 1,
              "PrintScaling preference queried alongside denied permission");
        qw_pdf_view_close(doc);
    }

    /* An invalid handle must not leave a zeroed struct looking UNLOCKED. */
    memset(&info, 0, sizeof(info));
    check(qw_pdf_view_security_info(NULL, &info) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "security query rejects a NULL handle");
    check(info.struct_size == sizeof(info) &&
              info.encryption == QW_PDF_VIEW_ENCRYPTION_UNKNOWN &&
              info.lock_state == QW_PDF_VIEW_LOCKED &&
              info.print_permission ==
                  QW_PDF_VIEW_PRINT_PERMISSION_UNKNOWN &&
              info.session == QW_PDF_VIEW_SESSION_UNKNOWN,
          "failed security query returns conservative values");
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    test_security_matrix();
    if (failures != 0) {
        fprintf(stderr, "pdf_view_security_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("pdf_view_security_test: all checks passed");
    return 0;
}
