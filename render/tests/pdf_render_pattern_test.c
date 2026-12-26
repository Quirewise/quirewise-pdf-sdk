/* Public producer checks. The tile resource shadows the page context. */
#include <stdio.h>
#include <string.h>
#include "quirewise/pdf_render/pdf_render.h"

static unsigned checks, failures;

static void check(int ok, const char *message) {
    ++checks;
    if (!ok) {
        ++failures;
        fprintf(stderr, "pattern: %s\n", message);
    }
}

static QwPdfViewDoc *fixture(const char *page, const char *tile, int step) {
    char pdf[4096];
    size_t pos = 0, offsets[7], xref, i;
    QwPdfViewDoc *doc = NULL;
#define PUT(...) do {                                                        \
    int n = snprintf(pdf + pos, sizeof(pdf) - pos, __VA_ARGS__);            \
    if (n < 0 || (size_t)n >= sizeof(pdf) - pos) return NULL;                \
    pos += (size_t)n;                                                       \
} while (0)
    PUT("%%PDF-1.5\n");
    offsets[1] = pos;
    PUT("1 0 obj\n<< /Type /Catalog /Pages 2 0 R "
        "/OCProperties << /OCGs [6 0 R] /D << /OFF [6 0 R] >> >> >>\nendobj\n");
    offsets[2] = pos;
    PUT("2 0 obj\n<< /Type /Pages /Count 1 /Kids [3 0 R] >>\nendobj\n");
    offsets[3] = pos;
    PUT("3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 32 24] "
        "/Resources << /Pattern << /P 5 0 R >> >> /Contents 4 0 R >>\nendobj\n");
    offsets[4] = pos;
    PUT("4 0 obj\n<< /Length %zu >>\nstream\n%s\nendstream\nendobj\n",
        strlen(page), page);
    offsets[5] = pos;
    PUT("5 0 obj\n<< /Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 "
        "/BBox [0 0 8 6] /XStep %d /YStep 6 /Matrix [1 0 0 1 2 3] "
        "/Resources << /Properties << /Hidden 6 0 R >> /Pattern << /P 5 0 R >> >> "
        "/Length %zu >>\nstream\n%s\nendstream\nendobj\n", step, strlen(tile), tile);
    offsets[6] = pos;
    PUT("6 0 obj\n<< /Type /OCG /Name (Tile layer) >>\nendobj\n");
    xref = pos;
    PUT("xref\n0 7\n0000000000 65535 f \n");
    for (i = 1; i <= 6; ++i) PUT("%010zu 00000 n \n", offsets[i]);
    PUT("trailer\n<< /Size 7 /Root 1 0 R >>\nstartxref\n%zu\n%%%%EOF\n", xref);
#undef PUT
    if (qw_pdf_view_open_memory(pdf, pos, NULL, &doc, NULL) != QW_STATUS_OK)
        return NULL;
    return doc;
}

static void verify_state(void) {
    const char *page =
        "1 0 0 1 3 2 cm 0 0 1 1 re f "
        "q /Pattern cs /P scn 1 1 3 3 re B "
        "q 0 1 0 rg 2 2 2 2 re f Q 2 2 2 2 re f "
        "/Pattern CS /P SCN 3 3 4 4 re B "
        "0 G 1 1 5 5 re B Q 0 0 6 6 re B";
    const char *tile =
        "1 0 0 rg 1 1 4 3 re f "
        "/OC /Hidden BDC /Span BMC EMC 0 0 1 rg 0 0 8 6 re f EMC";
    static const int expected[] = {-1, 0, -1, -1, 0, 0, 1, 0, -1, -1, -1};
    QwPdfViewDoc *doc = fixture(page, tile, -8);
    QwPdfDisplayList list = {0};
    size_t i, j, n = 0, last = 0;
    check(doc != NULL, "open state fixture");
    if (!doc) return;
    check(qw_pdf_render_page(doc, 0, &list) == QW_STATUS_OK, "render pattern");
    check(list.pattern_count == 2, "two independent pattern selections");
    for (i = 0; i < list.pattern_count; ++i) {
        const QwPdfRenderPattern *p = &list.patterns[i];
        const QwPdfRenderOp *ops;
        check(p->xstep == -8 && p->ystep == 6 && p->bbox[2] == 8 &&
              p->bbox[3] == 6 && p->has_matrix && p->matrix.e == 2 &&
              p->matrix.f == 3, "signed step, bbox and matrix");
        check(p->first_op >= last && p->first_op <= list.op_count &&
              p->op_count <= list.op_count - p->first_op && p->op_count == 3,
              "only visible tile ops in disjoint ranges");
        if (p->first_op > list.op_count ||
            p->op_count > list.op_count - p->first_op || p->op_count < 3) continue;
        last = p->first_op + p->op_count;
        ops = &list.ops[p->first_op];
        check(ops[0].kind == QW_PDF_RENDER_OP_SET_FILL_COLOR &&
              ops[0].data.color.r == 1 && ops[0].data.color.b == 0 &&
              ops[1].kind == QW_PDF_RENDER_OP_RECT && ops[1].ctm.e == 0 &&
              ops[1].ctm.f == 0 && ops[2].kind == QW_PDF_RENDER_OP_FILL &&
              ops[2].data.paint.pattern_index == -1,
              "tile content is local, red and solid");
    }
    for (i = 0; i < list.op_count; ++i) {
        const QwPdfRenderOp *op = &list.ops[i];
        for (j = 0; j < list.pattern_count; ++j) {
            const QwPdfRenderPattern *p = &list.patterns[j];
            if (i >= p->first_op && i - p->first_op < p->op_count) break;
        }
        if (j != list.pattern_count ||
            (op->kind != QW_PDF_RENDER_OP_FILL && op->kind != QW_PDF_RENDER_OP_STROKE))
            continue;
        check(op->ctm.e == 3 && op->ctm.f == 2, "restore page matrix");
        if (n < sizeof(expected) / sizeof(expected[0])) {
            if (op->data.paint.pattern_index != expected[n])
                fprintf(stderr, "paint %zu: got %d, expected %d\n", n,
                        op->data.paint.pattern_index, expected[n]);
            check(op->data.paint.pattern_index == expected[n],
                  "separate fill/stroke selectors and restore q/Q");
        }
        ++n;
    }
    check(n == sizeof(expected) / sizeof(expected[0]), "root paint count");
    qw_pdf_display_list_free(&list);
    qw_pdf_view_close(doc);
}

static void reject_pattern(const char *tile, int step, QwStatus expected) {
    QwPdfViewDoc *doc = fixture("q 0 0 2 2 re f /Pattern cs /P scn 0 0 8 6 re f Q",
                               tile, step);
    QwPdfDisplayList list = {0};
    check(doc != NULL, "open invalid pattern fixture");
    if (!doc) return;
    check(qw_pdf_render_page(doc, 0, &list) == expected,
          "invalid tiling or pattern recursion rejects the page");
    check(!list.ops && !list.patterns && !list.op_count && !list.pattern_count,
          "no partial list on failure");
    qw_pdf_display_list_free(&list);
    qw_pdf_view_close(doc);
}

int main(void) {
    verify_state();
    reject_pattern("Q 0 0 8 6 re f", 8, QW_STATUS_ERR_UNSUPPORTED);
    reject_pattern("q 0 0 8 6 re f", 8, QW_STATUS_ERR_UNSUPPORTED);
    reject_pattern("0 0 8 6 re f", 0, QW_STATUS_ERR_UNSUPPORTED);
    reject_pattern("/Pattern cs /P scn 0 0 8 6 re f", 8,
                   QW_STATUS_ERR_RESOURCE_LIMIT);
    printf("pdf_render_pattern_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
