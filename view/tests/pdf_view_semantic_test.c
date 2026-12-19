/*
 * T08 view text snapshot tests (K4 foundation): K1 layout snapshot, visual
 * line grouping, real-image isolation/identity/opacity, diagnostics, legacy
 * compatibility and error paths.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_view/pdf_view_semantic.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, message)                                               \
    do {                                                                   \
        g_checks++;                                                        \
        if (!(cond)) {                                                     \
            g_failures++;                                                  \
            fprintf(stderr, "FAIL(%s:%d): %s\n", __FILE__, __LINE__,       \
                    message);                                              \
        }                                                                  \
    } while (0)

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : "tests/data/pdf";
}

static void fixture_path(char *out, size_t capacity, const char *name) {
    snprintf(out, capacity, "%s/semantic/%s", data_dir(), name);
}

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwError error;

    fixture_path(path, sizeof(path), name);
    qw_error_clear(&error);
    if (qw_pdf_view_open_file(path, NULL, &doc, &error) != QW_STATUS_OK) {
        fprintf(stderr, "open failed: %s (%s)\n", path, error.message);
        return NULL;
    }
    return doc;
}

static int near(double a, double b, double tolerance) {
    return fabs(a - b) <= tolerance;
}

static int box_near(QwPdfViewBox box, double x0, double y0, double x1,
                    double y1, double tolerance) {
    return near(box.x0, x0, tolerance) && near(box.y0, y0, tolerance) &&
           near(box.x1, x1, tolerance) && near(box.y1, y1, tolerance);
}

static int rect_near(QwPdfLayoutRect box, double x0, double y0, double x1,
                     double y1, double tolerance) {
    return near(box.x0, x0, tolerance) && near(box.y0, y0, tolerance) &&
           near(box.x1, x1, tolerance) && near(box.y1, y1, tolerance);
}

/* --------------------------------------------------------------- S03-like --- */

static void test_s03_equiv(void) {
    QwPdfViewDoc *doc = open_fixture("t08_s03_equiv.pdf");
    QwPdfViewTextSnapshot *snap = NULL;
    QwPdfViewTextSnapshotInfo info;
    QwError error;
    char expected[26 * 3 + 1];
    size_t i;

    CHECK(doc != NULL, "s03_equiv opens");
    if (doc == NULL) return;
    for (i = 0u; i < 26u; ++i) {
        expected[i * 3u] = (char)0xE9;
        expected[i * 3u + 1u] = (char)0x98;
        expected[i * 3u + 2u] = (char)0x85; /* U+9605 */
    }
    expected[26u * 3u] = '\0';

    qw_error_clear(&error);
    CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 0u, &snap, &error) ==
              QW_STATUS_OK,
          "s03_equiv semantic snapshot builds");
    CHECK(snap != NULL, "s03_equiv snapshot is not NULL");
    if (snap != NULL) {
        CHECK(qw_pdf_view_text_snapshot_info(snap, &info) == QW_STATUS_OK,
              "s03_equiv info");
        CHECK(info.page_index == 0u && info.page_count == 1u,
              "s03_equiv page identity");
        CHECK(info.line_count == 9u, "s03_equiv 9 visual lines");
        CHECK(info.cluster_count == 234u, "s03_equiv 234 clusters");
        CHECK(info.char_count == 234u, "s03_equiv 234 chars");
        CHECK(info.glyph_count == 234u, "s03_equiv 234 glyphs");
        CHECK(info.type3_cluster_count == 234u, "s03_equiv all Type3 text");
        CHECK(info.blank_cluster_count == 0u, "s03_equiv no blank clusters");
        CHECK(info.invisible_cluster_count == 0u,
              "s03_equiv no invisible clusters");
        CHECK(info.unmapped_cluster_count == 0u, "s03_equiv fully mapped");
        CHECK(info.real_image_count == 0u, "s03_equiv 0 real images");
        CHECK(info.xobject_image_count == 0u, "s03_equiv 0 XObjects");
        CHECK(info.inline_image_count == 0u, "s03_equiv 0 inline images");
        CHECK(info.form_image_count == 0u, "s03_equiv 0 Form images");
        CHECK(info.synthetic_glyph_image_count == 0u,
              "s03_equiv 0 synthetic glyph images");
        CHECK(info.diagnostic_count == 0u, "s03_equiv no diagnostics");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_TEXT) != 0u,
              "s03_equiv HAS_TEXT");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_VISIBLE_TEXT) != 0u,
              "s03_equiv HAS_VISIBLE_TEXT");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_TYPE3_TEXT) != 0u,
              "s03_equiv HAS_TYPE3_TEXT");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_REAL_IMAGES) == 0u,
              "s03_equiv no real images flag");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_SCAN_ONLY) == 0u,
              "s03_equiv not scan only");
        CHECK(qw_pdf_view_text_line_count(snap) == 9u, "s03_equiv line count");
        CHECK(qw_pdf_view_text_line(snap, 9u) == NULL,
              "s03_equiv out-of-range line is NULL");
        {
            static const double ys[9] = {185.35, 165.35, 145.35, 120.35,
                                         100.35, 80.35,  55.35,  35.35, 15.35};
            static const double sizes[9] = {9.0, 12.0, 15.0, 9.0, 12.0, 15.0,
                                            9.0, 12.0, 15.0};
            for (i = 0u; i < 9u; ++i) {
                const QwPdfViewTextLine *line =
                    qw_pdf_view_text_line(snap, i);
                CHECK(line != NULL, "s03_equiv line present");
                if (line == NULL) continue;
                CHECK(line->line_id == i, "s03_equiv line id");
                CHECK(line->text != NULL &&
                          strcmp(line->text, expected) == 0,
                      "s03_equiv line text (26 x U+9605)");
                CHECK(line->text_bytes == 78u, "s03_equiv line text bytes");
                CHECK(line->char_count == 26u, "s03_equiv line chars");
                CHECK(line->cluster_count == 26u, "s03_equiv line clusters");
                CHECK(line->char_quad_count == 26u, "s03_equiv line quads");
                CHECK(line->visible_count == 26u, "s03_equiv line visible");
                CHECK(line->invisible_count == 0u &&
                          line->blank_count == 0u &&
                          line->glyphless_count == 0u &&
                          line->unmapped_count == 0u,
                      "s03_equiv line counts");
                CHECK(near(line->origin_x, 8.25, 0.01) &&
                          near(line->origin_y, ys[i], 0.01),
                      "s03_equiv line origin");
                CHECK(near(line->direction_x, 1.0, 1e-6) &&
                          near(line->direction_y, 0.0, 1e-6),
                      "s03_equiv line direction");
                CHECK(near(line->bbox.x0, 8.25, 0.01) &&
                          near(line->bbox.x1, 8.25 + 26.0 * sizes[i], 0.01),
                      "s03_equiv line logical range");
                CHECK(line->paint_first == i * 26u &&
                          line->paint_last == i * 26u + 25u,
                      "s03_equiv line paint range");
            }
        }
        {
            const QwPdfLayoutSnapshot *layout = qw_pdf_view_text_layout(snap);
            const QwPdfLayoutCluster *cluster;
            const QwPdfLayoutGlyph *glyph;
            const uint32_t *unicode;
            CHECK(layout != NULL, "s03_equiv K1 layout exposed");
            cluster = qw_pdf_layout_cluster(layout, 0u);
            CHECK(cluster != NULL, "s03_equiv cluster 0");
            if (cluster != NULL) {
                CHECK(near(cluster->origin.x, 8.25, 0.01) &&
                          near(cluster->origin.y, 185.35, 0.01),
                      "s03_equiv cluster 0 origin (S02 fix)");
                CHECK(near(cluster->advance.dx, 9.0, 0.01) &&
                          near(cluster->advance.dy, 0.0, 0.01),
                      "s03_equiv cluster 0 advance = 9pt");
                CHECK(cluster->unicode_count == 1u,
                      "s03_equiv cluster 0 unicode");
                unicode = qw_pdf_layout_unicode(layout,
                                                cluster->unicode_offset,
                                                cluster->unicode_count);
                CHECK(unicode != NULL && unicode[0] == 0x9605u,
                      "s03_equiv cluster 0 U+9605");
                glyph = qw_pdf_layout_glyph(layout, cluster->glyph_first);
                CHECK(glyph != NULL && glyph->gid == QW_PDF_LAYOUT_NO_GID,
                      "s03_equiv Type3 glyph has no GID");
            }
            cluster = qw_pdf_layout_cluster(layout, 26u);
            CHECK(cluster != NULL && near(cluster->origin.y, 165.35, 0.01) &&
                      near(cluster->advance.dx, 12.0, 0.01),
                  "s03_equiv line 2 advances 12pt");
        }
        CHECK(qw_pdf_view_text_cluster_line(snap, 0u) == 0u,
              "s03_equiv cluster 0 line 0");
        CHECK(qw_pdf_view_text_cluster_line(snap, 25u) == 0u,
              "s03_equiv cluster 25 line 0");
        CHECK(qw_pdf_view_text_cluster_line(snap, 26u) == 1u,
              "s03_equiv cluster 26 line 1");
        CHECK(qw_pdf_view_text_cluster_line(snap, 234u) == (size_t)-1,
              "s03_equiv out-of-range cluster line");
        CHECK(qw_pdf_view_text_line_cluster(snap, 0u, 0u) == 0u,
              "s03_equiv line 0 cluster 0");
        CHECK(qw_pdf_view_text_line_cluster(snap, 0u, 25u) == 25u,
              "s03_equiv line 0 cluster 25");
        CHECK(qw_pdf_view_text_line_cluster(snap, 1u, 0u) == 26u,
              "s03_equiv line 1 cluster 0");
        CHECK(qw_pdf_view_text_line_cluster(snap, 1u, 26u) ==
                  QW_PDF_LAYOUT_NO_INDEX,
              "s03_equiv line cluster OOR");
        CHECK(qw_pdf_view_text_image_count(snap) == 0u,
              "s03_equiv snapshot images 0");
        CHECK(qw_pdf_view_text_image(snap, 0u) == NULL,
              "s03_equiv image 0 is NULL");
        qw_pdf_view_page_text_snapshot_free(snap);
    }

    /* Flags are accepted uniformly; the semantic path is identical. */
    snap = NULL;
    CHECK(qw_pdf_view_page_text_snapshot(
              doc, 0u, QW_PDF_TEXT_SKIP_GLYPH_IMAGES, &snap, &error) ==
              QW_STATUS_OK,
          "s03_equiv SKIP flag accepted");
    if (snap != NULL) {
        qw_pdf_view_text_snapshot_info(snap, &info);
        CHECK(info.line_count == 9u && info.char_count == 234u &&
                  info.synthetic_glyph_image_count == 0u,
              "s03_equiv SKIP flag same semantic result");
        qw_pdf_view_page_text_snapshot_free(snap);
    }

    /* Legacy qw_pdf_view_page_text is unchanged: 9 text runs + 234 synthetic
     * glyph images = 243 runs. This pins the pre-K4 compatibility projection;
     * T11/T12/T16 replace it when they switch the view to the snapshot. */
    {
        QwPdfViewPageText legacy;
        size_t text_runs = 0u;
        size_t image_runs = 0u;
        size_t text_chars = 0u;
        memset(&legacy, 0, sizeof(legacy));
        CHECK(qw_pdf_view_page_text(doc, 0u, &legacy) == QW_STATUS_OK,
              "s03_equiv legacy page_text");
        for (i = 0u; i < legacy.run_count; ++i) {
            if (legacy.runs[i].is_image) {
                image_runs++;
            } else if (legacy.runs[i].text != NULL) {
                text_runs++;
                text_chars += strlen(legacy.runs[i].text) / 3u;
            }
        }
        CHECK(legacy.run_count == 243u, "s03_equiv legacy 243 runs");
        CHECK(text_runs == 9u, "s03_equiv legacy 9 text runs");
        CHECK(image_runs == 234u,
              "s03_equiv legacy 234 synthetic glyph images");
        CHECK(text_chars == 234u, "s03_equiv legacy 234 chars");
        qw_pdf_view_page_text_free(&legacy);
    }
    qw_pdf_view_close(doc);
}

/* ----------------------------------------------------------- mixed page --- */

static void test_mixed_image_and_type3(void) {
    QwPdfViewDoc *doc = open_fixture("t08_mixed.pdf");
    QwPdfViewTextSnapshot *snap = NULL;
    QwPdfViewTextSnapshotInfo info;
    QwError error;
    static const unsigned char smask[32] = {
        0, 32, 64, 96, 128, 160, 192, 255, 255, 224, 192, 160,
        128, 96, 64, 32, 16, 48, 80, 112, 144, 176, 208, 240,
        240, 208, 176, 144, 112, 80, 48, 16};

    CHECK(doc != NULL, "mixed opens");
    if (doc == NULL) return;
    qw_error_clear(&error);
    CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 0u, &snap, &error) ==
              QW_STATUS_OK,
          "mixed semantic snapshot");
    if (snap != NULL) {
        const QwPdfViewTextLine *line;
        const QwPdfSemanticImage *image;
        CHECK(qw_pdf_view_text_snapshot_info(snap, &info) == QW_STATUS_OK,
              "mixed info");
        CHECK(info.line_count == 2u, "mixed 2 visual lines");
        CHECK(info.cluster_count == 14u, "mixed 14 clusters");
        CHECK(info.char_count == 14u, "mixed 14 chars");
        CHECK(info.glyph_count == 13u, "mixed 13 glyphs (1 blank)");
        CHECK(info.blank_cluster_count == 1u, "mixed 1 blank cluster");
        CHECK(info.glyphless_cluster_count == 1u, "mixed 1 glyphless");
        CHECK(info.type3_cluster_count == 3u, "mixed 3 Type3 clusters");
        CHECK(info.real_image_count == 1u, "mixed 1 real image");
        CHECK(info.xobject_image_count == 1u, "mixed 1 XObject image");
        CHECK(info.form_image_count == 0u, "mixed 0 Form images");
        CHECK(info.smask_image_count == 1u, "mixed 1 SMask image");
        CHECK(info.synthetic_glyph_image_count == 0u,
              "mixed 0 synthetic glyph images");
        CHECK(info.diagnostic_count == 0u, "mixed 0 diagnostics");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_REAL_IMAGES) != 0u,
              "mixed HAS_REAL_IMAGES");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_SOFT_MASK_IMAGES) != 0u,
              "mixed HAS_SOFT_MASK_IMAGES");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_TYPE3_TEXT) != 0u,
              "mixed HAS_TYPE3_TEXT");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_GLYPHLESS_TEXT) != 0u,
              "mixed HAS_GLYPHLESS_TEXT");

        line = qw_pdf_view_text_line(snap, 0u);
        CHECK(line != NULL && line->text != NULL &&
                  strcmp(line->text, "Report 2026") == 0,
              "mixed line 0 text");
        CHECK(line != NULL && line->char_count == 11u &&
                  line->visible_count == 10u && line->blank_count == 1u &&
                  line->char_quad_count == 10u,
              "mixed line 0 counts");
        CHECK(line != NULL && near(line->origin_x, 10.0, 0.01) &&
                  near(line->origin_y, 70.0, 0.01) &&
                  near(line->bbox.x0, 10.0, 0.01) &&
                  near(line->bbox.x1, 70.533, 0.02),
              "mixed line 0 geometry");
        line = qw_pdf_view_text_line(snap, 1u);
        CHECK(line != NULL && line->text != NULL &&
                  strcmp(line->text, "ABC") == 0,
              "mixed line 1 text");
        CHECK(line != NULL && line->type3_count == 3u &&
                  line->char_count == 3u && line->visible_count == 3u,
              "mixed line 1 Type3 counts");
        CHECK(line != NULL && near(line->origin_x, 10.0, 0.01) &&
                  near(line->origin_y, 40.0, 0.01) &&
                  near(line->bbox.x0, 10.0, 0.01) &&
                  near(line->bbox.x1, 46.0, 0.01),
              "mixed line 1 geometry");

        image = qw_pdf_view_text_image(snap, 0u);
        CHECK(image != NULL, "mixed image[0] present");
        if (image != NULL) {
            CHECK(image->kind == QW_PDF_SEMANTIC_IMAGE_XOBJECT,
                  "mixed image[0] XObject");
            CHECK(image->object_number == 8 && image->generation == 0,
                  "mixed image[0] object identity");
            CHECK(image->resource_name != NULL &&
                      strcmp(image->resource_name, "Im0") == 0,
                  "mixed image[0] resource name");
            CHECK(image->paint_index == 0u && image->occurrence == 0u,
                  "mixed image[0] paint/occurrence");
            CHECK(image->scope_depth == 0u &&
                      image->scope_kind == QW_PDF_LAYOUT_SCOPE_PAGE_CONTENT,
                  "mixed image[0] page scope");
            CHECK(rect_near(image->bbox, 120.0, 20.0, 136.0, 28.0, 1e-6),
                  "mixed image[0] placement bbox");
            CHECK(near(image->ctm.a, 16.0, 1e-6) &&
                      near(image->ctm.d, 8.0, 1e-6) &&
                      near(image->ctm.e, 120.0, 1e-6) &&
                      near(image->ctm.f, 20.0, 1e-6),
                  "mixed image[0] CTM");
            CHECK(image->pixel_width == 8u && image->pixel_height == 4u &&
                      image->bits_per_component == 8u &&
                      image->color_components == 3u,
                  "mixed image[0] pixel format");
            CHECK(image->has_smask == 1 && image->smask_object_number == 9,
                  "mixed image[0] SMask identity");
            CHECK(near(image->fill_alpha, 0.5, 1e-6) &&
                      near(image->stroke_alpha, 0.25, 1e-6),
                  "mixed image[0] ExtGState alpha");
            CHECK(image->blend_mode != NULL &&
                      strcmp(image->blend_mode, "Multiply") == 0,
                  "mixed image[0] blend mode");
            CHECK(image->has_oc == 0 && image->oc_visible == 1,
                  "mixed image[0] OC default");
            CHECK((image->flags & QW_PDF_SEMANTIC_IMAGE_FLAG_SOFT_MASK) != 0u,
                  "mixed image[0] soft mask flag");
        }
        CHECK(qw_pdf_view_text_image(snap, 1u) == NULL,
              "mixed image[1] OOR NULL");
        qw_pdf_view_page_text_snapshot_free(snap);
    }

    /* Legacy fidelity view path unchanged: 2 text + 4 image runs (3 synthetic
     * Type3 + 1 real). */
    {
        QwPdfViewPageText legacy;
        size_t text_runs = 0u;
        size_t real_runs = 0u;
        size_t synthetic_runs = 0u;
        size_t i;
        memset(&legacy, 0, sizeof(legacy));
        CHECK(qw_pdf_view_page_text(doc, 0u, &legacy) == QW_STATUS_OK,
              "mixed legacy page_text");
        for (i = 0u; i < legacy.run_count; ++i) {
            if (!legacy.runs[i].is_image) {
                if (legacy.runs[i].text != NULL) text_runs++;
            } else if (box_near(legacy.runs[i].bbox, 120.0, 20.0, 136.0, 28.0,
                                0.01)) {
                real_runs++;
            } else {
                synthetic_runs++;
            }
        }
        CHECK(legacy.run_count == 6u, "mixed legacy 6 runs");
        CHECK(text_runs == 2u, "mixed legacy 2 text runs");
        CHECK(real_runs == 1u, "mixed legacy real image run kept");
        CHECK(synthetic_runs == 3u, "mixed legacy 3 synthetic glyph images");
        qw_pdf_view_page_text_free(&legacy);
    }

    /* Fidelity image API preserves the real image identity and SMask bytes. */
    {
        QwPdfViewPageImages images;
        memset(&images, 0, sizeof(images));
        CHECK(qw_pdf_view_page_images(doc, 0u, &images) == QW_STATUS_OK,
              "mixed page_images");
        CHECK(images.count == 1u, "mixed page_images count");
        if (images.count == 1u) {
            CHECK(images.items[0].name != NULL &&
                      strcmp(images.items[0].name, "Im0") == 0,
                  "mixed page_images name");
            CHECK(images.items[0].width == 8u && images.items[0].height == 4u,
                  "mixed page_images dimensions");
            CHECK(images.items[0].mask != NULL &&
                      images.items[0].mask_size == 32u &&
                      images.items[0].mask_width == 8u &&
                      images.items[0].mask_height == 4u,
                  "mixed page_images SMask preserved");
            CHECK(images.items[0].mask != NULL &&
                      memcmp(images.items[0].mask, smask, 32u) == 0,
                  "mixed page_images SMask bytes");
        }
        qw_pdf_view_page_images_free(&images);
    }
    qw_pdf_view_close(doc);
}

/* -------------------------------------------------------- Form real image --- */

static void test_form_image(void) {
    QwPdfViewDoc *doc = open_fixture("t08_form_image.pdf");
    QwPdfViewTextSnapshot *snap = NULL;
    QwPdfViewTextSnapshotInfo info;
    QwError error;

    CHECK(doc != NULL, "form_image opens");
    if (doc == NULL) return;
    qw_error_clear(&error);
    CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 0u, &snap, &error) ==
              QW_STATUS_OK,
          "form_image semantic snapshot");
    if (snap != NULL) {
        const QwPdfViewTextLine *line;
        const QwPdfSemanticImage *image;
        qw_pdf_view_text_snapshot_info(snap, &info);
        CHECK(info.line_count == 1u, "form_image 1 line");
        CHECK(info.cluster_count == 4u && info.char_count == 4u,
              "form_image 4 chars");
        CHECK(info.real_image_count == 1u && info.xobject_image_count == 1u &&
                  info.form_image_count == 1u,
              "form_image 1 Form image");
        CHECK(info.synthetic_glyph_image_count == 0u,
              "form_image 0 synthetic");
        CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_FORM_IMAGES) != 0u,
              "form_image HAS_FORM_IMAGES");
        line = qw_pdf_view_text_line(snap, 0u);
        CHECK(line != NULL && line->text != NULL &&
                  strcmp(line->text, "FORM") == 0,
              "form_image page text");
        image = qw_pdf_view_text_image(snap, 0u);
        CHECK(image != NULL, "form_image image present");
        if (image != NULL) {
            CHECK(image->kind == QW_PDF_SEMANTIC_IMAGE_XOBJECT,
                  "form_image XObject");
            CHECK(image->object_number == 6 && image->generation == 0 &&
                      image->resource_name != NULL &&
                      strcmp(image->resource_name, "Im1") == 0,
                  "form_image object identity");
            CHECK(image->scope_depth == 1u &&
                      image->scope_kind ==
                          QW_PDF_LAYOUT_SCOPE_FORM_XOBJECT &&
                      image->scope_object_number == 5 &&
                      image->scope_name != NULL &&
                      strcmp(image->scope_name, "Fm0") == 0,
                  "form_image Form scope identity");
            CHECK((image->flags &
                   QW_PDF_SEMANTIC_IMAGE_FLAG_FORM_SCOPE) != 0u,
                  "form_image FORM_SCOPE flag");
            CHECK(rect_near(image->bbox, 55.0, 65.0, 75.0, 81.0, 1e-6),
                  "form_image transformed placement");
            CHECK(near(image->fill_alpha, 0.75, 1e-6) &&
                      near(image->stroke_alpha, 0.5, 1e-6) &&
                      image->blend_mode != NULL &&
                      strcmp(image->blend_mode, "Normal") == 0,
                  "form_image Form ExtGState alpha");
            CHECK(image->pixel_width == 4u && image->pixel_height == 2u,
                  "form_image pixel size");
        }
        qw_pdf_view_page_text_snapshot_free(snap);
    }

    /* Fidelity projection now includes the Form real image (and still keeps
     * Form text out, which existing content-flags tests rely on). */
    {
        QwPdfViewPageText legacy;
        size_t image_runs = 0u;
        size_t text_runs = 0u;
        size_t i;
        memset(&legacy, 0, sizeof(legacy));
        CHECK(qw_pdf_view_page_text(doc, 0u, &legacy) == QW_STATUS_OK,
              "form_image legacy page_text");
        for (i = 0u; i < legacy.run_count; ++i) {
            if (legacy.runs[i].is_image) {
                CHECK(box_near(legacy.runs[i].bbox, 55.0, 65.0, 75.0, 81.0,
                               0.01),
                      "form_image legacy image bbox");
                CHECK(legacy.runs[i].image_width == 4u &&
                          legacy.runs[i].image_height == 2u,
                      "form_image legacy image pixel size");
                image_runs++;
            } else if (legacy.runs[i].text != NULL) {
                text_runs++;
            }
        }
        CHECK(text_runs == 1u && image_runs == 1u,
              "form_image legacy 1 text + 1 real image");
        qw_pdf_view_page_text_free(&legacy);
    }
    /* View page_images is page-level only; the Form image is exposed through
     * the semantic inventory above (T11 display list consumes it). */
    {
        QwPdfViewPageImages images;
        memset(&images, 0, sizeof(images));
        CHECK(qw_pdf_view_page_images(doc, 0u, &images) == QW_STATUS_OK,
              "form_image page_images");
        CHECK(images.count == 0u, "form_image page_images is page-level only");
        qw_pdf_view_page_images_free(&images);
    }
    qw_pdf_view_close(doc);
}

/* --------------------------------------------------- scan pages and OCR --- */

static void test_scan_pages(void) {
    QwPdfViewDoc *doc = open_fixture("t08_scan_only.pdf");
    QwPdfViewTextSnapshot *snap = NULL;
    QwPdfViewTextSnapshotInfo info;
    QwError error;

    CHECK(doc != NULL, "scan_only opens");
    if (doc != NULL) {
        qw_error_clear(&error);
        CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 0u, &snap, &error) ==
                  QW_STATUS_OK,
              "scan_only semantic snapshot");
        if (snap != NULL) {
            const QwPdfSemanticImage *image;
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.line_count == 0u, "scan_only 0 lines");
            CHECK(info.cluster_count == 0u && info.char_count == 0u,
                  "scan_only 0 text");
            CHECK(info.real_image_count == 1u &&
                      info.xobject_image_count == 1u,
                  "scan_only 1 real image");
            CHECK(qw_pdf_view_text_layout(snap) == NULL,
                  "scan_only layout is NULL");
            CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_REAL_IMAGES) != 0u,
                  "scan_only HAS_REAL_IMAGES");
            CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_SCAN_ONLY) != 0u,
                  "scan_only SCAN_ONLY");
            CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_TEXT) == 0u,
                  "scan_only no text flag");
            CHECK(qw_pdf_view_text_line(snap, 0u) == NULL,
                  "scan_only line 0 NULL");
            image = qw_pdf_view_text_image(snap, 0u);
            CHECK(image != NULL, "scan_only image present");
            if (image != NULL) {
                CHECK(image->object_number == 5 &&
                          image->resource_name != NULL &&
                          strcmp(image->resource_name, "Im0") == 0,
                      "scan_only image identity");
                CHECK(rect_near(image->bbox, 10.0, 50.0, 30.0, 60.0, 1e-6),
                      "scan_only image placement");
                CHECK(image->pixel_width == 20u && image->pixel_height == 10u,
                      "scan_only image size");
            }
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        {
            QwPdfViewPageText legacy;
            memset(&legacy, 0, sizeof(legacy));
            CHECK(qw_pdf_view_page_text(doc, 0u, &legacy) == QW_STATUS_OK,
                  "scan_only legacy page_text");
            CHECK(legacy.run_count == 1u && legacy.runs[0].is_image,
                  "scan_only legacy keeps the real image");
            qw_pdf_view_page_text_free(&legacy);
        }
        qw_pdf_view_close(doc);
    }

    doc = open_fixture("t08_scan_ocr.pdf");
    snap = NULL;
    CHECK(doc != NULL, "scan_ocr opens");
    if (doc != NULL) {
        qw_error_clear(&error);
        CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 0u, &snap, &error) ==
                  QW_STATUS_OK,
              "scan_ocr semantic snapshot");
        if (snap != NULL) {
            const QwPdfViewTextLine *line;
            const QwPdfSemanticImage *image;
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.line_count == 1u, "scan_ocr 1 line");
            CHECK(info.cluster_count == 10u && info.char_count == 10u &&
                      info.glyph_count == 9u,
                  "scan_ocr 10 chars / 9 glyphs");
            CHECK(info.invisible_cluster_count == 9u &&
                      info.blank_cluster_count == 1u &&
                      info.glyphless_cluster_count == 1u,
                  "scan_ocr hidden OCR counts (Tr 3 + space)");
            CHECK(info.real_image_count == 1u,
                  "scan_ocr real image not dropped");
            CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_INVISIBLE_TEXT) != 0u,
                  "scan_ocr HAS_INVISIBLE_TEXT");
            CHECK((info.flags &
                   QW_PDF_VIEW_TEXT_FLAG_HAS_VISIBLE_TEXT) == 0u,
                  "scan_ocr no visible text");
            CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_REAL_IMAGES) != 0u,
                  "scan_ocr HAS_REAL_IMAGES");
            line = qw_pdf_view_text_line(snap, 0u);
            CHECK(line != NULL && line->text != NULL &&
                      strcmp(line->text, "SCANNED 42") == 0,
                  "scan_ocr hidden text searchable in line");
            CHECK(line != NULL && line->invisible_count == 9u &&
                      line->blank_count == 1u && line->visible_count == 0u,
                  "scan_ocr line visibility counts");
            image = qw_pdf_view_text_image(snap, 0u);
            CHECK(image != NULL && image->object_number == 5 &&
                      image->resource_name != NULL &&
                      strcmp(image->resource_name, "Im0") == 0 &&
                      rect_near(image->bbox, 10.0, 50.0, 30.0, 60.0, 1e-6) &&
                      image->pixel_width == 20u && image->pixel_height == 10u,
                  "scan_ocr real image identity and placement");
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        {
            QwPdfViewPageText legacy;
            memset(&legacy, 0, sizeof(legacy));
            CHECK(qw_pdf_view_page_text(doc, 0u, &legacy) == QW_STATUS_OK,
                  "scan_ocr legacy page_text");
            CHECK(legacy.run_count == 2u,
                  "scan_ocr legacy keeps 1 text + 1 real image");
            qw_pdf_view_page_text_free(&legacy);
        }
        qw_pdf_view_close(doc);
    }
}

/* ----------------------------------------------------- inline and reuse --- */

static void test_inline_and_reuse(void) {
    QwPdfViewDoc *doc = open_fixture("t08_inline_image.pdf");
    QwPdfViewTextSnapshot *snap = NULL;
    QwPdfViewTextSnapshotInfo info;
    QwError error;

    CHECK(doc != NULL, "inline opens");
    if (doc != NULL) {
        qw_error_clear(&error);
        CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 0u, &snap, &error) ==
                  QW_STATUS_OK,
              "inline semantic snapshot");
        if (snap != NULL) {
            const QwPdfSemanticImage *image;
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 0u && info.line_count == 0u,
                  "inline 0 text");
            CHECK(info.real_image_count == 1u &&
                      info.inline_image_count == 1u &&
                      info.xobject_image_count == 0u,
                  "inline 1 inline image");
            CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_SCAN_ONLY) != 0u,
                  "inline SCAN_ONLY");
            CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_INLINE_IMAGES) != 0u,
                  "inline HAS_INLINE_IMAGES");
            image = qw_pdf_view_text_image(snap, 0u);
            CHECK(image != NULL, "inline image present");
            if (image != NULL) {
                CHECK(image->kind == QW_PDF_SEMANTIC_IMAGE_INLINE,
                      "inline kind");
                CHECK(image->resource_name == NULL &&
                          image->object_number == 0,
                      "inline has no XObject identity");
                CHECK(image->inline_index == 0u &&
                          image->inline_offset == 21u,
                      "inline offset/index in page content");
                CHECK(rect_near(image->bbox, 40.0, 30.0, 60.0, 50.0, 1e-6),
                      "inline placement");
                CHECK(image->pixel_width == 2u && image->pixel_height == 2u &&
                          image->color_components == 3u &&
                          image->bits_per_component == 8u,
                      "inline pixel format");
            }
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        {
            QwPdfViewPageText legacy;
            memset(&legacy, 0, sizeof(legacy));
            CHECK(qw_pdf_view_page_text(doc, 0u, &legacy) == QW_STATUS_OK,
                  "inline legacy page_text");
            CHECK(legacy.run_count == 1u && legacy.runs[0].is_image &&
                      box_near(legacy.runs[0].bbox, 40.0, 30.0, 60.0, 50.0,
                               0.01),
                  "inline legacy image placement");
            qw_pdf_view_page_text_free(&legacy);
        }
        {
            QwPdfViewPageInlineImages inline_images;
            memset(&inline_images, 0, sizeof(inline_images));
            CHECK(qw_pdf_view_page_inline_images(doc, 0u, &inline_images) ==
                      QW_STATUS_OK,
                  "inline page_inline_images");
            CHECK(inline_images.count == 1u &&
                      inline_images.items[0].image.width == 2u &&
                      inline_images.items[0].image.height == 2u,
                  "inline page_inline_images count/size");
            qw_pdf_view_page_inline_images_free(&inline_images);
        }
        qw_pdf_view_close(doc);
    }

    doc = open_fixture("t08_image_reuse.pdf");
    snap = NULL;
    CHECK(doc != NULL, "image_reuse opens");
    if (doc != NULL) {
        qw_error_clear(&error);
        CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 0u, &snap, &error) ==
                  QW_STATUS_OK,
              "image_reuse semantic snapshot");
        if (snap != NULL) {
            const QwPdfSemanticImage *image;
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.real_image_count == 3u &&
                      info.xobject_image_count == 3u,
                  "image_reuse 3 paints of 1 XObject");
            image = qw_pdf_view_text_image(snap, 0u);
            CHECK(image != NULL && image->object_number == 5 &&
                      image->occurrence == 0u && image->paint_index == 0u &&
                      rect_near(image->bbox, 20.0, 20.0, 36.0, 28.0, 1e-6),
                  "image_reuse paint 0");
            image = qw_pdf_view_text_image(snap, 1u);
            CHECK(image != NULL && image->object_number == 5 &&
                      image->occurrence == 1u && image->paint_index == 1u &&
                      rect_near(image->bbox, 60.0, 20.0, 76.0, 28.0, 1e-6),
                  "image_reuse paint 1 share identity");
            image = qw_pdf_view_text_image(snap, 2u);
            CHECK(image != NULL && image->object_number == 5 &&
                      image->occurrence == 2u && image->paint_index == 2u &&
                      (image->flags &
                       QW_PDF_SEMANTIC_IMAGE_FLAG_FLIP_X) != 0u &&
                      rect_near(image->bbox, 74.0, 20.0, 90.0, 28.0, 1e-6),
                  "image_reuse mirrored paint 2");
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        {
            QwPdfViewPageImages images;
            memset(&images, 0, sizeof(images));
            CHECK(qw_pdf_view_page_images(doc, 0u, &images) == QW_STATUS_OK,
                  "image_reuse page_images");
            CHECK(images.count == 1u,
                  "image_reuse one XObject identity, 3 paints");
            qw_pdf_view_page_images_free(&images);
        }
        qw_pdf_view_close(doc);
    }
}

/* -------------------------------------------- glyphless / unmapped / diag --- */

static void test_glyphless_unmapped(void) {
    QwPdfViewDoc *doc = open_fixture("t08_glyphless_unmapped.pdf");
    QwPdfViewTextSnapshot *snap = NULL;
    QwPdfViewTextSnapshotInfo info;
    QwError error;
    size_t i;
    int saw_unresolved = 0;
    int saw_estimate = 0;

    CHECK(doc != NULL, "glyphless opens");
    if (doc == NULL) return;
    qw_error_clear(&error);
    CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 0u, &snap, &error) ==
              QW_STATUS_OK,
          "glyphless semantic snapshot");
    if (snap == NULL) {
        qw_pdf_view_close(doc);
        return;
    }
    qw_pdf_view_text_snapshot_info(snap, &info);
    CHECK(info.line_count == 3u, "glyphless 3 visual lines");
    CHECK(info.cluster_count == 7u, "glyphless 7 clusters");
    CHECK(info.char_count == 3u, "glyphless 3 mapped chars (spaces)");
    CHECK(info.glyph_count == 4u, "glyphless 4 glyphs");
    CHECK(info.blank_cluster_count == 3u, "glyphless 3 blank clusters");
    CHECK(info.glyphless_cluster_count == 3u, "glyphless 3 glyphless");
    CHECK(info.invisible_cluster_count == 0u,
          "glyphless no invisible clusters");
    CHECK(info.unknown_visibility_count == 2u,
          "glyphless 2 unresolved-font clusters");
    CHECK(info.unmapped_cluster_count == 4u,
          "glyphless 4 unmapped clusters");
    CHECK(info.real_image_count == 0u, "glyphless no images");
    CHECK(info.diagnostic_count >= 2u, "glyphless diagnostics copied");
    for (i = 0u; i < info.diagnostic_count; ++i) {
        const QwWarning *warning = qw_pdf_view_text_diagnostic(snap, i);
        if (warning != NULL && warning->code != NULL) {
            if (strcmp(warning->code, "pdf/text/font_unresolved") == 0) {
                saw_unresolved = 1;
            }
            if (strcmp(warning->code, "pdf/text/metric_estimate") == 0) {
                saw_estimate = 1;
            }
        }
    }
    CHECK(saw_unresolved, "glyphless font_unresolved diagnostic");
    CHECK(saw_estimate, "glyphless metric_estimate diagnostic");
    CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_GLYPHLESS_TEXT) != 0u,
          "glyphless HAS_GLYPHLESS_TEXT");
    CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_UNMAPPED_TEXT) != 0u,
          "glyphless HAS_UNMAPPED_TEXT");
    CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_UNKNOWN_VISIBILITY) != 0u,
          "glyphless HAS_UNKNOWN_VISIBILITY");
    {
        const QwPdfViewTextLine *line = qw_pdf_view_text_line(snap, 0u);
        CHECK(line != NULL && line->text != NULL &&
                  strcmp(line->text, "   ") == 0,
              "glyphless line 0 spaces");
        CHECK(line != NULL && line->blank_count == 3u &&
                  line->glyphless_count == 3u && line->visible_count == 0u &&
                  line->char_count == 3u && line->char_quad_count == 0u,
              "glyphless line 0 counts");
        line = qw_pdf_view_text_line(snap, 1u);
        CHECK(line != NULL && line->text != NULL && line->text[0] == '\0' &&
                  line->char_count == 0u && line->unmapped_count == 2u &&
                  line->visible_count == 2u && line->char_quad_count == 2u,
              "glyphless line 1 unmapped visible glyphs, no invented text");
        line = qw_pdf_view_text_line(snap, 2u);
        CHECK(line != NULL && line->text != NULL && line->text[0] == '\0' &&
                  line->char_count == 0u && line->unmapped_count == 2u &&
                  line->unknown_visibility_count == 2u &&
                  line->visible_count == 0u,
              "glyphless line 2 unresolved font");
    }
    {
        const QwPdfLayoutSnapshot *layout = qw_pdf_view_text_layout(snap);
        const QwPdfLayoutCluster *cluster;
        CHECK(layout != NULL, "glyphless layout present");
        cluster = qw_pdf_layout_cluster(layout, 0u);
        CHECK(cluster != NULL && cluster->glyph_count == 0u &&
                  cluster->visibility == QW_PDF_LAYOUT_VISIBILITY_BLANK &&
                  (cluster->flags & QW_PDF_LAYOUT_CLUSTER_FLAG_WHITESPACE) != 0u,
              "glyphless whitespace cluster is BLANK/glyphless");
        cluster = qw_pdf_layout_cluster(layout, 3u);
        CHECK(cluster != NULL && cluster->glyph_count == 1u &&
                  cluster->unicode_count == 0u &&
                  cluster->mapping_source == QW_PDF_LAYOUT_MAP_NONE &&
                  cluster->visibility == QW_PDF_LAYOUT_VISIBILITY_VISIBLE,
              "glyphless unmapped Type0 cluster keeps geometry");
        cluster = qw_pdf_layout_cluster(layout, 5u);
        CHECK(cluster != NULL && cluster->visibility ==
                                      QW_PDF_LAYOUT_VISIBILITY_UNKNOWN &&
                  cluster->unicode_count == 0u,
              "glyphless unresolved font cluster is UNKNOWN");
    }
    qw_pdf_view_page_text_snapshot_free(snap);
    qw_pdf_view_close(doc);
}

/* ------------------------------------------------------------ error paths --- */

static void test_errors(void) {
    QwPdfViewTextSnapshot *snap = (QwPdfViewTextSnapshot *)(uintptr_t)1;
    QwPdfViewTextSnapshotInfo info;
    QwError error;
    QwPdfViewDoc *doc = open_fixture("t08_scan_only.pdf");

    qw_error_clear(&error);
    CHECK(qw_pdf_view_page_text_snapshot(NULL, 0u, 0u, &snap, &error) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "NULL doc rejected");
    CHECK(snap == NULL, "failed snapshot is NULL");
    snap = NULL;
    CHECK(qw_pdf_view_page_text_snapshot(NULL, 0u, 0u, NULL, &error) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "NULL out rejected");
    CHECK(qw_pdf_view_text_snapshot_info(NULL, &info) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "info NULL snapshot rejected");
    CHECK(qw_pdf_view_text_line_count(NULL) == 0u,
          "line_count NULL snapshot");
    CHECK(qw_pdf_view_text_layout(NULL) == NULL, "layout NULL snapshot");
    CHECK(qw_pdf_view_text_image_count(NULL) == 0u, "images NULL snapshot");
    CHECK(qw_pdf_view_text_diagnostic_count(NULL) == 0u,
          "diagnostics NULL snapshot");
    qw_pdf_view_page_text_snapshot_free(NULL);
    CHECK(doc != NULL, "error fixture opens");
    if (doc != NULL) {
        qw_error_clear(&error);
        snap = (QwPdfViewTextSnapshot *)(uintptr_t)1;
        CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 2u, &snap, &error) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "unknown flag rejected");
        CHECK(snap == NULL, "bad flag leaves snapshot NULL");
        qw_error_clear(&error);
        CHECK(qw_pdf_view_page_text_snapshot(doc, 5u, 0u, &snap, &error) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "out-of-range page rejected");
        CHECK(snap == NULL, "bad page leaves snapshot NULL");
        CHECK(qw_pdf_view_text_snapshot_info(NULL, NULL) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "NULL info rejected");
        qw_pdf_view_close(doc);
    }
    {
        char path[1024];
        QwPdfViewDoc *locked = NULL;
        QwError open_error;
        fixture_path(path, sizeof(path), "../encrypted-rc4.pdf");
        qw_error_clear(&open_error);
        CHECK(qw_pdf_view_open_file(path, NULL, &locked, &open_error) ==
                  QW_STATUS_OK,
              "encrypted fixture opens");
        if (locked != NULL) {
            qw_error_clear(&error);
            snap = (QwPdfViewTextSnapshot *)(uintptr_t)1;
            CHECK(qw_pdf_view_lock_state(locked) != QW_PDF_VIEW_UNLOCKED,
                  "encrypted fixture is locked");
            CHECK(qw_pdf_view_page_text_snapshot(locked, 0u, 0u, &snap,
                                                 &error) ==
                      QW_STATUS_ERR_SECURITY,
                  "locked handle rejected");
            CHECK(snap == NULL, "locked handle leaves snapshot NULL");
            CHECK(strcmp(error.code, "pdf/locked") == 0,
                  "locked error code");
            qw_pdf_view_close(locked);
        }
    }
}

int main(void) {
    test_s03_equiv();
    test_mixed_image_and_type3();
    test_form_image();
    test_scan_pages();
    test_inline_and_reuse();
    test_glyphless_unmapped();
    test_errors();
    printf("pdf_view_semantic_test: %d checks, %d failures\n", g_checks,
           g_failures);
    if (g_failures != 0) {
        return 1;
    }
    printf("pdf_view_semantic_test: ok\n");
    return 0;
}
