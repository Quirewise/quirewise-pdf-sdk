/* pdf_view_test behavior tests. Fixtures come from QW_PDF_VIEW_DATA_DIR. */
#define QW_VIEW_TEST_NAME "pdf_view_test"

#include "pdf_view_test_util.h"

static void test_geometry(void) {
    size_t size = 0;
    unsigned char *bytes = read_fixture("cropbox.pdf", &size);
    QwPdfViewDoc *doc = NULL;
    QwError error;
    QwPdfViewPageInfo info;

    check(bytes != NULL, "cropbox fixture present");
    if (bytes == NULL) return;
    qw_error_clear(&error);
    check(qw_pdf_view_open_memory(bytes, size, NULL, &doc, &error) ==
              QW_STATUS_OK,
          "cropbox opens");
    free(bytes);
    check(doc != NULL, "cropbox handle");
    if (doc == NULL) return;
    check(qw_pdf_view_page_count(doc) == 1u, "cropbox page count");
    check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_UNLOCKED,
          "cropbox unlocked");
    memset(&info, 0, sizeof(info));
    check(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "cropbox page info");
    check(info.index == 0u, "cropbox index");
    check(info.media_box.x0 == 0.0 && info.media_box.y0 == 0.0 &&
              info.media_box.x1 == 16.0 && info.media_box.y1 == 8.0,
          "cropbox media box");
    check(info.has_crop_box == 1, "cropbox has crop box");
    check(info.crop_box.x0 == 4.0 && info.crop_box.y0 == 2.0 &&
              info.crop_box.x1 == 12.0 && info.crop_box.y1 == 6.0,
          "cropbox crop box");
    check(info.rotation == 0, "cropbox rotation");
    check(info.width == 8.0 && info.height == 4.0, "cropbox size");
    check(info.user_unit == 1.0, "cropbox user unit");
    check(qw_pdf_view_page_info(doc, 1u, &info) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "out-of-range page rejected");
    qw_pdf_view_close(doc);
}

static void test_rotation(void) {
    size_t size = 0;
    unsigned char *bytes = read_fixture("rotated.pdf", &size);
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageInfo info;
    QwError error;

    check(bytes != NULL, "rotated fixture present");
    if (bytes == NULL) return;
    qw_error_clear(&error);
    check(qw_pdf_view_open_memory(bytes, size, NULL, &doc, &error) ==
              QW_STATUS_OK,
          "rotated opens");
    free(bytes);
    if (doc == NULL) return;
    check(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "rotated page info");
    check(info.rotation == 90, "rotation normalized to 90");
    check(info.width == 100.0 && info.height == 200.0,
          "swapped width/height");
    qw_pdf_view_close(doc);
}

static void test_encryption(void) {
    size_t size = 0;
    unsigned char *bytes = read_fixture("encrypted-rc4.pdf", &size);
    QwPdfViewDoc *doc = NULL;
    QwError error;
    QwPdfViewPageInfo info;

    check(bytes != NULL, "encrypted fixture present");
    if (bytes == NULL) return;
    qw_error_clear(&error);
    check(qw_pdf_view_open_memory(bytes, size, NULL, &doc, &error) ==
              QW_STATUS_OK,
          "encrypted document opens as a handle");
    free(bytes);
    if (doc == NULL) return;
    check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_LOCKED,
          "encrypted starts locked");
    check(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_ERR_SECURITY,
          "page info denied while locked");

    qw_error_clear(&error);
    check(qw_pdf_view_unlock(doc, "wrong", &error) == QW_STATUS_ERR_SECURITY,
          "wrong password rejected");
    check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_WRONG_PASSWORD,
          "state is wrong-password");
    check(error.status == QW_STATUS_ERR_SECURITY, "wrong-password error set");

    check(qw_pdf_view_unlock(doc, "secret", &error) == QW_STATUS_OK,
          "correct password unlocks");
    check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_UNLOCKED,
          "state is unlocked");
    check(qw_pdf_view_page_count(doc) == 1u, "encrypted page count");
    check(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "page info after unlock");
    check(info.width == 595.0 && info.height == 842.0, "encrypted page size");
    check(qw_pdf_view_unlock(doc, NULL, &error) == QW_STATUS_OK,
          "unlock is idempotent when already open");
    qw_pdf_view_close(doc);
}

static void test_file_release(uint64_t max_bytes, QwStatus expected) {
    char fixture[1024];
    QwPdfViewOptions options;
    QwPdfViewDoc *doc = NULL;
    qw_pdf_view_options_init(&options);
    options.limits.max_bytes = max_bytes;
    snprintf(fixture, sizeof(fixture), "%s/cropbox.pdf", data_dir());
#if defined(_WIN32)
    /* Deletion fails if the CRT still holds the file. Use a temporary copy. */
    char path[MAX_PATH];
    if (!GetTempFileNameA(".", "qwv", 0, path)) {
        check(0, "create temporary PDF");
        return;
    }
    if (expected != QW_STATUS_ERR_INVALID_ARGUMENT &&
        !CopyFileA(fixture, path, FALSE)) {
        DeleteFileA(path);
        check(0, "copy temporary PDF");
        return;
    }
#else
    /* POSIX permits unlinking open files. Probe the lowest available fd. */
    const char *path = expected == QW_STATUS_ERR_INVALID_ARGUMENT
                           ? "/dev/null" : fixture;
    int before = dup(STDERR_FILENO);
    check(before >= 0, "probe file descriptor");
    if (before < 0) return;
    close(before);
#endif
    check(qw_pdf_view_open_file(path, &options, &doc, NULL) == expected,
          "file open status matches the input and byte limit");
#if defined(_WIN32)
    check(DeleteFileA(path), "temporary PDF can be deleted immediately");
#else
    int after = dup(STDERR_FILENO);
    check(after == before, "open_file releases the file descriptor");
    if (after >= 0) close(after);
#endif
    if (expected == QW_STATUS_OK)
        check(qw_pdf_view_page_count(doc) == 1u, "snapshot remains usable");
    qw_pdf_view_close(doc);
}

static void test_repair_count(void) {
    /* A valid catalog and page tree with no xref or trailer. */
    static const char broken[] =
        "%PDF-1.4\n"
        "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"
        "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n"
        "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 20 30] >>\n"
        "endobj\n%%EOF\n";
    char path[1024];
    QwPdfViewOptions options;
    QwPdfViewDoc *doc = NULL;
    check(qw_pdf_view_repair_count(NULL) == 0u, "null repair count");
    check(qw_pdf_view_open_memory(broken, sizeof(broken) - 1u, NULL, &doc,
                                  NULL) == QW_STATUS_ERR_FORMAT,
          "repair stays opt-in");
    qw_pdf_view_close(doc);
    qw_pdf_view_options_init(&options);
    options.repair_level = QW_REPAIR_R1;
    snprintf(path, sizeof(path), "%s/cropbox.pdf", data_dir());
    check(qw_pdf_view_open_file(path, &options, &doc, NULL) == QW_STATUS_OK,
          "clean file opens with repair enabled");
    check(qw_pdf_view_repair_count(doc) == 0u, "clean file needs no repairs");
    qw_pdf_view_close(doc);
    check(qw_pdf_view_open_memory(broken, sizeof(broken) - 1u, &options, &doc,
                                  NULL) == QW_STATUS_OK,
          "R1 recovers missing xref");
    check(qw_pdf_view_page_count(doc) == 1u, "repaired page tree is usable");
    check(qw_pdf_view_repair_count(doc) == 1u,
          "one xref repair even though three objects were recovered");
    qw_pdf_view_close(doc);

    static const char orphan[] =
        "%PDF-1.4\n1 0 obj\n<< /Type /Page /MediaBox [0 0 20 30] >>\n"
        "endobj\n%%EOF\n";
    options.repair_level = QW_REPAIR_R3;
    check(qw_pdf_view_open_memory(orphan, sizeof(orphan) - 1u, &options, &doc,
                                  NULL) == QW_STATUS_OK,
          "R3 recovers an orphan page");
    check(qw_pdf_view_repair_count(doc) == 2u, "xref and page tree repairs");
    qw_pdf_view_close(doc);
}

static void test_file_and_errors(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwError error;
    static const unsigned char bogus[] = "not a pdf stream";
    QwPdfViewPageInfo info;

    snprintf(path, sizeof(path), "%s/cropbox.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "open_file succeeds");
    check(doc != NULL && qw_pdf_view_page_count(doc) == 1u,
          "open_file page count");
    qw_pdf_view_close(doc);

    check(qw_pdf_view_open_file("no/such/file.pdf", NULL, &doc, NULL) !=
              QW_STATUS_OK,
          "missing file rejected");
    check(doc == NULL, "failed open leaves no handle");

    check(qw_pdf_view_open_memory(bogus, sizeof(bogus) - 1u, NULL, &doc,
                                  &error) != QW_STATUS_OK,
          "bogus bytes rejected");
    check(qw_pdf_view_open_memory(NULL, 0u, NULL, &doc, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "null input rejected");

    qw_pdf_view_close(NULL);
    check(qw_pdf_view_page_info(NULL, 0u, &info) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "null handle rejected");
    check(qw_pdf_view_page_count(NULL) == 0u, "null page count");
    check(qw_pdf_view_abi_version() == QUIREWISE_PDF_VIEW_ABI_VERSION,
          "abi version");
}

static void test_text_layer(void) {
    size_t size = 0;
    unsigned char *bytes = read_fixture("cff-text.pdf", &size);
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageText text;
    char joined[256];
    size_t joined_length = 0;
    size_t i;
    size_t last_line = 0;

    check(bytes != NULL, "text fixture present");
    if (bytes == NULL) return;
    check(qw_pdf_view_open_memory(bytes, size, NULL, &doc, NULL) ==
              QW_STATUS_OK,
          "text document opens");
    free(bytes);
    if (doc == NULL) return;
    joined[0] = '\0';
    memset(&text, 0, sizeof(text));
    check(qw_pdf_view_page_text(doc, 0u, &text) == QW_STATUS_OK,
          "page text extracts");
    check(text.run_count > 0u, "page has runs");
    for (i = 0u; i < text.run_count; ++i) {
        const QwPdfViewRun *run = &text.runs[i];
        check(run->bbox.x1 >= run->bbox.x0 && run->bbox.y1 >= run->bbox.y0,
              "run bbox is ordered");
        check(run->line_id <= i, "line ids are monotonically assigned");
        if (i > 0u) {
            check(text.runs[i - 1].line_id <= run->line_id,
                  "line ids never go backwards");
        }
        last_line = run->line_id;
        if (run->text != NULL) {
            size_t length = strlen(run->text);
            if (joined_length + length < sizeof(joined)) {
                memcpy(joined + joined_length, run->text, length);
                joined_length += length;
                joined[joined_length] = '\0';
            }
        }
    }
    check(strstr(joined, "A") != NULL && strstr(joined, "B") != NULL,
          "text content survives extraction");
    (void)last_line;
    qw_pdf_view_page_text_free(&text);
    check(text.runs == NULL && text.run_count == 0u,
          "free clears the snapshot");
    qw_pdf_view_page_text_free(NULL);
    check(qw_pdf_view_page_text(doc, 1u, &text) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "out-of-range page text rejected");
    qw_pdf_view_close(doc);
}

static void test_action_mapping(void) {
    QwError error;

    check(qw_pdf_view_status_action(QW_STATUS_OK) == QW_PDF_VIEW_ACTION_NONE,
          "ok maps to none");
    check(qw_pdf_view_status_action(QW_STATUS_ERR_SECURITY) ==
              QW_PDF_VIEW_ACTION_PROMPT_PASSWORD,
          "security maps to password prompt");
    check(qw_pdf_view_status_action(QW_STATUS_ERR_FORMAT) ==
              QW_PDF_VIEW_ACTION_REPAIR,
          "format maps to repair");
    check(qw_pdf_view_status_action(QW_STATUS_ERR_OUT_OF_MEMORY) ==
              QW_PDF_VIEW_ACTION_RETRY,
          "out of memory maps to retry");
    check(qw_pdf_view_status_action(QW_STATUS_ERR_UNSUPPORTED) ==
              QW_PDF_VIEW_ACTION_REJECT,
          "unsupported maps to reject");
    check(qw_pdf_view_status_action(QW_STATUS_ERR_INTERNAL) ==
              QW_PDF_VIEW_ACTION_FAIL,
          "internal maps to fail");
    check(qw_pdf_view_error_action(NULL) == QW_PDF_VIEW_ACTION_NONE,
          "null error maps to none");
    qw_error_clear(&error);
    qw_error_set(&error, QW_STATUS_ERR_SECURITY, "pdf/wrong_password", "x");
    check(qw_pdf_view_error_action(&error) ==
              QW_PDF_VIEW_ACTION_PROMPT_PASSWORD,
          "wrong-password code maps to password prompt");
    qw_error_set(&error, QW_STATUS_ERR_FORMAT, "pdf/xref_corrupt", "x");
    check(qw_pdf_view_error_action(&error) == QW_PDF_VIEW_ACTION_REPAIR,
          "xref code maps to repair");
}

static void test_budget(void) {
    size_t size = 0;
    unsigned char *bytes = read_fixture("cropbox.pdf", &size);
    QwPdfViewDoc *doc = NULL;
    QwPdfViewOptions options;
    QwPdfViewPageText text;
    QwPdfViewPageFonts fonts;
    QwPdfViewPageImages images;

    check(bytes != NULL, "budget fixture present");
    if (bytes == NULL) return;
    qw_pdf_view_options_init(&options);
    options.limits.max_bytes = 100u;
    check(qw_pdf_view_open_memory(bytes, size, &options, &doc, NULL) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "max_bytes rejects an oversized input");
    check(doc == NULL, "rejected open returns no handle");
    free(bytes);

    bytes = read_fixture("cff-text.pdf", &size);
    check(bytes != NULL, "budget text fixture present");
    if (bytes == NULL) return;
    doc = NULL;
    qw_pdf_view_options_init(&options);
    options.limits.max_memory = 64u;
    check(qw_pdf_view_open_memory(bytes, size, &options, &doc, NULL) ==
              QW_STATUS_OK,
          "small memory budget still opens the text document");
    free(bytes);
    if (doc != NULL) {
        memset(&text, 0, sizeof(text));
        memset(&fonts, 0, sizeof(fonts));
        check(qw_pdf_view_page_text(doc, 0u, &text) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT,
              "text snapshot respects the handle budget");
        check(qw_pdf_view_page_fonts(doc, 0u, &fonts) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT,
              "font snapshot respects the handle budget");
        qw_pdf_view_close(doc);
    }

    bytes = read_fixture("image-dct-decode.pdf", &size);
    check(bytes != NULL, "budget image fixture present");
    if (bytes == NULL) return;
    doc = NULL;
    qw_pdf_view_options_init(&options);
    options.limits.max_memory = 64u;
    check(qw_pdf_view_open_memory(bytes, size, &options, &doc, NULL) ==
              QW_STATUS_OK,
          "small memory budget still opens the image document");
    free(bytes);
    if (doc != NULL) {
        memset(&images, 0, sizeof(images));
        check(qw_pdf_view_page_images(doc, 0u, &images) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT,
              "image snapshot respects the handle budget");
        qw_pdf_view_close(doc);
    }
}

static void test_text_line_ids(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageText text;
    size_t text_runs = 0u;
    size_t quad_runs = 0u;
    size_t i;

    snprintf(path, sizeof(path), "%s/text-lines.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "text-lines fixture opens");
    if (doc == NULL) return;
    memset(&text, 0, sizeof(text));
    check(qw_pdf_view_page_text(doc, 0u, &text) == QW_STATUS_OK,
          "text-lines page text");
    check(text.run_count >= 4u, "per-character runs are emitted");
    for (i = 0u; i < text.run_count; ++i) {
        if (text.runs[i].text != NULL) {
            ++text_runs;
        } else {
            ++quad_runs;
            check(text.runs[i].bbox.x0 < text.runs[i].bbox.x1 &&
                      text.runs[i].bbox.y0 < text.runs[i].bbox.y1,
                  "character quad is non-degenerate");
        }
    }
    check(text_runs == 2u, "two combined text runs");
    check(quad_runs >= 4u, "each character has a quad run");
    {
        size_t first_line = (size_t)-1;
        size_t second_line = (size_t)-1;
        for (i = 0u; i < text.run_count; ++i) {
            if (text.runs[i].text != NULL) {
                if (first_line == (size_t)-1) {
                    first_line = text.runs[i].line_id;
                    check(strcmp(text.runs[i].text, "AB") == 0,
                          "first line text");
                } else if (second_line == (size_t)-1) {
                    second_line = text.runs[i].line_id;
                    check(strcmp(text.runs[i].text, "CD") == 0,
                          "second line text");
                }
            }
        }
        check(first_line != second_line, "lines get distinct ids");
    }
    qw_pdf_view_page_text_free(&text);
    qw_pdf_view_close(doc);
}

static void test_char_quads(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewCharQuad *quads = NULL;
    size_t count = 0u;

    snprintf(path, sizeof(path), "%s/text-lines.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "char quad fixture opens");
    if (doc == NULL) return;
    check(qw_pdf_view_page_char_quads(doc, 0u, &quads, &count) == QW_STATUS_OK,
          "char quads collected");
    check(count == 4u, "one quad per character");
    if (count == 4u) {
        check(quads[0].bbox.x0 < quads[1].bbox.x0, "first pair is left to right");
        check(quads[0].code == 'A' && quads[1].code == 'B' &&
                  quads[2].code == 'C' && quads[3].code == 'D',
              "quads carry source character codes");
        check(quads[2].bbox.x0 < quads[3].bbox.x0,
              "second pair is left to right");
        check(quads[0].line_id != quads[2].line_id,
              "separate lines for the two pairs");
        check(quads[0].bbox.y0 > quads[2].bbox.y0, "first line is above");
        check(quads[0].bbox.x0 < quads[0].bbox.x1 &&
                  quads[0].bbox.y0 < quads[0].bbox.y1,
              "quad is non-degenerate");
    }
    free(quads);
    qw_pdf_view_close(doc);
}

static void test_rotated_char_quads(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewCharQuad *quads = NULL;
    size_t count = 0u;

    snprintf(path, sizeof(path), "%s/text-rotated.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "rotated text fixture opens");
    if (doc == NULL) return;
    check(qw_pdf_view_page_char_quads(doc, 0u, &quads, &count) == QW_STATUS_OK,
          "rotated quads collected");
    check(count == 2u, "two rotated characters");
    if (count == 2u) {
        check(quads[0].code == 'A' && quads[1].code == 'B',
              "rotated codes preserved");
        check(quads[0].corners[1].y - quads[0].corners[0].y > 3.0,
              "rotated baseline advances upward");
        check(quads[0].corners[1].x - quads[0].corners[0].x < 1.0,
              "rotated baseline has no horizontal advance");
    }
    free(quads);
    qw_pdf_view_close(doc);
}

static void test_rotated_line_ids(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageText text;
    const QwPdfViewRun *first = NULL;
    const QwPdfViewRun *second = NULL;
    size_t i;
    snprintf(path, sizeof(path), "%s/text-rotated-lines.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "rotated lines fixture opens");
    if (doc == NULL) return;
    memset(&text, 0, sizeof(text));
    check(qw_pdf_view_page_text(doc, 0u, &text) == QW_STATUS_OK,
          "rotated lines page text");
    for (i = 0u; i < text.run_count; ++i) {
        if (text.runs[i].text == NULL) continue;
        if (first == NULL) first = &text.runs[i];
        else second = &text.runs[i];
    }
    check(first != NULL && second != NULL, "two rotated text runs");
    if (first != NULL && second != NULL) {
        check(strcmp(first->text, "AB") == 0 &&
                  strcmp(second->text, "CD") == 0,
              "rotated line texts");
        check(first->line_id != second->line_id,
              "parallel rotated lines get distinct ids");
    }
    qw_pdf_view_page_text_free(&text);
    qw_pdf_view_close(doc);
}

static void test_rotated_run_order(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageText text;
    const QwPdfViewRun *first = NULL;
    const QwPdfViewRun *second = NULL;
    size_t i;
    snprintf(path, sizeof(path), "%s/text-rotated-order.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "rotated order fixture opens");
    if (doc == NULL) return;
    memset(&text, 0, sizeof(text));
    check(qw_pdf_view_page_text(doc, 0u, &text) == QW_STATUS_OK,
          "rotated order page text");
    for (i = 0u; i < text.run_count; ++i) {
        if (text.runs[i].text == NULL) continue;
        if (first == NULL) first = &text.runs[i];
        else if (second == NULL) second = &text.runs[i];
    }
    check(first != NULL && second != NULL, "two text runs on the line");
    if (first != NULL && second != NULL) {
        check(first->line_id == second->line_id, "same rotated line");
        check(strcmp(first->text, "AB") == 0 &&
                  strcmp(second->text, "CD") == 0,
              "runs ordered along the baseline");
        check(first->origin_y < second->origin_y,
              "earlier baseline position comes first");
    }
    qw_pdf_view_page_text_free(&text);
    qw_pdf_view_close(doc);
}

static void test_reference_count(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewDoc *kept;
    QwPdfViewPageInfo info;
    snprintf(path, sizeof(path), "%s/cropbox.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "refcount fixture opens");
    if (doc == NULL) return;
    kept = qw_pdf_view_retain(doc);
    check(kept == doc, "retain returns the same handle");
    qw_pdf_view_release(doc);
    check(qw_pdf_view_page_count(kept) == 1u,
          "retained handle stays usable after one release");
    memset(&info, 0, sizeof(info));
    check(qw_pdf_view_page_info(kept, 0u, &info) == QW_STATUS_OK,
          "retained handle serves page info");
    kept = qw_pdf_view_retain(kept);
    qw_pdf_view_release(kept);
    qw_pdf_view_release(kept);
    qw_pdf_view_release(NULL);
}

typedef struct QwProbeJob {
    QwPdfViewDoc *doc;
    int iterations;
    int ok;
} QwProbeJob;

static void probe_run(QwProbeJob *job) {
    int iteration;
    job->ok = 1;
    for (iteration = 0; iteration < job->iterations; ++iteration) {
        QwPdfViewDoc *held = qw_pdf_view_retain(job->doc);
        size_t pages = qw_pdf_view_page_count(held);
        size_t page;
        if (held != job->doc) {
            job->ok = 0;
        }
        for (page = 0u; page < pages; ++page) {
            QwPdfViewPageInfo info;
            memset(&info, 0, sizeof(info));
            info.struct_size = sizeof(info);
            if (qw_pdf_view_page_info(held, page, &info) != QW_STATUS_OK) {
                job->ok = 0;
            }
        }
        qw_pdf_view_release(held);
    }
}

#if defined(_WIN32)
static DWORD WINAPI probe_thread(LPVOID argument) {
    probe_run((QwProbeJob *)argument);
    return 0;
}
#else
static void *probe_thread(void *argument) {
    probe_run((QwProbeJob *)argument);
    return NULL;
}

#endif

static void test_reference_count_threads(void) {
    enum { THREADS = 4, ITERATIONS = 40 };
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwProbeJob jobs[THREADS];
    int index;
    snprintf(path, sizeof(path), "%s/cropbox.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "thread refcount fixture opens");
    if (doc == NULL) return;
    for (index = 0; index < THREADS; ++index) {
        jobs[index].doc = doc;
        jobs[index].iterations = ITERATIONS;
        jobs[index].ok = 0;
    }
#if defined(_WIN32)
    {
        HANDLE threads[THREADS];
        for (index = 0; index < THREADS; ++index) {
            threads[index] = CreateThread(NULL, 0, probe_thread,
                                          &jobs[index], 0, NULL);
            check(threads[index] != NULL, "probe thread starts");
        }
        for (index = 0; index < THREADS; ++index) {
            if (threads[index] != NULL) {
                (void)WaitForSingleObject(threads[index], INFINITE);
                CloseHandle(threads[index]);
            }
        }
    }
#else
    {
        pthread_t threads[THREADS];
        for (index = 0; index < THREADS; ++index) {
            check(pthread_create(&threads[index], NULL, probe_thread,
                                 &jobs[index]) == 0,
                  "probe thread starts");
        }
        for (index = 0; index < THREADS; ++index) {
            (void)pthread_join(threads[index], NULL);
        }
    }
#endif
    for (index = 0; index < THREADS; ++index) {
        check(jobs[index].ok, "concurrent retain/query/release succeeds");
    }
    check(qw_pdf_view_page_count(doc) == 1u,
          "handle survives concurrent retain/release");
    qw_pdf_view_release(doc);
}

static void test_char_quads_after_text(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageText first;
    QwPdfViewPageText second;
    QwPdfViewCharQuad *quads = NULL;
    size_t count = 0u;

    snprintf(path, sizeof(path), "%s/text-lines.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "quads-after-text fixture opens");
    if (doc == NULL) return;
    memset(&first, 0, sizeof(first));
    memset(&second, 0, sizeof(second));
    check(qw_pdf_view_page_text(doc, 0u, &first) == QW_STATUS_OK,
          "first page text snapshot");
    check(qw_pdf_view_page_text(doc, 0u, &second) == QW_STATUS_OK,
          "second page text snapshot (font cache must not dangle)");
    check(second.run_count == first.run_count,
          "second snapshot keeps the run count");
    qw_pdf_view_page_text_free(&second);
    check(qw_pdf_view_page_char_quads(doc, 0u, &quads, &count) ==
              QW_STATUS_OK,
          "quads after text are collected");
    check(count == 4u, "quads after text keep four characters");
    free(quads);
    qw_pdf_view_page_text_free(&first);
    qw_pdf_view_close(doc);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    test_geometry();
    test_rotation();
    test_encryption();
    test_repair_count();
    test_file_release(0u, QW_STATUS_OK);
    test_file_release(1u, QW_STATUS_ERR_RESOURCE_LIMIT);
    test_file_release(0u, QW_STATUS_ERR_INVALID_ARGUMENT);
    test_text_layer();
    test_text_line_ids();
    test_char_quads();
    test_char_quads_after_text();
    test_reference_count();
    test_reference_count_threads();
    test_rotated_char_quads();
    test_rotated_line_ids();
    test_rotated_run_order();
    test_budget();
    test_action_mapping();
    test_file_and_errors();
    if (failures != 0) {
        fprintf(stderr, "%s: %d failure(s)\n", QW_VIEW_TEST_NAME, failures);
        return 1;
    }
    printf("%s: all checks passed\n", QW_VIEW_TEST_NAME);
    return 0;
}
