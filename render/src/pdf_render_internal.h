#ifndef QUIREWISE_PDF_RENDER_INTERNAL_H
#define QUIREWISE_PDF_RENDER_INTERNAL_H

/*
 * Private interpreter layout and helpers shared by pdf_render.c and
 * pdf_render_annotations.c. Not installed; the public ABI is pdf_render.h.
 */

#include "quirewise/pdf_render/pdf_render.h"

#include <stddef.h>
#include <stdint.h>

#include "pdf_render_lexer.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_PDF_RENDER_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_PDF_RENDER_LOCAL
#endif

#define QW_PDF_MAX_OPS ((size_t)1000000u)
#define QW_PDF_MAX_PATTERN_DEPTH 8u

#include "pdf_render_lexer.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_PDF_RENDER_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_PDF_RENDER_LOCAL
#endif

#define QW_PDF_MAX_OPS ((size_t)1000000u)

#include "pdf_render_lexer.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_PDF_RENDER_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_PDF_RENDER_LOCAL
#endif

#define QW_PDF_MAX_OPS ((size_t)1000000u)

#define QW_PDF_MAX_DEPTH 64u
#define QW_PDF_MAX_OPERANDS 64u

typedef struct QwPdfGraphicsState {
    QwPdfRenderMatrix ctm;
    double fill[3];
    double stroke[3];
    double line_width;
    double char_spacing;
    double word_spacing;
    char font_name[64];
    double font_size;
    double leading;
    double horizontal_scale;
    double rise;
    int text_render_mode;
    int fill_pattern;
    int stroke_pattern;
} QwPdfGraphicsState;

/*
 * One reusable image-table entry in a single page display list. The key is
 * the parsed document-object identity plus every parameter that changes the
 * entry's interpretation. Resource names and payload equality are never
 * part of this key, so shadowing resources and distinct same-pixel objects
 * cannot alias. This table is interpreter-owned scratch, not public ABI.
 */
typedef struct QwPdfImageResourceUse {
    uint64_t object_number;
    uint64_t generation;
    uint32_t image_index;
    uint32_t width;
    uint32_t height;
    int bits_per_component;
    int color_components;
    int flip_x;
    int flip_y;
    int has_decode;
    double decode[6];
    size_t size;
    int has_mask;
    size_t mask_size;
    uint32_t mask_width;
    uint32_t mask_height;
} QwPdfImageResourceUse;

typedef struct QwPdfInterpreter {
    QwPdfGraphicsState state;
    QwPdfGraphicsState stack[QW_PDF_MAX_DEPTH];
    size_t depth;
    double operands[QW_PDF_MAX_OPERANDS];
    size_t operand_count;
    double current_x;
    double current_y;
    int path_open;
    int pending_clip;
    int pending_clip_rule;
    QwPdfRenderOp *ops;
    size_t op_count;
    size_t op_capacity;
    int stop;
    int cancelled;
    /* text state */
    char pending_name[64];
    int has_pending_name;
    QwPdfViewDoc *doc;
    size_t page_index;
    QwPdfRenderMatrix tm;
    QwPdfRenderMatrix tlm;
    int text_active;
    size_t last_clip_op; /* one-based index within the current BT/ET */
    int oc_hidden;
    /* display list text tables */
    char *strings;
    size_t strings_size;
    size_t strings_capacity;
    QwPdfRenderTextEntry *texts;
    size_t text_count;
    size_t text_capacity;
    /* page image table and emitted image entries */
    const QwPdfViewPageImages *page_images;
    QwPdfRenderImageEntry *images;
    size_t image_count;
    size_t image_capacity;
    QwPdfImageResourceUse *image_uses;
    size_t image_use_count;
    size_t image_use_capacity;
    QwPdfRenderFontEntry *fonts;
    size_t font_count;
    QwPdfRenderGlyph *glyphs;
    size_t glyph_count;
    uint32_t pending_font_index;
    uint32_t pending_glyph_offset;
    uint32_t pending_glyph_count;
    const QwPdfViewPageForms *forms;
    size_t form_depth;
    QwPdfViewScope *scopes[16];
    size_t scope_depth;
    QwPdfRenderPattern *patterns;
    size_t pattern_count;
    size_t pattern_capacity;
    QwStatus pattern_status;
    size_t pattern_depth;
    QwPdfRenderStop *stops;
    size_t stop_count;
    size_t stop_capacity;
    QwPdfRenderRamp *ramps;
    size_t ramp_count;
    size_t ramp_capacity;
    const QwPdfViewPageInlineImages *inlines;
    size_t inline_cursor;
    QwPdfRenderMeshVertex *mesh_vertices;
    size_t mesh_vertex_count;
    size_t mesh_vertex_capacity;
    QwPdfRenderMeshTriangle *mesh_triangles;
    size_t mesh_triangle_count;
    size_t mesh_triangle_capacity;
    QwPdfPurpose purpose;
    int legacy_purpose;
    QwPdfRenderDiagnostics *diagnostics;
    size_t annotations_painted;
    /* Unified page layout . layout/layout_snapshot are borrowed
     * from the QwPdfViewLayout created for this page; the glyph records
     * appended below are moved into the display list. */
    QwPdfViewLayout *layout;
    const QwPdfLayoutSnapshot *layout_snapshot;
    QwPdfLayoutInfo layout_info;
    uint32_t layout_scopes[16];
    size_t layout_scope_depth;
    QwPdfRenderMatrix page_ctm;
    QwPdfRenderLayoutGlyph *layout_glyphs;
    size_t layout_glyph_count;
    size_t layout_glyph_capacity;
    uint8_t *layout_scope_used;
} QwPdfInterpreter;

QwPdfRenderMatrix qw_pdf_multiply(QwPdfRenderMatrix left,
                                  QwPdfRenderMatrix right);
QwPdfRenderOp *qw_pdf_emit(QwPdfInterpreter *interpreter, uint32_t kind);
QwPdfRenderMatrix qw_pdf_translate(double tx, double ty);
void qw_pdf_interpret_stream(QwPdfInterpreter *interpreter,
                             const uint8_t *data, size_t size);
void qw_pdf_emit_bbox_clip(QwPdfInterpreter *interpreter,
                           const QwPdfViewBox *box);
void qw_pdf_emit_annotations(QwPdfInterpreter *interpreter, QwPdfViewDoc *doc,
                             size_t index);
void qw_pdf_emit_annotations_for_purpose(QwPdfInterpreter *interpreter,
                                         QwPdfViewDoc *doc, size_t index);

/* Cancellation polling shared by the interpreter and text units. */
QW_PDF_RENDER_LOCAL int qw_pdf_poll_cancel(QwPdfInterpreter *interpreter);

/* Text operators invoked by the stream interpreter. */
QW_PDF_RENDER_LOCAL void qw_pdf_show_token(QwPdfInterpreter *interpreter,
                                           QwPdfToken *token);
QW_PDF_RENDER_LOCAL void qw_pdf_show_array(QwPdfInterpreter *interpreter,
                                           QwPdfLexer array);

/* unified layout scope stack helpers shared by nested stream interpreters. */
QW_PDF_RENDER_LOCAL void qw_pdf_layout_push_unknown(QwPdfInterpreter *interpreter);
QW_PDF_RENDER_LOCAL void qw_pdf_layout_pop_scope(QwPdfInterpreter *interpreter);

/* Shading, mesh and pattern painters invoked by the stream interpreter. */
QW_PDF_RENDER_LOCAL int qw_pdf_emit_ramp(QwPdfInterpreter *interpreter,
                                         const QwPdfViewShading *shading,
                                         uint32_t *out_index);
QW_PDF_RENDER_LOCAL void qw_pdf_emit_mesh(QwPdfInterpreter *interpreter,
                                          const char *name);
QW_PDF_RENDER_LOCAL int qw_pdf_blend_mode_from_name(const char *name);
QW_PDF_RENDER_LOCAL QwStatus qw_pdf_emit_pattern(QwPdfInterpreter *interpreter,
                                                 const char *name,
                                                 const double *color,
                                                 size_t color_components);
QW_PDF_RENDER_LOCAL void qw_pdf_paint_color_to_rgb(const double *color,
                                                   size_t components,
                                                   double rgb[3]);

/* Cancellation polling shared by the interpreter and text units. */
QW_PDF_RENDER_LOCAL int qw_pdf_poll_cancel(QwPdfInterpreter *interpreter);

/* Text operators invoked by the stream interpreter. */
QW_PDF_RENDER_LOCAL void qw_pdf_show_token(QwPdfInterpreter *interpreter,
                                           QwPdfToken *token);
QW_PDF_RENDER_LOCAL void qw_pdf_show_array(QwPdfInterpreter *interpreter,
                                           QwPdfLexer array);

/* Shading, mesh and pattern painters invoked by the stream interpreter. */
QW_PDF_RENDER_LOCAL int qw_pdf_emit_ramp(QwPdfInterpreter *interpreter,
                                         const QwPdfViewShading *shading,
                                         uint32_t *out_index);
QW_PDF_RENDER_LOCAL void qw_pdf_emit_mesh(QwPdfInterpreter *interpreter,
                                          const char *name);
QW_PDF_RENDER_LOCAL int qw_pdf_blend_mode_from_name(const char *name);
QW_PDF_RENDER_LOCAL QwStatus qw_pdf_emit_pattern(QwPdfInterpreter *interpreter,
                                                 const char *name,
                                                 const double *color,
                                                 size_t color_components);
QW_PDF_RENDER_LOCAL void qw_pdf_paint_color_to_rgb(const double *color,
                                                   size_t components,
                                                   double rgb[3]);

/* Graphics primitives shared by the interpreter and paint units. */
QW_PDF_RENDER_LOCAL QwPdfRenderMatrix qw_pdf_identity(void);

/* Cancellation polling shared by the interpreter and text units. */
QW_PDF_RENDER_LOCAL int qw_pdf_poll_cancel(QwPdfInterpreter *interpreter);

/* Text operators invoked by the stream interpreter. */
QW_PDF_RENDER_LOCAL void qw_pdf_show_token(QwPdfInterpreter *interpreter,
                                           QwPdfToken *token);
QW_PDF_RENDER_LOCAL void qw_pdf_show_array(QwPdfInterpreter *interpreter,
                                           QwPdfLexer array);

/* Shading, mesh and pattern painters invoked by the stream interpreter. */
QW_PDF_RENDER_LOCAL int qw_pdf_emit_ramp(QwPdfInterpreter *interpreter,
                                         const QwPdfViewShading *shading,
                                         uint32_t *out_index);
QW_PDF_RENDER_LOCAL void qw_pdf_emit_mesh(QwPdfInterpreter *interpreter,
                                          const char *name);
QW_PDF_RENDER_LOCAL int qw_pdf_blend_mode_from_name(const char *name);
QW_PDF_RENDER_LOCAL QwStatus qw_pdf_emit_pattern(QwPdfInterpreter *interpreter,
                                                 const char *name,
                                                 const double *color,
                                                 size_t color_components);
QW_PDF_RENDER_LOCAL void qw_pdf_paint_color_to_rgb(const double *color,
                                                   size_t components,
                                                   double rgb[3]);

#endif /* QUIREWISE_PDF_RENDER_INTERNAL_H */
