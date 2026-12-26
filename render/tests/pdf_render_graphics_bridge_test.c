/*
 * Public PDF-render -> independent Graphics display-list output.
 *
 * This test uses only installed public headers: the core PDF op stream is
 * translated through qw_pdf_display_list_to_graphics() (and the page-level
 * qw_pdf_render_page_to_graphics()) into Quirewise::Graphics. It verifies that
 * resolved paint state, transforms, paths, clips and shared image resources
 * cross the boundary without exposing any PDF/view pointer or PDF-specific
 * command to the Graphics list. The same public adapter backs the optional
 * Raster Graphics route (which passes borrow_images=1); decode/replay remains
 * in Raster, not in Render.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf_render/pdf_render_graphics.h"

static int checks;
static int failures;

#define CHECK(condition, message)                                                \
    do {                                                                         \
        ++checks;                                                                \
        if (!(condition)) {                                                      \
            ++failures;                                                          \
            fprintf(stderr, "pdf_render_graphics_bridge_test: %s\n", message);  \
        }                                                                        \
    } while (0)

/* Use the same internal adapter as the optional Raster Graphics route.
 * COPY policy exercises Graphics-owned deep copies in this bridge test. */
static QwStatus pdf_display_list_to_graphics(const QwPdfDisplayList *pdf,
                                             QgrDisplayList **out_graphics) {
    return qw_pdf_display_list_to_graphics(pdf, 0, out_graphics);
}

static QwPdfRenderOp *add_op(QwPdfDisplayList *pdf, uint32_t kind,
                             QwPdfRenderMatrix ctm) {
    QwPdfRenderOp *op = &pdf->ops[pdf->op_count++];
    memset(op, 0, sizeof(*op));
    op->kind = kind;
    op->size = (uint32_t)sizeof(*op);
    op->ctm = ctm;
    return op;
}

static QwPdfRenderMatrix matrix(double a, double b, double c, double d,
                                double e, double f) {
    QwPdfRenderMatrix result;
    result.a = a;
    result.b = b;
    result.c = c;
    result.d = d;
    result.e = e;
    result.f = f;
    return result;
}

static void test_bridge_translates_supported_subset(void) {
    QwPdfRenderOp ops[160];
    QwPdfRenderImageEntry images[2];
    QwPdfDisplayList pdf;
    QgrDisplayList *graphics = NULL;
    uint8_t data0[16];
    uint8_t data1[16];
    uint8_t mask[4] = {4u, 3u, 2u, 1u};
    QwPdfRenderMatrix page = matrix(1, 0, 0, 1, 0, 0);
    QwPdfRenderMatrix m2 = matrix(0, 1, -1, 0, 3, 4);
    QwPdfRenderMatrix m3 = matrix(2, 0, 0, 2, 6, 8);
    QwPdfRenderMatrix m4 = matrix(4, 0, 0, 4, 0, 0);
    QwPdfRenderOp *op;
    size_t i;
    int draw0 = 0, draw1 = 0, saw_clip = 0, saw_stroke = 0, saw_fill = 0;
    int bad_alpha = 0, bad_blend = 0;

    memset(&pdf, 0, sizeof(pdf));
    memset(images, 0, sizeof(images));
    for (i = 0u; i < sizeof(data0); ++i) {
        data0[i] = (uint8_t)(i + 1u);
        data1[i] = (uint8_t)(i + 33u);
    }
    images[0].data = data0;
    images[0].size = sizeof(data0);
    images[0].media_type = "application/octet-stream";
    images[0].width = 2u;
    images[0].height = 2u;
    images[0].bits_per_component = 8;
    images[0].color_components = 4;
    images[0].mask = mask;
    images[0].mask_size = sizeof(mask);
    images[0].mask_width = 2u;
    images[0].mask_height = 2u;
    images[1].data = data1;
    images[1].size = sizeof(data1);
    images[1].media_type = "image/jpeg";
    images[1].width = 2u;
    images[1].height = 2u;
    images[1].bits_per_component = 8;
    images[1].color_components = 3;
    pdf.ops = ops;
    pdf.images = images;
    pdf.image_count = 2u;

    op = add_op(&pdf, QW_PDF_RENDER_OP_SET_FILL_COLOR, page);
    op->data.color.r = 0.25;
    op->data.color.g = 0.5;
    op->data.color.b = 0.75;
    op = add_op(&pdf, QW_PDF_RENDER_OP_SET_FILL_ALPHA, page);
    op->data.alpha.alpha = 0.5;
    op = add_op(&pdf, QW_PDF_RENDER_OP_SET_BLEND_MODE, page);
    op->data.blend.mode = QW_PDF_BLEND_MULTIPLY;
    op = add_op(&pdf, QW_PDF_RENDER_OP_RECT, m2);
    op->data.rect.x = 1.0;
    op->data.rect.y = 2.0;
    op->data.rect.width = 3.0;
    op->data.rect.height = 4.0;
    add_op(&pdf, QW_PDF_RENDER_OP_FILL, m2)->data.paint.rule =
        QW_PDF_FILL_RULE_EVEN_ODD;
    pdf.ops[pdf.op_count - 1u].data.paint.pattern_index = -1;
    add_op(&pdf, QW_PDF_RENDER_OP_SAVE, page);
    op = add_op(&pdf, QW_PDF_RENDER_OP_SET_BLEND_MODE, page);
    op->data.blend.mode = QW_PDF_BLEND_LUMINOSITY;
    op = add_op(&pdf, QW_PDF_RENDER_OP_SET_STROKE_COLOR, page);
    op->data.color.r = 0.1;
    op->data.color.g = 0.2;
    op->data.color.b = 0.3;
    add_op(&pdf, QW_PDF_RENDER_OP_SET_LINE_WIDTH, page)->data.line.width = 2.5;
    op = add_op(&pdf, QW_PDF_RENDER_OP_SET_STROKE_ALPHA, page);
    op->data.alpha.alpha = 0.75;
    add_op(&pdf, QW_PDF_RENDER_OP_MOVE_TO, m3)->data.point.x = 0.0;
    pdf.ops[pdf.op_count - 1u].data.point.y = 0.0;
    add_op(&pdf, QW_PDF_RENDER_OP_LINE_TO, m3)->data.point.x = 5.0;
    pdf.ops[pdf.op_count - 1u].data.point.y = 1.0;
    add_op(&pdf, QW_PDF_RENDER_OP_STROKE, m3)->data.paint.pattern_index = -1;
    add_op(&pdf, QW_PDF_RENDER_OP_RESTORE, page);
    add_op(&pdf, QW_PDF_RENDER_OP_MOVE_TO, page)->data.point.x = 0.0;
    pdf.ops[pdf.op_count - 1u].data.point.y = 0.0;
    add_op(&pdf, QW_PDF_RENDER_OP_LINE_TO, page)->data.point.x = 9.0;
    pdf.ops[pdf.op_count - 1u].data.point.y = 9.0;
    add_op(&pdf, QW_PDF_RENDER_OP_CLIP, page)->data.paint.rule =
        QW_PDF_FILL_RULE_NONZERO;
    add_op(&pdf, QW_PDF_RENDER_OP_END_PATH, page);
    for (i = 0u; i < 100u; ++i) {
        op = add_op(&pdf, QW_PDF_RENDER_OP_IMAGE, m4);
        op->data.image.image_index = 0u;
        op->data.image.width = 1.0;
        op->data.image.height = 1.0;
    }
    op = add_op(&pdf, QW_PDF_RENDER_OP_IMAGE, page);
    op->data.image.image_index = 1u;
    op->data.image.width = 1.0;
    op->data.image.height = 1.0;
    CHECK(pdf.op_count == 119u, "bridge input op count is exact");
    CHECK(pdf_display_list_to_graphics(&pdf, &graphics) == QW_STATUS_OK &&
              graphics != NULL && qgr_display_list_is_finished(graphics),
          "supported PDF subset converts to a finished Graphics list");
    if (graphics == NULL) return;
    CHECK(qgr_display_list_image_count(graphics) == 2u,
          "image resources are mapped by explicit PDF entry identity");
    CHECK(qgr_display_list_command_count(graphics) == 112u,
          "resolved commands exclude SET ops and keep SAVE/RESTORE scope markers");
    CHECK(qgr_display_list_image_at(graphics, 0u) != NULL &&
              qgr_display_list_image_at(graphics, 0u)->data != data0 &&
              memcmp(qgr_display_list_image_at(graphics, 0u)->data, data0,
                     sizeof(data0)) == 0 &&
              qgr_display_list_image_at(graphics, 0u)->mask != NULL &&
              qgr_display_list_image_at(graphics, 0u)->mask[0] == 4u,
          "Graphics owns a deep copy of image data and mask");
    CHECK(qgr_display_list_image_at(graphics, 1u) != NULL &&
              strcmp(qgr_display_list_image_at(graphics, 1u)->media_type,
                     "image/jpeg") == 0 &&
              qgr_display_list_image_at(graphics, 1u)->data !=
                  qgr_display_list_image_at(graphics, 0u)->data,
          "distinct PDF image entries stay distinct resources");
    for (i = 0u; i < qgr_display_list_command_count(graphics); ++i) {
        const QgrDisplayCommand *command =
            qgr_display_list_command_at(graphics, i);
        if (command->kind == QGR_COMMAND_FILL) {
            saw_fill = 1;
            CHECK(command->data.fill.rule == QGR_FILL_RULE_EVEN_ODD &&
                      command->data.fill.r == 0.25 &&
                      command->data.fill.g == 0.5 &&
                      command->data.fill.b == 0.75 &&
                      command->data.fill.alpha == 0.5 &&
                      command->data.fill.blend_mode == QGR_BLEND_MULTIPLY &&
                      command->matrix.a == 0.0 && command->matrix.b == 1.0 &&
                      command->matrix.c == -1.0 && command->matrix.d == 0.0 &&
                      command->matrix.e == 3.0 && command->matrix.f == 4.0,
                  "fill resolves color, alpha, rule and matrix");
        } else if (command->kind == QGR_COMMAND_STROKE) {
            saw_stroke = 1;
            CHECK(command->data.stroke.width == 2.5 &&
                      command->data.stroke.alpha == 0.75 &&
                      command->data.stroke.blend_mode ==
                          QGR_BLEND_LUMINOSITY &&
                      command->matrix.e == 6.0 && command->matrix.a == 2.0,
                  "stroke resolves width, alpha and matrix");
        } else if (command->kind == QGR_COMMAND_CLIP) {
            saw_clip = 1;
            CHECK(command->data.clip.rule == QGR_FILL_RULE_NONZERO,
                  "clip resolves rule");
        } else if (command->kind == QGR_COMMAND_DRAW_IMAGE) {
            if (command->data.image.image_index == 0u) ++draw0;
            if (command->data.image.image_index == 1u) ++draw1;
            if (command->data.image.alpha != 0.5) bad_alpha = 1;
            if (command->data.image.blend_mode != QGR_BLEND_MULTIPLY)
                bad_blend = 1;
        }
    }
    CHECK(saw_fill && saw_stroke && saw_clip, "path paint and clip commands exist");
    CHECK(draw0 == 100 && draw1 == 1,
          "100 repeated PDF image draws reference one shared Graphics resource");
    CHECK(!bad_alpha, "restored fill alpha resolves on image commands");
    CHECK(!bad_blend, "restored blend mode resolves on image commands");
    qgr_display_list_destroy(graphics);
}

static void test_bridge_borrows_or_copies_paint_resources(void) {
    QwPdfRenderOp ops[2];
    QwPdfRenderStop stops[2];
    QwPdfRenderMeshVertex vertices[3];
    QwPdfRenderMeshTriangle triangle;
    QwPdfRenderRamp ramp;
    QwPdfDisplayList pdf;
    QgrDisplayList *copied = NULL;
    QgrDisplayList *borrowed = NULL;
    QgrResourceUsage usage;
    QwPdfRenderMatrix identity = matrix(1, 0, 0, 1, 0, 0);
    QwPdfRenderOp *op;

    memset(&pdf, 0, sizeof(pdf));
    memset(&ramp, 0, sizeof(ramp));
    stops[0].t = 0.0;
    stops[0].r = 1.0;
    stops[0].g = 0.0;
    stops[0].b = 0.0;
    stops[1].t = 1.0;
    stops[1].r = 0.0;
    stops[1].g = 0.0;
    stops[1].b = 1.0;
    ramp.first_stop = 0u;
    ramp.stop_count = 2u;
    memset(vertices, 0, sizeof(vertices));
    vertices[0].x = 0.0;
    vertices[0].y = 0.0;
    vertices[0].r = 1.0;
    vertices[1].x = 4.0;
    vertices[1].g = 1.0;
    vertices[2].y = 4.0;
    vertices[2].b = 1.0;
    triangle.v0 = 0u;
    triangle.v1 = 1u;
    triangle.v2 = 2u;
    pdf.ops = ops;
    pdf.ramps = &ramp;
    pdf.ramp_count = 1u;
    pdf.stops = stops;
    pdf.stop_count = 2u;
    pdf.mesh_vertices = vertices;
    pdf.mesh_vertex_count = 3u;
    pdf.mesh_triangles = &triangle;
    pdf.mesh_triangle_count = 1u;
    op = add_op(&pdf, QW_PDF_RENDER_OP_SHADING_AXIAL, identity);
    op->data.shading.x1 = 10.0;
    op->data.shading.r0 = 1.0;
    op->data.shading.b1 = 1.0;
    op->data.shading.exponent = 1.0;
    op->data.shading.ramp_index = 0u;
    op = add_op(&pdf, QW_PDF_RENDER_OP_MESH_GOURAUD, identity);
    op->data.mesh.first_vertex = 0u;
    op->data.mesh.vertex_count = 3u;
    op->data.mesh.first_triangle = 0u;
    op->data.mesh.triangle_count = 1u;
    CHECK(pdf_display_list_to_graphics(&pdf, &copied) == QW_STATUS_OK &&
              copied != NULL &&
              qw_pdf_display_list_to_graphics(&pdf, 1, &borrowed) ==
                  QW_STATUS_OK &&
              borrowed != NULL &&
              qgr_display_list_gradient_count(copied) == 1u &&
              qgr_display_list_mesh_count(copied) == 1u &&
              qgr_display_list_gradient_count(borrowed) == 1u &&
              qgr_display_list_mesh_count(borrowed) == 1u,
          "copy and borrow policies both translate gradient and mesh resources");
    if (copied == NULL || borrowed == NULL) {
        qgr_display_list_destroy(copied);
        qgr_display_list_destroy(borrowed);
        return;
    }
    CHECK(qgr_display_list_gradient_at(copied, 0u)->stops !=
                  (const QgrGradientStop *)(const void *)stops &&
              qgr_display_list_mesh_at(copied, 0u)->vertices !=
                  (const QgrGouraudVertex *)(const void *)vertices &&
              qgr_display_list_mesh_at(copied, 0u)->triangles !=
                  (const QgrMeshTriangle *)(const void *)&triangle,
          "copy policy owns distinct stop and mesh arrays");
    CHECK(qgr_display_list_gradient_at(borrowed, 0u)->stops ==
                  (const QgrGradientStop *)(const void *)stops &&
              qgr_display_list_mesh_at(borrowed, 0u)->vertices ==
                  (const QgrGouraudVertex *)(const void *)vertices &&
              qgr_display_list_mesh_at(borrowed, 0u)->triangles ==
                  (const QgrMeshTriangle *)(const void *)&triangle,
          "borrow policy reuses PDF stop, vertex and triangle arrays");
    memset(&usage, 0, sizeof(usage));
    usage.struct_size = sizeof(usage);
    CHECK(qgr_display_list_resource_usage(copied, &usage) == QGR_STATUS_OK &&
              usage.gradient_bytes == 2u * sizeof(QgrGradientStop) &&
              usage.mesh_bytes ==
                  3u * sizeof(QgrGouraudVertex) + sizeof(QgrMeshTriangle) &&
              usage.total_bytes == usage.gradient_bytes + usage.mesh_bytes,
          "copy policy accounts owned gradient and mesh payload bytes");
    CHECK(qgr_display_list_resource_usage(borrowed, &usage) ==
                  QGR_STATUS_OK &&
              usage.gradient_count == 1u && usage.mesh_count == 1u &&
              usage.gradient_bytes == 0u && usage.mesh_bytes == 0u &&
              usage.total_bytes == 0u,
          "borrow policy counts paint resources with zero owned payload bytes");
    stops[0].r = 0.25;
    vertices[0].g = 0.5;
    CHECK(qgr_display_list_gradient_at(borrowed, 0u)->stops[0].r == 0.25 &&
              qgr_display_list_mesh_at(borrowed, 0u)->vertices[0].g == 0.5 &&
              qgr_display_list_gradient_at(copied, 0u)->stops[0].r == 1.0 &&
              qgr_display_list_mesh_at(copied, 0u)->vertices[0].g == 0.0,
          "borrowed adapter views caller updates while copies stay isolated");
    qgr_display_list_destroy(copied);
    qgr_display_list_destroy(borrowed);
}

static void test_bridge_rejects_unsupported_commands_transactionally(void) {
    QwPdfRenderOp ops[4];
    QwPdfDisplayList pdf;
    QgrDisplayList *graphics = (QgrDisplayList *)(uintptr_t)1u;
    QwPdfRenderMatrix identity = matrix(1, 0, 0, 1, 0, 0);
    QwPdfRenderOp *op;

    memset(&pdf, 0, sizeof(pdf));
    memset(ops, 0, sizeof(ops));
    pdf.ops = ops;
    add_op(&pdf, QW_PDF_RENDER_OP_RECT, identity);
    op = add_op(&pdf, QW_PDF_RENDER_OP_TEXT, identity);
    (void)op;
    CHECK(pdf_display_list_to_graphics(&pdf, &graphics) ==
              QW_STATUS_ERR_UNSUPPORTED &&
              graphics == NULL,
          "unsupported TEXT fails closed without returning a partial list");
    pdf.op_count = 0u;
    pdf.pattern_count = 1u;
    add_op(&pdf, QW_PDF_RENDER_OP_FILL, identity)->data.paint.pattern_index = 3;
    graphics = (QgrDisplayList *)(uintptr_t)1u;
    CHECK(pdf_display_list_to_graphics(&pdf, &graphics) ==
              QW_STATUS_ERR_UNSUPPORTED &&
              graphics == NULL,
          "pattern paint fails closed");
    {
        QwPdfRenderPattern tile = {0};
        tile.bbox[2] = tile.bbox[3] = 8;
        tile.xstep = tile.ystep = 8;
        tile.paint_type = 1;
        tile.op_count = 2;
        pdf.patterns = &tile;
        pdf.op_count = 0;
        op = add_op(&pdf, QW_PDF_RENDER_OP_RECT, identity);
        op->data.rect.width = op->data.rect.height = 4;
        add_op(&pdf, QW_PDF_RENDER_OP_FILL, identity)->data.paint.pattern_index = -1;
        /* No page paint uses the tile. Its two private ops must be moved
         * into a pattern resource and never draw as page content. */
        op = add_op(&pdf, QW_PDF_RENDER_OP_RECT, identity);
        op->data.rect.x = 20;
        op->data.rect.width = op->data.rect.height = 2;
        add_op(&pdf, QW_PDF_RENDER_OP_FILL, identity)->data.paint.pattern_index = -1;
        graphics = NULL;
        CHECK(pdf_display_list_to_graphics(&pdf, &graphics) ==
                  QW_STATUS_OK && graphics != NULL &&
                  qgr_display_list_pattern_count(graphics) == 1u &&
                  qgr_display_list_command_count(graphics) == 2u &&
                  qgr_display_list_command_at(graphics, 0u)->kind ==
                      QGR_COMMAND_RECT &&
                  qgr_display_list_command_at(graphics, 0u)->data.rect.x == 20.0 &&
                  qgr_display_list_pattern_at(graphics, 0u) != NULL &&
                  qgr_display_list_pattern_at(graphics, 0u)->content != NULL &&
                  qgr_display_list_command_count(
                      qgr_display_list_pattern_at(graphics, 0u)->content) == 2u,
              "unused tile definition becomes a resource and cannot leak into page commands");
        qgr_display_list_destroy(graphics);
        /* A page paint that selects the tile emits a pattern fill command
         * and keeps the tile metadata on the resource. */
        graphics = NULL;
        pdf.ops[3].data.paint.pattern_index = 0;
        CHECK(pdf_display_list_to_graphics(&pdf, &graphics) ==
                  QW_STATUS_OK && graphics != NULL &&
                  qgr_display_list_pattern_count(graphics) == 1u &&
                  qgr_display_list_command_count(graphics) == 2u &&
                  qgr_display_list_command_at(graphics, 1u)->kind ==
                      QGR_COMMAND_FILL_PATTERN &&
                  qgr_display_list_command_at(graphics, 1u)
                          ->data.pattern.pattern_index == 0u &&
                  qgr_display_list_pattern_at(graphics, 0u)->bbox[2] == 8.0 &&
                  qgr_display_list_pattern_at(graphics, 0u)->bbox[3] == 8.0 &&
                  qgr_display_list_pattern_at(graphics, 0u)->xstep == 8.0 &&
                  qgr_display_list_pattern_at(graphics, 0u)->ystep == 8.0 &&
                  qgr_display_list_pattern_at(graphics, 0u)->paint_type ==
                      QGR_PATTERN_COLORED,
              "used tile translates to a pattern fill with metadata");
        qgr_display_list_destroy(graphics);
        pdf.patterns = NULL;
    }
    pdf.pattern_count = 0u;
    pdf.op_count = 0u;
    add_op(&pdf, QW_PDF_RENDER_OP_SET_BLEND_MODE, identity)->data.blend.mode =
        QW_PDF_BLEND_UNKNOWN;
    graphics = (QgrDisplayList *)(uintptr_t)1u;
    CHECK(pdf_display_list_to_graphics(&pdf, &graphics) ==
              QW_STATUS_ERR_UNSUPPORTED &&
              graphics == NULL,
          "unknown blend mode fails closed");
    pdf.op_count = 0u;
    add_op(&pdf, QW_PDF_RENDER_OP_SAVE, identity);
    graphics = (QgrDisplayList *)(uintptr_t)1u;
    CHECK(pdf_display_list_to_graphics(&pdf, &graphics) ==
              QW_STATUS_ERR_UNSUPPORTED &&
              graphics == NULL,
          "unbalanced PDF state fails closed at finish without partial output");
}

static void test_bridge_translates_group_markers(void) {
    QwPdfRenderOp ops[12];
    QwPdfDisplayList pdf;
    QgrDisplayList *graphics = NULL;
    QwPdfRenderMatrix identity = matrix(1, 0, 0, 1, 0, 0);
    QwPdfRenderMatrix moved = matrix(2, 0, 0, 2, 5, 6);
    QwPdfRenderOp *op;
    const QgrDisplayCommand *command;

    memset(&pdf, 0, sizeof(pdf));
    memset(ops, 0, sizeof(ops));
    pdf.ops = ops;
    add_op(&pdf, QW_PDF_RENDER_OP_SAVE, identity);
    add_op(&pdf, QW_PDF_RENDER_OP_SET_TRANSFORM, moved);
    add_op(&pdf, QW_PDF_RENDER_OP_SET_FILL_ALPHA, moved)->data.alpha.alpha =
        0.5;
    add_op(&pdf, QW_PDF_RENDER_OP_SET_BLEND_MODE, moved)->data.blend.mode =
        QW_PDF_BLEND_MULTIPLY;
    op = add_op(&pdf, QW_PDF_RENDER_OP_GROUP_BEGIN, moved);
    op->data.group.isolated = 1;
    op->data.group.knockout = 0;
    op = add_op(&pdf, QW_PDF_RENDER_OP_RECT, moved);
    op->data.rect.x = 0.0;
    op->data.rect.y = 0.0;
    op->data.rect.width = 2.0;
    op->data.rect.height = 2.0;
    add_op(&pdf, QW_PDF_RENDER_OP_FILL, moved)->data.paint.pattern_index = -1;
    add_op(&pdf, QW_PDF_RENDER_OP_GROUP_END, moved);
    op = add_op(&pdf, QW_PDF_RENDER_OP_GROUP_BEGIN, identity);
    op->data.group.isolated = 0;
    op->data.group.knockout = 1;
    add_op(&pdf, QW_PDF_RENDER_OP_GROUP_END, identity);
    add_op(&pdf, QW_PDF_RENDER_OP_RESTORE, identity);
    CHECK(pdf_display_list_to_graphics(&pdf, &graphics) == QW_STATUS_OK &&
              graphics != NULL && qgr_display_list_is_finished(graphics),
          "PDF transparency groups convert to a finished Graphics list");
    if (graphics == NULL) return;
    CHECK(qgr_display_list_command_count(graphics) == 8u &&
              qgr_display_list_group_depth(graphics) == 0u,
          "group markers are translated 1:1 and balanced");
    command = qgr_display_list_command_at(graphics, 1u);
    CHECK(command != NULL && command->kind == QGR_COMMAND_GROUP_BEGIN &&
              command->data.group.isolated == 1 &&
              command->data.group.knockout == 0 &&
              command->data.group.fill_alpha == 0.5 &&
              command->data.group.stroke_alpha == 1.0 &&
              command->data.group.blend_mode == QGR_BLEND_MULTIPLY &&
              command->matrix.a == 2.0 && command->matrix.e == 5.0 &&
              command->matrix.f == 6.0,
          "group begin keeps isolated flag, in-effect matrix and state snapshot");
    command = qgr_display_list_command_at(graphics, 3u);
    CHECK(command != NULL && command->kind == QGR_COMMAND_FILL &&
              command->data.fill.alpha == 1.0 &&
              command->data.fill.blend_mode == QGR_BLEND_NORMAL,
          "group body starts from the legacy reset alpha and blend state");
    command = qgr_display_list_command_at(graphics, 4u);
    CHECK(command != NULL && command->kind == QGR_COMMAND_GROUP_END,
          "group end marker closes the isolated group");
    command = qgr_display_list_command_at(graphics, 5u);
    CHECK(command != NULL && command->kind == QGR_COMMAND_GROUP_BEGIN &&
              command->data.group.isolated == 0 &&
              command->data.group.knockout == 1 &&
              command->data.group.fill_alpha == 0.5 &&
              command->data.group.blend_mode == QGR_BLEND_MULTIPLY,
          "group end restores the invocation snapshot and keeps knockout flag");
    qgr_display_list_destroy(graphics);
}

static void test_bridge_group_depth_limits_fail_closed(void) {
    QwPdfRenderOp ops[40];
    QwPdfDisplayList pdf;
    QgrDisplayList *graphics = (QgrDisplayList *)(uintptr_t)1u;
    QwPdfRenderMatrix identity = matrix(1, 0, 0, 1, 0, 0);
    size_t i;

    memset(&pdf, 0, sizeof(pdf));
    memset(ops, 0, sizeof(ops));
    pdf.ops = ops;
    for (i = 0u; i < QGR_DISPLAY_LIST_MAX_GROUP_DEPTH + 1u; ++i) {
        add_op(&pdf, QW_PDF_RENDER_OP_GROUP_BEGIN, identity);
    }
    for (i = 0u; i < QGR_DISPLAY_LIST_MAX_GROUP_DEPTH + 1u; ++i) {
        add_op(&pdf, QW_PDF_RENDER_OP_GROUP_END, identity);
    }
    CHECK(pdf_display_list_to_graphics(&pdf, &graphics) ==
              QW_STATUS_ERR_UNSUPPORTED &&
              graphics == NULL,
          "group nesting beyond the Graphics limit fails closed");
    pdf.op_count = 0u;
    for (i = 0u; i < QGR_DISPLAY_LIST_MAX_GROUP_DEPTH; ++i) {
        add_op(&pdf, QW_PDF_RENDER_OP_GROUP_BEGIN, identity);
    }
    CHECK(pdf_display_list_to_graphics(&pdf, &graphics) ==
              QW_STATUS_ERR_UNSUPPORTED &&
              graphics == NULL,
          "an unclosed group scope fails closed at finish");
    pdf.op_count = 0u;
    for (i = 0u; i < QGR_DISPLAY_LIST_MAX_GROUP_DEPTH; ++i) {
        add_op(&pdf, QW_PDF_RENDER_OP_GROUP_BEGIN, identity);
    }
    for (i = 0u; i < QGR_DISPLAY_LIST_MAX_GROUP_DEPTH; ++i) {
        add_op(&pdf, QW_PDF_RENDER_OP_GROUP_END, identity);
    }
    CHECK(pdf_display_list_to_graphics(&pdf, &graphics) == QW_STATUS_OK &&
              graphics != NULL &&
              qgr_display_list_command_count(graphics) ==
                  2u * QGR_DISPLAY_LIST_MAX_GROUP_DEPTH &&
              qgr_display_list_group_depth(graphics) == 0u,
          "group nesting at the Graphics limit translates and balances");
    qgr_display_list_destroy(graphics);
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_RENDER_DATA_DIR");
    return dir != NULL ? dir : "tests/data/pdf";
}

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    (void)snprintf(path, sizeof(path), "%s/%s", data_dir(), name);
    if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static void test_public_page_conversion_and_contract(void) {
    QwPdfDisplayList empty;
    QwPdfRenderDiagnostics diagnostics;
    QwPdfViewDoc *doc;
    QgrDisplayList *graphics = (QgrDisplayList *)(uintptr_t)1u;

    memset(&empty, 0, sizeof(empty));
    memset(&diagnostics, 0, sizeof(diagnostics));
    {
        QwPdfGraphicsOutlineCache cache = {0};
        QwPdfGraphicsUnresolved missing = {1, 1, 1, 1};
        CHECK(qw_pdf_display_list_to_graphics_ex(&empty, 0, &cache, &missing,
                                                  &graphics) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT && !graphics &&
                  !missing.unmapped && !missing.no_glyph && !missing.unknown &&
                  !missing.ops_with_missing, "invalid cache clears outputs");
        cache.struct_size = sizeof(cache);
        CHECK(qw_pdf_display_list_to_graphics_ex(&empty, 0, &cache, NULL,
                                                  &graphics) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT && !graphics,
              "missing cache callbacks are rejected");
        graphics = (QgrDisplayList *)(uintptr_t)1u;
    }
    CHECK(qw_pdf_display_list_to_graphics(NULL, 0, &graphics) ==
              QW_STATUS_ERR_INVALID_ARGUMENT &&
              graphics == NULL,
          "NULL PDF list clears the output and reports INVALID_ARGUMENT");
    CHECK(qw_pdf_display_list_to_graphics(&empty, 0, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "NULL Graphics output is rejected");
    CHECK(qw_pdf_display_list_to_graphics(&empty, 0, &graphics) ==
              QW_STATUS_OK &&
              graphics != NULL && qgr_display_list_is_finished(graphics) &&
              qgr_display_list_command_count(graphics) == 0u,
          "empty PDF display list converts to an empty finished list");
    qgr_display_list_destroy(graphics);

    doc = open_fixture("fill-rect.pdf");
    CHECK(doc != NULL, "fill-rect fixture opens for page conversion");
    if (doc != NULL) {
        graphics = (QgrDisplayList *)(uintptr_t)1u;
        CHECK(qw_pdf_render_page_to_graphics(doc, 0u, QW_PDF_PURPOSE_VIEW,
                                             &graphics, &diagnostics) ==
                  QW_STATUS_OK &&
                  graphics != NULL &&
                  qgr_display_list_is_finished(graphics) &&
                  qgr_display_list_command_count(graphics) > 0u,
              "supported page produces a finished Graphics list publicly");
        if (graphics != NULL && graphics != (QgrDisplayList *)(uintptr_t)1u) {
            qgr_display_list_destroy(graphics);
        }
        qw_pdf_view_close(doc);
    }
    doc = open_fixture("form-text.pdf");
    CHECK(doc != NULL, "form-text fixture opens for TrueType fill check");
    if (doc != NULL) {
        graphics = (QgrDisplayList *)(uintptr_t)1u;
        CHECK(qw_pdf_render_page_to_graphics(doc, 0u, QW_PDF_PURPOSE_VIEW,
                                             &graphics, NULL) ==
                  QW_STATUS_OK &&
                  graphics != NULL &&
                  qgr_display_list_is_finished(graphics),
              "short legacy TrueType fill page converts through public API");
        if (graphics != NULL && graphics != (QgrDisplayList *)(uintptr_t)1u) {
            size_t ci, glyph_commands = 0u;
            for (ci = 0u; ci < qgr_display_list_command_count(graphics);
                 ++ci) {
                const QgrDisplayCommand *command =
                    qgr_display_list_command_at(graphics, (uint32_t)ci);
                if (command != NULL &&
                    command->kind == QGR_COMMAND_DRAW_GLYPHS)
                    ++glyph_commands;
            }
            CHECK(glyph_commands > 0u, "converted text carries glyph commands");
            qgr_display_list_destroy(graphics);
        }
        qw_pdf_view_close(doc);
    }
    graphics = (QgrDisplayList *)(uintptr_t)1u;
    CHECK(qw_pdf_render_page_to_graphics(NULL, 0u, QW_PDF_PURPOSE_VIEW,
                                         &graphics, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT &&
              graphics == NULL,
          "NULL document is rejected and clears the output");
    CHECK(qw_pdf_render_page_to_graphics(NULL, 0u, QW_PDF_PURPOSE_VIEW, NULL,
                                         NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "NULL page output is rejected");
}

int main(void) {
    test_public_page_conversion_and_contract();
    test_bridge_translates_supported_subset();
    test_bridge_borrows_or_copies_paint_resources();
    test_bridge_rejects_unsupported_commands_transactionally();
    test_bridge_translates_group_markers();
    test_bridge_group_depth_limits_fail_closed();
    if (failures != 0) {
        fprintf(stderr, "pdf_render_graphics_bridge_test: %d failure(s)\n",
                failures);
        return 1;
    }
    printf("pdf_render_graphics_bridge_test: %d checks passed\n", checks);
    return 0;
}
