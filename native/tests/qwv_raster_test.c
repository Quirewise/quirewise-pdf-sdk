/*
 * qwv ABI 3 native raster, permission and cancellation tests.
 * Includes only the public shared-library header and links the DLL/SO.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/qwv.h"

static int failures;
static int checks;

static void check(int condition, const char *message) {
    ++checks;
    if (!condition) {
        ++failures;
        fprintf(stderr, "qwv_raster_test: %s\n", message);
    }
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static const char *raster_data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : data_dir();
}

static void *open_named(const char *root, const char *name,
                        const char *password) {
    char path[1024];
    QwvOpenOptions options;
    void *doc = NULL;
    snprintf(path, sizeof(path), "%s/%s", root, name);
    qwv_open_options_init(&options);
    options.password = password;
    check(qwv_open_document(path, &options, &doc) == 0 && doc != NULL,
          "fixture opens");
    return doc;
}

static void init_request(QwvRasterRequest *request) {
    memset(request, 0, sizeof(*request));
    request->struct_size = sizeof(*request);
    request->abi_version = QWV_ABI_VERSION;
    request->purpose = QWV_RASTER_PURPOSE_VIEW;
    request->scale = 1.0;
    request->max_pixels = 0u;
}

static void init_report(QwvRasterReport *report) {
    memset(report, 0, sizeof(*report));
    report->struct_size = sizeof(*report);
    report->abi_version = QWV_ABI_VERSION;
}

static size_t non_white_pixels(const QwvRasterReport *report) {
    size_t i;
    size_t count = 0u;
    if (report->pixels == NULL)
        return 0u;
    for (i = 0u; i + 3u < report->bytes; i += 4u) {
        if (report->pixels[i] <= 250u || report->pixels[i + 1u] <= 250u ||
            report->pixels[i + 2u] <= 250u)
            count++;
    }
    return count;
}

static uint64_t pixels_fnv(const QwvRasterReport *report) {
    uint64_t hash = UINT64_C(1469598103934665603);
    size_t i;
    for (i = 0u; i < report->bytes; ++i) {
        hash ^= report->pixels[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

/* The unchanging 9pt/12pt/15pt text page previously differed from the legacy
 * executor by one coverage step in the 12pt hinted glyph "关". The generic
 * Graphics path must now produce the exact legacy frame. */
static void test_hinted_text_equivalence(void) {
    void *doc = open_named(data_dir(), "interaction/t12_s02_equiv.pdf", NULL);
    QwvRasterRequest request;
    QwvRasterReport report;
    if (doc == NULL)
        return;
    init_request(&request);
    init_report(&report);
    check(qwv_raster(doc, 0u, &request, &report) == 0 &&
              report.width == 430 && report.height == 200 &&
              report.bytes == 344000u && report.pixels != NULL &&
              pixels_fnv(&report) == UINT64_C(11106183731283340921),
          "t12 hinted layout text matches legacy pixels byte-for-byte");
    qwv_raster_free(&report);
    qwv_close(doc);
}

static void test_raster_modes(void) {
    char path[1024];
    void *doc;
    QwvRasterRequest request;
    QwvRasterReport full;
    QwvRasterReport report;
    int status;

    snprintf(path, sizeof(path), "%s/textlayout/std14-helvetica-16.pdf",
             raster_data_dir());
    {
        QwvOpenOptions options;
        qwv_open_options_init(&options);
        doc = NULL;
        check(qwv_open_document(path, &options, &doc) == 0 && doc != NULL,
              "raster fixture opens");
    }
    if (doc == NULL)
        return;
    init_report(&full);
    check(qwv_raster(doc, 0u, NULL, &full) == 0, "default raster");
    check(full.width == 300 && full.height == 120 && full.bytes == 144000u &&
              full.pixels != NULL && full.purpose == QWV_RASTER_PURPOSE_VIEW &&
              full.flags == 0u && full.ops_applied > 0u,
          "default raster dimensions");
    check(non_white_pixels(&full) > 100u, "visible text produces ink");
    check(full.coverage != 0u, "coverage mask populated");

    init_request(&request);
    init_report(&report);
    status = qwv_raster(doc, 0u, &request, &report);
    check(status == 0 && report.width == 300 && report.height == 120 &&
              report.bytes == full.bytes && report.pixels != NULL &&
              memcmp(report.pixels, full.pixels, full.bytes) == 0,
          "explicit VIEW matches default");
    qwv_raster_free(&report);
    check(report.pixels == NULL && report.struct_size == sizeof(report) &&
              report.abi_version == QWV_ABI_VERSION,
          "raster free clears report");
    qwv_raster_free(&report);
    qwv_raster_free(NULL);

    /* PRINT on an unencrypted document has the same visual result. */
    init_request(&request);
    request.purpose = QWV_RASTER_PURPOSE_PRINT;
    init_report(&report);
    check(qwv_raster(doc, 0u, &request, &report) == 0 &&
              report.purpose == QWV_RASTER_PURPOSE_PRINT &&
              report.bytes == full.bytes &&
              memcmp(report.pixels, full.pixels, full.bytes) == 0,
          "PRINT purpose raster");
    qwv_raster_free(&report);

    /* Region: a device-aligned display rectangle matches the full-page crop. */
    init_request(&request);
    request.has_region = 1;
    request.region_x = 20.0;
    request.region_y = 20.0;
    request.region_width = 100.0;
    request.region_height = 50.0;
    init_report(&report);
    check(qwv_raster(doc, 0u, &request, &report) == 0 && report.width == 100 &&
              report.height == 50 && report.pixels != NULL,
          "region raster dimensions");
    if (report.pixels != NULL && full.pixels != NULL) {
        size_t row;
        int same = 1;
        for (row = 0u; row < 50u && same; ++row) {
            const unsigned char *a = report.pixels + row * 100u * 4u;
            const unsigned char *b = full.pixels + ((row + 20u) * 300u + 20u) * 4u;
            if (memcmp(a, b, 100u * 4u) != 0)
                same = 0;
        }
        check(same, "region pixels match full crop");
    }
    qwv_raster_free(&report);

    /* Budget: truncation is opt-in; a hard failure allocates no pixels. */
    init_request(&request);
    request.scale = 2.0;
    request.max_pixels = 10000u;
    init_report(&report);
    check(qwv_raster(doc, 0u, &request, &report) == -11 &&
              report.pixels == NULL && report.bytes == 0u,
          "hard budget failure");
    init_request(&request);
    request.scale = 2.0;
    request.max_pixels = 10000u;
    request.flags = QWV_RASTER_FLAG_ALLOW_TRUNCATED;
    init_report(&report);
    status = qwv_raster(doc, 0u, &request, &report);
    check(status == 0 && report.pixels != NULL &&
              (report.flags & QWV_RASTER_REPORT_FLAG_TRUNCATED) != 0u &&
              (size_t)report.width * (size_t)report.height <= 10000u &&
              report.bytes == (size_t)report.width * (size_t)report.height * 4u,
          "allowed truncation");
    qwv_raster_free(&report);

    /* Invalid requests are rejected before page work. */
    init_request(&request);
    request.purpose = (QwvRasterPurpose)2;
    init_report(&report);
    check(qwv_raster(doc, 0u, &request, &report) == -1 &&
              report.pixels == NULL,
          "legacy purpose rejected");
    init_request(&request);
    request.flags = 0x80u;
    init_report(&report);
    check(qwv_raster(doc, 0u, &request, &report) == -1,
          "unknown raster flags rejected");
    init_request(&request);
    request.has_region = 1;
    request.region_width = 0.0;
    init_report(&report);
    check(qwv_raster(doc, 0u, &request, &report) == -1,
          "empty region rejected");
    {
        QwvRasterReport bad;
        init_report(&bad);
        check(qwv_raster(doc, 99u, NULL, &bad) == -1 &&
                  bad.pixels == NULL,
              "page out of range");
        qwv_raster_free(&bad);
    }
    qwv_raster_free(&full);
    qwv_close(doc);

    /* Hidden text (Tr 3/7) must not paint ink. */
    snprintf(path, sizeof(path), "%s/text-type3-invisible.pdf",
             raster_data_dir());
    {
        QwvOpenOptions options;
        qwv_open_options_init(&options);
        doc = NULL;
        check(qwv_open_document(path, &options, &doc) == 0 && doc != NULL,
              "invisible fixture opens");
    }
    if (doc != NULL) {
        init_report(&report);
        check(qwv_raster(doc, 0u, NULL, &report) == 0 &&
                  report.pixels != NULL && non_white_pixels(&report) == 0u,
              "Type 3 hidden text paints no ink");
        qwv_raster_free(&report);
        qwv_close(doc);
    }
    snprintf(path, sizeof(path), "%s/textlayout/invisible.pdf",
             raster_data_dir());
    {
        QwvOpenOptions options;
        qwv_open_options_init(&options);
        doc = NULL;
        check(qwv_open_document(path, &options, &doc) == 0 && doc != NULL,
              "mixed invisible fixture opens");
    }
    if (doc != NULL) {
        init_report(&report);
        check(qwv_raster(doc, 0u, NULL, &report) == 0 &&
                  report.pixels != NULL &&
                  non_white_pixels(&report) == 29u,
              "only visible glyphs paint in mixed invisible page");
        qwv_raster_free(&report);
        qwv_close(doc);
    }
}

static void expect_security(void *doc, QwvEncryption encryption,
                            QwvLockState lock, QwvPrintPermission print,
                            QwvSession session, const char *label) {
    QwvSecurityInfo info;
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    info.abi_version = QWV_ABI_VERSION;
    check(qwv_security_info(doc, &info) == 0, label);
    check(info.encryption == encryption && info.lock_state == lock &&
              info.print_permission == print && info.session == session,
          label);
}

static void test_permissions(void) {
    void *doc;
    QwvRasterRequest request;
    QwvRasterReport report;
    QwvViewPreferences prefs;
    QwvPageAnalysis analysis;
    QwvTextSnapshot *snapshot = NULL;

    doc = open_named(data_dir(), "permissions-print-denied.pdf", NULL);
    if (doc != NULL) {
        expect_security(doc, QWV_ENCRYPTION_ENCRYPTED, QWV_LOCK_LOCKED,
                        QWV_PRINT_UNKNOWN, QWV_SESSION_NONE,
                        "print denied: locked");
        check(qwv_lock_state(doc) == QWV_LOCK_LOCKED, "lock state locked");
        check(qwv_unlock(doc, "wrong") == -13, "wrong password rejected");
        expect_security(doc, QWV_ENCRYPTION_ENCRYPTED, QWV_LOCK_WRONG_PASSWORD,
                        QWV_PRINT_UNKNOWN, QWV_SESSION_NONE,
                        "print denied: wrong password");
        {
            QwvPageInfo locked_page;
            memset(&locked_page, 0, sizeof(locked_page));
            locked_page.struct_size = sizeof(locked_page);
            locked_page.abi_version = QWV_ABI_VERSION;
            init_request(&request);
            init_report(&report);
            check(qwv_page_geometry(doc, 0u, &locked_page) == -13 &&
                      qwv_raster(doc, 0u, &request, &report) == -13 &&
                      report.pixels == NULL,
                  "locked handle denied");
        }
        check(qwv_unlock(doc, "user") == 0, "user unlock");
        expect_security(doc, QWV_ENCRYPTION_ENCRYPTED, QWV_LOCK_UNLOCKED,
                        QWV_PRINT_DENIED, QWV_SESSION_USER,
                        "print denied: user");
        init_report(&report);
        check(qwv_raster(doc, 0u, NULL, &report) == 0 &&
                  report.pixels != NULL,
              "VIEW allowed when print denied");
        qwv_raster_free(&report);
        init_request(&request);
        request.purpose = QWV_RASTER_PURPOSE_PRINT;
        init_report(&report);
        check(qwv_raster(doc, 0u, &request, &report) == -13 &&
                  report.pixels == NULL,
              "PRINT denied for user");
        qwv_close(doc);
    }

    doc = open_named(data_dir(), "permissions-print-denied.pdf", "owner");
    if (doc != NULL) {
        expect_security(doc, QWV_ENCRYPTION_ENCRYPTED, QWV_LOCK_UNLOCKED,
                        QWV_PRINT_ALLOWED, QWV_SESSION_OWNER,
                        "print denied: owner");
        init_request(&request);
        request.purpose = QWV_RASTER_PURPOSE_PRINT;
        init_report(&report);
        check(qwv_raster(doc, 0u, &request, &report) == 0 &&
                  report.pixels != NULL,
              "PRINT allowed for owner");
        qwv_raster_free(&report);
        qwv_close(doc);
    }

    doc = open_named(data_dir(), "permissions-print-allowed.pdf", "user");
    if (doc != NULL) {
        QwvRasterRequest view_request;
        QwvRasterReport view_report;
        expect_security(doc, QWV_ENCRYPTION_ENCRYPTED, QWV_LOCK_UNLOCKED,
                        QWV_PRINT_ALLOWED, QWV_SESSION_USER,
                        "print allowed: user");
        init_request(&view_request);
        init_report(&view_report);
        check(qwv_raster(doc, 0u, &view_request, &view_report) == 0,
              "VIEW on allowed document");
        qwv_raster_free(&view_report);
        init_request(&request);
        request.purpose = QWV_RASTER_PURPOSE_PRINT;
        init_report(&report);
        check(qwv_raster(doc, 0u, &request, &report) == 0 &&
                  report.pixels != NULL,
              "PRINT allowed for user");
        qwv_raster_free(&report);
        qwv_close(doc);
    }

    doc = open_named(data_dir(), "permissions-print-reduced.pdf", "user");
    if (doc != NULL) {
        expect_security(doc, QWV_ENCRYPTION_ENCRYPTED, QWV_LOCK_UNLOCKED,
                        QWV_PRINT_REDUCED_QUALITY, QWV_SESSION_USER,
                        "print reduced: user");
        init_request(&request);
        request.purpose = QWV_RASTER_PURPOSE_PRINT;
        init_report(&report);
        check(qwv_raster(doc, 0u, &request, &report) == 0 &&
                  report.pixels != NULL,
              "PRINT allowed at reduced quality");
        qwv_raster_free(&report);
        qwv_close(doc);
    }

    doc = open_named(data_dir(), "permissions-print-denied-scaling-none.pdf",
                     "user");
    if (doc != NULL) {
        expect_security(doc, QWV_ENCRYPTION_ENCRYPTED, QWV_LOCK_UNLOCKED,
                        QWV_PRINT_DENIED, QWV_SESSION_USER,
                        "scaling none: denied");
        memset(&prefs, 0, sizeof(prefs));
        prefs.struct_size = sizeof(prefs);
        prefs.abi_version = QWV_ABI_VERSION;
        check(qwv_view_preferences(doc, &prefs) == 0 &&
                  prefs.print_scaling_none == 1,
              "PrintScaling none is independent");
        init_request(&request);
        request.purpose = QWV_RASTER_PURPOSE_PRINT;
        init_report(&report);
        check(qwv_raster(doc, 0u, &request, &report) == -13,
              "scaling preference does not grant print");
        qwv_close(doc);
    }

    doc = open_named(data_dir(), "permissions-empty-user.pdf", NULL);
    if (doc != NULL) {
        expect_security(doc, QWV_ENCRYPTION_ENCRYPTED, QWV_LOCK_UNLOCKED,
                        QWV_PRINT_ALLOWED, QWV_SESSION_USER,
                        "empty user password");
        init_request(&request);
        request.purpose = QWV_RASTER_PURPOSE_PRINT;
        init_report(&report);
        check(qwv_raster(doc, 0u, &request, &report) == 0,
              "PRINT allowed with empty user password");
        qwv_raster_free(&report);
        qwv_close(doc);
    }

    /* The owner unlock after a failed user unlock works and updates /P. */
    doc = open_named(data_dir(), "permissions-print-denied.pdf", NULL);
    if (doc != NULL) {
        check(qwv_unlock(doc, "wrong") == -13, "denied: wrong first");
        check(qwv_unlock(doc, "owner") == 0, "denied: owner unlocks");
        expect_security(doc, QWV_ENCRYPTION_ENCRYPTED, QWV_LOCK_UNLOCKED,
                        QWV_PRINT_ALLOWED, QWV_SESSION_OWNER,
                        "denied: owner after wrong");
        qwv_close(doc);
    }

    /* Unlock is idempotent when already open; empty password never owner. */
    doc = open_named(data_dir(), "encrypted-rc4.pdf", NULL);
    if (doc != NULL) {
        check(qwv_lock_state(doc) == QWV_LOCK_LOCKED, "rc4 locked");
        check(qwv_text_snapshot_open(doc, 0u, 0u, &snapshot) == -13 &&
                  snapshot == NULL,
              "locked text snapshot denied");
        memset(&analysis, 0, sizeof(analysis));
        analysis.struct_size = sizeof(analysis);
        analysis.abi_version = QWV_ABI_VERSION;
        check(qwv_page_analysis(doc, 0u, &analysis) == -13,
              "locked analysis denied");
        check(qwv_unlock(doc, "secret") == 0, "rc4 unlock");
        check(qwv_unlock(doc, NULL) == 0, "unlock idempotent");
        check(qwv_text_snapshot_open(doc, 0u, 0u, &snapshot) == 0 &&
                  snapshot != NULL,
              "unlocked text snapshot");
        qwv_text_snapshot_close(snapshot);
        qwv_close(doc);
    }
}

static void test_cancellation(void) {
    char path[1024];
    QwvOpenOptions options;
    void *doc = NULL;
    uint64_t operation = 0u;
    int state = -1;
    int op_status = 0;
    QwvRasterRequest request;
    QwvRasterReport report;
    QwvTextSnapshot *snapshot = NULL;

    snprintf(path, sizeof(path), "%s/textlayout/std14-helvetica-16.pdf",
             raster_data_dir());
    qwv_open_options_init(&options);
    check(qwv_open_document(path, &options, &doc) == 0 && doc != NULL,
          "cancel fixture opens");
    if (doc == NULL)
        return;

    check(qwv_operation_open(&operation) == 0 && operation != 0u,
          "operation open");
    check(qwv_operation_cancel(operation) == QWV_CANCEL_ACCEPTED,
          "pre-start cancel accepted");
    check(qwv_operation_cancel(operation) == QWV_CANCEL_ALREADY_REQUESTED,
          "cancel is idempotent");
    check(qwv_operation_state(operation, &state, &op_status) == 0 &&
              state == QWV_OPERATION_CANCELLED,
          "pre-cancelled state");
    init_request(&request);
    request.operation_id = operation;
    init_report(&report);
    check(qwv_raster(doc, 0u, &request, &report) == -12 &&
              report.pixels == NULL,
          "pre-cancelled raster returns cancelled");
    check(qwv_operation_release(operation) == QWV_RELEASE_DONE,
          "operation release");
    check(qwv_operation_state(operation, &state, &op_status) == 1,
          "released operation is unknown");
    check(qwv_operation_release(operation) == QWV_RELEASE_UNKNOWN,
          "double release is unknown");
    check(qwv_operation_cancel(999999999u) == QWV_CANCEL_UNKNOWN_OP,
          "cancel unknown operation");

    /* Cancelling never invalidates the handle. */
    check(qwv_text_snapshot_open(doc, 0u, 0u, &snapshot) == 0 &&
              snapshot != NULL,
          "handle usable after cancel");
    qwv_text_snapshot_close(snapshot);
    snapshot = NULL;

    /* Successful operation lifecycle. */
    operation = 0u;
    check(qwv_operation_open(&operation) == 0 && operation != 0u,
          "second operation open");
    init_request(&request);
    request.operation_id = operation;
    init_report(&report);
    check(qwv_raster(doc, 0u, &request, &report) == 0 &&
              report.pixels != NULL,
          "operation raster succeeds");
    qwv_raster_free(&report);
    check(qwv_operation_state(operation, &state, &op_status) == 0 &&
              state == QWV_OPERATION_COMPLETED && op_status == 0,
          "completed operation state");
    check(qwv_operation_cancel(operation) == QWV_CANCEL_TOO_LATE,
          "completed operation cannot be cancelled");
    check(qwv_operation_release(operation) == QWV_RELEASE_DONE,
          "completed operation released");

    /* Pre-cancel outranks an otherwise-denied print permission. */
    qwv_close(doc);
    doc = open_named(data_dir(), "permissions-print-denied.pdf", "user");
    if (doc != NULL) {
        operation = 0u;
        check(qwv_operation_open(&operation) == 0, "cancel permission op");
        check(qwv_operation_cancel(operation) == QWV_CANCEL_ACCEPTED,
              "cancel before denied print");
        init_request(&request);
        request.purpose = QWV_RASTER_PURPOSE_PRINT;
        request.operation_id = operation;
        init_report(&report);
        check(qwv_raster(doc, 0u, &request, &report) == -12,
              "pre-cancel outranks print permission");
        check(qwv_operation_release(operation) == QWV_RELEASE_DONE,
              "permission cancel release");
        qwv_close(doc);
    }
}

int main(void) {
    test_raster_modes();
    test_hinted_text_equivalence();
    test_permissions();
    test_cancellation();
    if (failures != 0) {
        fprintf(stderr, "qwv_raster_test: %d failure(s) in %d checks\n",
                failures, checks);
        return 1;
    }
    printf("qwv_raster_test: ok (%d checks)\n", checks);
    return 0;
}
