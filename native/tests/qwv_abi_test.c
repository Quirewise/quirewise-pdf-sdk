/*
 * qwv ABI 3 layout, version gate and old-layout rejection tests.
 * Includes only the public shared-library header and links the DLL/SO.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "qwv_layout_exact.h"

static int failures;
static int checks;

static void check(int condition, const char *message) {
    ++checks;
    if (!condition) {
        ++failures;
        fprintf(stderr, "qwv_abi_test: %s\n", message);
    }
}

/* ABI 2 shapes, used only to prove that the ABI 3 gate rejects them before
 * reading their payload. */
typedef struct Abi2RasterRequest {
    size_t struct_size;
    double scale;
    size_t max_pixels;
    int allow_truncated;
    int purpose;
    int has_region;
    double region_x;
    double region_y;
    double region_width;
    double region_height;
    unsigned long long operation_id;
} Abi2RasterRequest;

typedef struct Abi2RasterReport {
    size_t struct_size;
    unsigned char *pixels;
    int width;
    int height;
    size_t bytes;
    size_t ops_applied;
    size_t ops_skipped;
    int truncated;
    uint32_t coverage;
    size_t annotations_missing_appearance;
    size_t widgets_missing_appearance;
    int needs_appearances;
} Abi2RasterReport;

typedef struct Abi2SecurityInfo {
    size_t struct_size;
    int encryption;
    int lock_state;
    int print_permission;
    int session;
} Abi2SecurityInfo;

_Static_assert(sizeof(Abi2RasterRequest) == 80, "ABI 2 request shape");
_Static_assert(sizeof(Abi2RasterReport) == 80, "ABI 2 report shape");
_Static_assert(sizeof(Abi2SecurityInfo) == 24, "ABI 2 security shape");

static void test_version_and_capabilities(void) {
    check(qwv_abi_version() == 3, "abi version is 3");
    check(strcmp(qwv_version_string(), "0.65.0") == 0, "version string");
    check(qwv_abi_check(3u) == 0, "abi check accepts 3");
    check(qwv_abi_check(2u) == -15, "abi check rejects ABI 2");
    check(qwv_abi_check(0u) == -15, "abi check rejects 0");
    check(qwv_abi_version() == QWV_ABI_VERSION, "runtime matches macro");
    check(strcmp(qwv_status_name(0), "ok") == 0, "status name ok");
    check(strcmp(qwv_status_name(-15), "abi_mismatch") == 0,
          "status name abi_mismatch");
    check(strcmp(qwv_status_name(-16), "struct_size") == 0,
          "status name struct_size");
    check(strcmp(qwv_status_name(-999), "unknown") == 0,
          "status name unknown");
    {
        unsigned caps = qwv_capabilities();
        check((caps & QWV_CAP_RASTER_VIEW) != 0u, "cap raster view");
        check((caps & QWV_CAP_RASTER_PRINT) != 0u, "cap raster print");
        check((caps & QWV_CAP_RASTER_REGION) != 0u, "cap raster region");
        check((caps & QWV_CAP_CANCEL_IN_PROGRESS) != 0u, "cap cancel");
        check((caps & QWV_CAP_FONT_CONFIG) != 0u, "cap font config");
        check((caps & QWV_CAP_FONT_DIAGNOSTICS) != 0u, "cap font diag");
        check((caps & QWV_CAP_TEXT_SNAPSHOT) != 0u, "cap text snapshot");
        check((caps & QWV_CAP_TEXT_INTERACTION) != 0u, "cap interaction");
        check((caps & QWV_CAP_READING_ORDER) != 0u, "cap reading order");
        check((caps & QWV_CAP_PAGE_ANALYSIS) != 0u, "cap page analysis");
    }
}

static void test_gate_helpers(void) {
    QwvFontOptions fonts;
    QwvOpenOptions open;
    qwv_font_options_init(&fonts);
    check(fonts.struct_size == sizeof(fonts) && fonts.abi_version == 3u &&
              fonts.reserved == 0u && fonts.flags == QWV_FONT_DEFAULT,
          "font options init");
    qwv_open_options_init(&open);
    check(open.struct_size == sizeof(open) && open.abi_version == 3u &&
              open.reserved == 0u && open.repair_level == 0,
          "open options init");
}

static void test_old_layout_rejection(void) {
    Abi2SecurityInfo old_security;
    QwvSecurityInfo security;
    Abi2RasterRequest old_request;
    Abi2RasterReport old_report;
    QwvRasterRequest request;
    QwvRasterReport report;
    QwvTextHit hit;
    QwvTextSearchResult result;
    int gate;

    memset(&old_security, 0x5A, sizeof(old_security));
    old_security.struct_size = sizeof(old_security);
    check(qwv_security_info(NULL, (QwvSecurityInfo *)&old_security) == -16,
          "ABI 2 security size rejected before payload");
    check(old_security.encryption == 0x5A5A5A5A, "old security untouched");

    memset(&security, 0, sizeof(security));
    security.struct_size = sizeof(security);
    security.abi_version = 2u;
    check(qwv_security_info(NULL, &security) == -15,
          "wrong abi_version rejected");
    security.abi_version = 3u;
    security.reserved = 1u;
    check(qwv_security_info(NULL, &security) == -1,
          "nonzero reserved rejected");

    memset(&old_request, 0, sizeof(old_request));
    old_request.struct_size = sizeof(old_request);
    memset(&report, 0, sizeof(report));
    report.struct_size = sizeof(report);
    report.abi_version = 3u;
    check(qwv_raster(NULL, 0u, (const QwvRasterRequest *)&old_request,
                     &report) == -16,
          "ABI 2 raster request size rejected");
    check(report.struct_size == sizeof(report) &&
              report.abi_version == 3u && report.pixels == NULL,
          "report header preserved after request rejection");

    memset(&request, 0, sizeof(request));
    request.struct_size = sizeof(request);
    request.abi_version = 3u;
    request.purpose = QWV_RASTER_PURPOSE_VIEW;
    request.scale = 1.0;
    memset(&old_report, 0x33, sizeof(old_report));
    old_report.struct_size = sizeof(old_report);
    check(qwv_raster(NULL, 0u, &request,
                     (QwvRasterReport *)&old_report) == -16,
          "ABI 2 raster report size rejected");
    check(old_report.width == 0x33333333, "old report untouched");

    memset(&report, 0, sizeof(report));
    report.struct_size = sizeof(report);
    report.abi_version = 3u;
    request.abi_version = 2u;
    check(qwv_raster(NULL, 0u, &request, &report) == -15,
          "raster request wrong abi_version rejected");
    request.abi_version = 3u;
    request.purpose = (QwvRasterPurpose)2;
    check(qwv_raster(NULL, 0u, &request, &report) == -1,
          "legacy raster purpose rejected");
    request.purpose = QWV_RASTER_PURPOSE_VIEW;
    request.scale = 0.0;
    check(qwv_raster(NULL, 0u, &request, &report) == -1,
          "non-positive scale rejected");
    request.scale = 1.0;
    check(qwv_raster(NULL, 0u, &request, &report) == -1,
          "NULL document rejected");

    memset(&hit, 0, sizeof(hit));
    hit.struct_size = sizeof(hit);
    hit.abi_version = 3u;
    check(qwv_text_hit_test(NULL, 0.0, 0.0, &hit) == -1,
          "NULL snapshot hit rejected");
    memset(&result, 0, sizeof(result));
    result.struct_size = sizeof(result);
    result.abi_version = 3u;
    check(qwv_text_search(NULL, "x", 0u, &result) == -1,
          "NULL snapshot search rejected");
    result.abi_version = 2u;
    check(qwv_text_search(NULL, "x", 0u, &result) == -15,
          "search result wrong abi_version rejected");
    result.abi_version = 3u;
    result.struct_size -= 8u;
    check(qwv_text_search(NULL, "x", 0u, &result) == -16,
          "search result wrong size rejected");

    {
        QwvPageAnalysis analysis;
        QwvPageInfo page;
        QwvMetadataInfo metadata;
        memset(&analysis, 0, sizeof(analysis));
        analysis.struct_size = sizeof(analysis);
        analysis.abi_version = 3u;
        check(qwv_page_analysis(NULL, 0u, &analysis) == -1,
              "NULL document analysis rejected");
        memset(&page, 0, sizeof(page));
        page.struct_size = sizeof(page);
        page.abi_version = 3u;
        check(qwv_page_geometry(NULL, 0u, &page) == -1,
              "NULL document geometry rejected");
        memset(&metadata, 0, sizeof(metadata));
        metadata.struct_size = sizeof(metadata);
        metadata.abi_version = 3u;
        check(qwv_metadata_info(NULL, &metadata) == -1,
              "NULL document metadata rejected");
        qwv_metadata_free(&metadata);
    }
    (void)gate;
}

int main(void) {
    test_version_and_capabilities();
    test_gate_helpers();
    test_old_layout_rejection();
    if (failures != 0) {
        fprintf(stderr, "qwv_abi_test: %d failure(s) in %d checks\n", failures,
                checks);
        return 1;
    }
    printf("qwv_abi_test: ok (%d checks)\n", checks);
    return 0;
}
