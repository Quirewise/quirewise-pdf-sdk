#ifndef QUIREWISE_PDF_VIEW_PDF_VIEW_H
#define QUIREWISE_PDF_VIEW_PDF_VIEW_H

/*
 * Quirewise::PdfView - the application-facing PDF handle layer.
 *
 * This package does not render. It exposes a stable handle over the PDF parser:
 * document lifetime, page geometry, encryption state and the error contract that
 * an embedder needs to drive a viewer or a renderer built on top of it.
 *
 * Threading: a document is immutable after open; a handle is not thread safe.
 * Use one handle per thread.
 *
 * Binary transport: every buffer here is a C pointer and a length. There is no
 * JSON or base64 step.
 */

#include "quirewise/core/core.h"
#include "quirewise/pdf/pdf_page_analysis.h"
#include "quirewise/types/status.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped only for ABI-incompatible changes to the declarations below. */
#define QUIREWISE_PDF_VIEW_ABI_VERSION 34u

/* Encryption state of an opened document (R7: three states, no ambiguity). */
typedef enum QwPdfViewLockState {
    QW_PDF_VIEW_UNLOCKED = 0,
    QW_PDF_VIEW_LOCKED = 1,        /* encrypted, no usable password yet */
    QW_PDF_VIEW_WRONG_PASSWORD = 2 /* the last unlock attempt was rejected */
} QwPdfViewLockState;

/* Encryption fact, independent of the current unlock state.  ENCRYPTED stays
 * ENCRYPTED after a successful unlock.  UNKNOWN is the zero/default value and
 * is not returned for a valid document; consumers use it when an older native
 * library cannot report the fact. */
typedef enum QwPdfViewEncryption {
    QW_PDF_VIEW_ENCRYPTION_UNKNOWN = 0,
    QW_PDF_VIEW_ENCRYPTION_NONE = 1,
    QW_PDF_VIEW_ENCRYPTION_ENCRYPTED = 2
} QwPdfViewEncryption;

/*
 * Effective print permission of the current session.
 *
 * UNKNOWN must not be treated as ALLOWED.  It is returned while the document
 * is locked, after a wrong password, when /P is absent or not an integer, or
 * when the encryption revision is not one the engine understands.
 *
 * REDUCED_QUALITY means the Standard security handler allows the user only a
 * low-quality print (PDF bit 12 clear): render through a lossy path at no more
 * than 150 dpi and do not give the original document or a full-resolution
 * raster to the printer.  A consumer that cannot enforce that restriction must
 * not print; treat REDUCED_QUALITY as DENIED.
 */
typedef enum QwPdfViewPrintPermission {
    QW_PDF_VIEW_PRINT_PERMISSION_UNKNOWN = 0,
    QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED = 1,
    QW_PDF_VIEW_PRINT_PERMISSION_REDUCED_QUALITY = 2,
    QW_PDF_VIEW_PRINT_PERMISSION_DENIED = 3
} QwPdfViewPrintPermission;

/* Who authenticated the current session.  NONE covers an unencrypted document
 * and a locked/wrong-password handle.  An empty password is tried only as the
 * user password; an owner password grants every permission. */
typedef enum QwPdfViewSession {
    QW_PDF_VIEW_SESSION_UNKNOWN = 0,
    QW_PDF_VIEW_SESSION_NONE = 1,
    QW_PDF_VIEW_SESSION_USER = 2,
    QW_PDF_VIEW_SESSION_OWNER = 3
} QwPdfViewSession;

/*
 * Independent encryption facts of an opened document.  `struct_size` is
 * sizeof(QwPdfViewSecurityInfo); the other fields are filled by
 * qw_pdf_view_security_info().
 */
typedef struct QwPdfViewSecurityInfo {
    size_t struct_size;
    QwPdfViewEncryption encryption;
    QwPdfViewLockState lock_state;
    QwPdfViewPrintPermission print_permission;
    QwPdfViewSession session;
} QwPdfViewSecurityInfo;

/*
 * Output purpose for the purpose-aware snapshots and renderers. VIEW is
 * normal on-screen reading; PRINT is the page as sent to a printer. The
 * historical entry points keep their original behaviour: annotations are
 * painted without /F filtering and optional content follows only the default
 * configuration's /ON and /OFF arrays. The *_for_purpose entry points apply
 * annotation /F flags and /AS + /Usage optional-content states.
 */
typedef enum QwPdfPurpose {
    QW_PDF_PURPOSE_VIEW = 0,
    QW_PDF_PURPOSE_PRINT = 1
} QwPdfPurpose;

/*
 * A raw page boundary in PDF default user space: origin at the lower-left of
 * the MediaBox, y grows upward, unit = user unit. The rectangle is unrotated
 * and is NOT multiplied by /UserUnit.
 */
typedef struct QwPdfViewBox {
    double x0;
    double y0;
    double x1;
    double y1;
} QwPdfViewBox;

typedef struct QwPdfViewOptions {
    size_t struct_size;      /* sizeof(QwPdfViewOptions) */
    const char *password;    /* NULL when the document is not encrypted */
    int repair_level;        /* 0 (none), 1 (xref rebuild), 2 (salvage) */
    QwLimits limits;         /* zero fields take the frozen defaults */
} QwPdfViewOptions;

/*
 * Geometry of one page.
 *
 * Raw boxes (`media_box`, `crop_box`) stay in unrotated PDF default user space
 * and never include /UserUnit. `rotation` is /Rotate normalised to 0, 90, 180
 * or 270 and is applied clockwise to the page for display.
 *
 * Display space starts at the top-left of the rotated effective CropBox, x to
 * the right, y downward, in display points (1/72 in). `width`/`height` are the
 * display size: the effective CropBox size, with its axes swapped when
 * `rotation` is 90 or 270, multiplied by `user_unit` EXACTLY ONCE:
 *
 *   width  = (rotation in {90,270} ? crop height : crop width)  * user_unit
 *   height = (rotation in {90,270} ? crop width  : crop height) * user_unit
 *
 * So `user_unit` must not be applied again when mapping display points to
 * device pixels. A display-space point (X, Y) maps back to raw user space as
 * follows, with crop = (cx0, cy0, cx1, cy1) and uu = user_unit:
 *
 *   rotation 0:   ux = cx0 + X/uu, uy = cy1 - Y/uu
 *   rotation 90:  ux = cx0 + Y/uu, uy = cy0 + X/uu
 *   rotation 180: ux = cx1 - X/uu, uy = cy0 + Y/uu
 *   rotation 270: ux = cx1 - Y/uu, uy = cy1 - X/uu
 *
 * A page without /CropBox reports has_crop_box == 0 and crop_box == media_box.
 */
typedef struct QwPdfViewPageInfo {
    size_t struct_size;      /* sizeof(QwPdfViewPageInfo) */
    size_t index;            /* 0-based */
    QwPdfViewBox media_box;  /* raw /MediaBox, user space, before /UserUnit */
    QwPdfViewBox crop_box;   /* raw effective CropBox; equals media_box when absent */
    int has_crop_box;        /* 1 when /CropBox is present */
    int rotation;            /* /Rotate normalized to 0, 90, 180 or 270 (clockwise) */
    double width;            /* display width: rotated CropBox * user_unit (once) */
    double height;           /* display height: rotated CropBox * user_unit (once) */
    double user_unit;        /* /UserUnit, 1.0 by default; already in width/height */
} QwPdfViewPageInfo;

/* Opaque document handle. */
typedef struct QwPdfViewDoc QwPdfViewDoc;

/* One positioned run on a page: text or an image placeholder. */
typedef struct QwPdfViewRun {
    QwPdfViewBox bbox;        /* default user space, points, y grows upward */
    const char *text;         /* UTF-8, owned by the page text snapshot */
    const char *font_name;    /* may be NULL */
    double font_size;         /* points */
    uint32_t color;           /* 0xAARRGGBB, 0 = default (black) */
    size_t line_id;           /* runs sharing a visual line share this id */
    int is_image;
    const char *image_media_type; /* e.g. "image/png", may be NULL */
    uint32_t image_width;
    uint32_t image_height;
    const uint8_t *image_data;    /* image placeholder payload, may be NULL */
    size_t image_size;
    /* Text layout (text runs): baseline origin and text-space linear part. */
    double origin_x;
    double origin_y;
    double tm_a, tm_b, tm_c, tm_d;
} QwPdfViewRun;

typedef struct QwPdfViewPoint {
    double x;
    double y;
} QwPdfViewPoint;

/* One character quad of the page text layer (R5). `corners` follow the text
 * baseline (origin, advance, advance+up, up), so rotated text keeps a true
 * quadrilateral; `bbox` is the axis-aligned envelope. */
typedef struct QwPdfViewCharQuad {
    QwPdfViewBox bbox;      /* axis-aligned envelope, default user space */
    size_t line_id;         /* visual line id shared with text runs */
    uint32_t code;          /* source character code (UTF-8 decoded) */
    QwPdfViewPoint corners[4];
} QwPdfViewCharQuad;

/* Collects the character quads of page `index`. The caller owns the array and
 * releases it with free(). */
QW_API QwStatus qw_pdf_view_page_char_quads(const QwPdfViewDoc *doc,
                                            size_t page_index,
                                            QwPdfViewCharQuad **out_quads,
                                            size_t *out_count);

/* Snapshot of one page's runs. Release with qw_pdf_view_page_text_free(). */
typedef struct QwPdfViewPageText {
    size_t struct_size;       /* sizeof(QwPdfViewPageText) */
    QwPdfViewRun *runs;       /* malloc-owned */
    size_t run_count;
    /* internal bookkeeping: bytes charged to the owning handle budget */
    size_t reserved;
    QwPdfViewDoc *owner;
} QwPdfViewPageText;

/* One image XObject on a page. */
typedef struct QwPdfViewImage {
    const char *name;          /* XObject name, e.g. "Im0" */
    const char *media_type;    /* "image/jpeg", "image/jp2", "image/ccitt",
                                * "image/jbig2", or "application/octet-stream"
                                * for decoded raw samples */
    uint32_t width;
    uint32_t height;
    int bits_per_component;
    int color_components;      /* 1/3/4 when known, 0 otherwise */
    int is_encoded;            /* payload is still in the image codec stream */
    const uint8_t *data;       /* malloc-owned */
    size_t size;
    /* /SMask soft mask, decoded to one byte per pixel (may be NULL). */
    const uint8_t *mask;
    size_t mask_size;
    uint32_t mask_width;
    uint32_t mask_height;
    int has_decode;            /* /Decode present (2 or 6 values) */
    double decode[6];
    int visible;               /* /OC visibility (1 when absent) */
} QwPdfViewImage;

/*
 * Identity of the parsed image stream behind a scoped resource name.
 *
 * This is document-object identity, not resource-name or payload equality:
 * the same indirect image object keeps the same pair across scopes and
 * repeated lookups, while shadowing resources and separate objects with
 * identical pixels have different pairs. An all-zero pair means the entry is
 * direct (or has no positive object number) and must not be shared. The pair
 * is meaningful only while the owning document stays open.
 */
typedef struct QwPdfViewImageResourceId {
    uint64_t object_number;
    uint64_t generation;
} QwPdfViewImageResourceId;

typedef struct QwPdfViewPageImages {
    size_t struct_size;        /* sizeof(QwPdfViewPageImages) */
    QwPdfViewImage *items;     /* malloc-owned */
    size_t count;
    /* internal bookkeeping: bytes charged to the owning handle budget */
    size_t reserved;
    QwPdfViewDoc *owner;
} QwPdfViewPageImages;

/* One font resource of a page (R4). */
typedef struct QwPdfViewFont {
    const char *name;          /* /BaseFont, may be NULL */
    const char *subtype;       /* /Subtype: Type0, TrueType, Type1, Type3 ... */
    int embedded;              /* a FontFile/FontFile2/FontFile3 is present */
    int glyph_count;           /* best effort: /W entries or simple char range */
    QwPdfViewBox bbox;         /* /FontBBox, zeroes when absent */
    double ascent;             /* /Ascent in em units (value / 1000) */
    double descent;            /* /Descent in em units */
} QwPdfViewFont;

typedef struct QwPdfViewPageFonts {
    size_t struct_size;        /* sizeof(QwPdfViewPageFonts) */
    QwPdfViewFont *items;      /* malloc-owned */
    size_t count;
    /* internal bookkeeping: bytes charged to the owning handle budget */
    size_t reserved;
    QwPdfViewDoc *owner;
} QwPdfViewPageFonts;

/* A plain affine matrix (a b c d e f) in PDF order. */
typedef struct QwPdfViewMatrix {
    double a;
    double b;
    double c;
    double d;
    double e;
    double f;
} QwPdfViewMatrix;

/* One Form XObject resource of a page. */
typedef struct QwPdfViewForm {
    const char *name;        /* XObject name, e.g. "Fm0" */
    const uint8_t *content;  /* borrowed decoded content, valid until close */
    size_t content_size;
    QwPdfViewMatrix matrix;  /* /Matrix, identity when absent */
    int has_matrix;
    QwPdfViewBox bbox;       /* /BBox, zeroes when absent */
    int has_group;           /* /Group present */
    int group_isolated;      /* /I */
    int group_knockout;      /* /K */
    int visible;             /* /OC visibility (1 when absent) */
} QwPdfViewForm;

typedef struct QwPdfViewPageForms {
    size_t struct_size;      /* sizeof(QwPdfViewPageForms) */
    QwPdfViewForm *items;    /* malloc-owned */
    size_t count;
    /* internal bookkeeping: bytes charged to the owning handle budget */
    size_t reserved;
    QwPdfViewDoc *owner;
} QwPdfViewPageForms;

/*
 * Enumerates the Form XObjects of page `index` with their filters-decoded
 * content (borrowed from the handle, valid until close), /Matrix and /BBox.
 * Release the snapshot with qw_pdf_view_page_forms_free().
 */
QW_API QwStatus qw_pdf_view_page_forms(const QwPdfViewDoc *doc, size_t index,
                                       QwPdfViewPageForms *out_forms);

/*
 * Like qw_pdf_view_page_forms(), with each form's /OC visibility evaluated
 * for `purpose` (VIEW uses /Usage /View, PRINT uses /Usage /Print).
 */
QW_API QwStatus qw_pdf_view_page_forms_for_purpose(
    const QwPdfViewDoc *doc, size_t index, QwPdfPurpose purpose,
    QwPdfViewPageForms *out_forms);

/* Releases a form snapshot. Resets the struct; NULL is accepted. */
QW_API void qw_pdf_view_page_forms_free(QwPdfViewPageForms *forms);

/*
 * Resource scopes. A scope wraps the /Resources dictionary that font and image
 * names resolve against: the page itself, a Form XObject (searched inside the
 * parent scope), or an annotation appearance. Scopes form a chain and stay
 * valid until qw_pdf_view_scope_free(); they belong to the document handle.
 *
 * Pass NULL to the *_in_scope entry points to mean the page scope.
 */
typedef struct QwPdfViewScope QwPdfViewScope;

QW_API QwStatus qw_pdf_view_scope_page(const QwPdfViewDoc *doc, size_t index,
                                       QwPdfViewScope **out_scope);

QW_API QwStatus qw_pdf_view_scope_form(const QwPdfViewDoc *doc, size_t index,
                                       const QwPdfViewScope *parent,
                                       const char *form_name,
                                       QwPdfViewScope **out_scope);

QW_API QwStatus qw_pdf_view_scope_annotation(
    const QwPdfViewDoc *doc, size_t index, const QwPdfViewScope *parent,
    size_t annotation_index, QwPdfViewScope **out_scope);

/* Releases one scope; parent scopes are not affected. NULL is accepted. */
QW_API void qw_pdf_view_scope_free(QwPdfViewScope *scope);

/* Measured advance against the scope's fonts (ERR_UNSUPPORTED if unresolved). */
QW_API QwStatus qw_pdf_view_text_width_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *font_name, double font_size, const uint8_t *bytes,
    size_t length, double *out_width);

/* Extracts one image XObject from the scope's /XObject dictionary. */
QW_API QwStatus qw_pdf_view_image_in_scope(const QwPdfViewDoc *doc,
                                           const QwPdfViewScope *scope,
                                           const char *image_name,
                                           QwPdfViewImage *out_image);

/*
 * Like qw_pdf_view_image_in_scope(), evaluating the XObject's /OC entry for
 * `purpose`. The purpose-aware renderer uses this for images resolved through
 * a Form XObject or annotation-appearance scope. The historical entry point
 * keeps its original /ON /OFF visibility rule.
 */
QW_API QwStatus qw_pdf_view_image_in_scope_for_purpose(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *image_name, QwPdfPurpose purpose,
    QwPdfViewImage *out_image);

/*
 * Resolves the parsed identity of an image XObject in `scope` without
 * decoding it. On success, fills `out_id`; an all-zero pair identifies a
 * valid image object that has no reusable indirect identity. Returns
 * ERR_UNSUPPORTED when the name is absent or does not resolve to an Image
 * stream. Does not inspect payload bytes or compare resource names.
 */
QW_API QwStatus qw_pdf_view_image_resource_id_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *image_name, QwPdfViewImageResourceId *out_id);

/* Releases an entry returned by qw_pdf_view_image_in_scope(). */
QW_API void qw_pdf_view_image_free(QwPdfViewImage *image);

/* One page annotation, with its normal appearance stream when present. */
typedef struct QwPdfViewAnnotation {
    const char *subtype;      /* /Subtype, e.g. "Square", "Widget" */
    QwPdfViewBox rect;        /* /Rect in default user space */
    int has_appearance;       /* /AP /N was a stream (or a state stream) */
    const uint8_t *appearance; /* borrowed decoded stream, valid until close */
    size_t appearance_size;
    QwPdfViewBox appearance_bbox; /* /BBox of the appearance, zeroes if absent */
    int has_matrix;
    QwPdfViewMatrix matrix;   /* /Matrix of the appearance */
    int visible;              /* /OC visibility (1 when absent) */
} QwPdfViewAnnotation;

typedef struct QwPdfViewPageAnnotations {
    size_t struct_size;       /* sizeof(QwPdfViewPageAnnotations) */
    QwPdfViewAnnotation *items; /* malloc-owned */
    size_t count;
} QwPdfViewPageAnnotations;

/*
 * Enumerates /Annots of page `index`. Only the normal appearance (/AP /N) is
 * resolved; a state dictionary picks /AS (or its first entry). Release with
 * qw_pdf_view_page_annotations_free().
 */
QW_API QwStatus qw_pdf_view_page_annotations(
    const QwPdfViewDoc *doc, size_t index,
    QwPdfViewPageAnnotations *out_annotations);

/* Releases an annotation snapshot. Resets the struct; NULL is accepted. */
QW_API void qw_pdf_view_page_annotations_free(
    QwPdfViewPageAnnotations *annotations);

/*
 * Purpose-aware annotation snapshot. It exposes the raw annotation flags and
 * the appearance that would be painted for VIEW or PRINT:
 *
 *   VIEW  paints an annotation when it is not Hidden and not NoView.
 *   PRINT paints it when it is not Hidden and its Print flag is set.
 *
 * `paint` applies the /OC state for the requested purpose. When `paint` is 1
 * but no usable /AP /N appearance exists, `missing_appearance` is set and the
 * snapshot's `missing_appearance` (and `missing_widget_appearance`) counter is
 * incremented. Callers must not report such a page as complete.
 * `annotation_index` is the raw index in /Annots and is accepted by
 * qw_pdf_view_scope_annotation().
 */
typedef struct QwPdfViewAnnotationInfo {
    const char *subtype;          /* malloc-owned, e.g. "Square", "Widget" */
    QwPdfViewBox rect;            /* /Rect in default user space */
    int has_appearance;           /* a usable /AP /N stream was resolved */
    const uint8_t *appearance;    /* borrowed decoded stream, valid until close */
    size_t appearance_size;
    QwPdfViewBox appearance_bbox;
    int has_matrix;
    QwPdfViewMatrix matrix;
    int oc_visible;               /* /OC state for the requested purpose */
    uint32_t flags;               /* raw /F annotation flags */
    int hidden;                   /* /F Hidden (bit 2) */
    int printable;                /* /F Print (bit 3) */
    int no_view;                  /* /F NoView (bit 6) */
    int is_widget;                /* /Subtype /Widget */
    int paint;                    /* belongs in a render for the purpose */
    int missing_appearance;       /* paint && !has_appearance */
    const char *field_type;       /* /FT, malloc-owned, may be NULL */
    const char *appearance_state; /* selected /AS state name, may be NULL */
    size_t annotation_index;      /* raw index into /Annots */
} QwPdfViewAnnotationInfo;

typedef struct QwPdfViewPageAnnotationInfo {
    size_t struct_size;           /* sizeof(QwPdfViewPageAnnotationInfo) */
    QwPdfViewAnnotationInfo *items; /* malloc-owned */
    size_t count;
    size_t missing_appearance;    /* paint items without a usable appearance */
    size_t missing_widget_appearance; /* the Widget subset above */
    int needs_appearances;        /* catalog /AcroForm /NeedAppearances */
} QwPdfViewPageAnnotationInfo;

/*
 * Enumerates /Annots for `purpose`. Unlike qw_pdf_view_page_annotations(),
 * this returns every valid annotation dictionary with its flags, /OC state
 * and paint decision. Release with qw_pdf_view_page_annotation_info_free().
 */
QW_API QwStatus qw_pdf_view_page_annotations_for_purpose(
    const QwPdfViewDoc *doc, size_t index, QwPdfPurpose purpose,
    QwPdfViewPageAnnotationInfo *out_annotations);

/* Releases a purpose-aware annotation snapshot. NULL is accepted. */
QW_API void qw_pdf_view_page_annotation_info_free(
    QwPdfViewPageAnnotationInfo *annotations);

/* A shading resource reduced to what the display list can express.
 * v1 understands axial (type 2: x0 y0 x1 y1) and radial (type 3: x0 y0 r0 x1 y1
 * r1) shadings with an exponential function (type 2): a ramp between two RGB
 * colours. Everything else sets has_ramp = 0. */
#define QW_PDF_VIEW_MAX_STOPS 16u

typedef struct QwPdfViewShading {
    int type;             /* PDF /ShadingType (2 = axial, 3 = radial) */
    double coords[6];     /* axial: x0 y0 x1 y1; radial: x0 y0 r0 x1 y1 r1 */
    int extend[2];        /* /Extend flags */
    double c0[3];         /* start colour, 0..1 RGB (type 2 function) */
    double c1[3];         /* end colour, 0..1 RGB (type 2 function) */
    double exponent;      /* /N of the type 2 function */
    int has_ramp;         /* 1 when a usable ramp is available */
    /* Piecewise ramp; a type 2 function yields two stops, a type 3 stitching
     * function yields stops at every segment boundary (duplicate t values
     * encode hard transitions), and a sampled (type 0) function is flattened
     * to at most 16 stops. Only linear sub-functions (/N == 1) are used. */
    int stop_count;
    double stop_t[QW_PDF_VIEW_MAX_STOPS];
    double stop_rgb[QW_PDF_VIEW_MAX_STOPS][3];
} QwPdfViewShading;

/* An inline image (BI ... ID <data> EI) found in a page content stream.
 * v1 understands unfiltered samples and DCTDecode payloads. */
typedef struct QwPdfViewInlineImage {
    size_t offset;        /* byte offset of "BI" in the decoded page content */
    size_t end_offset;    /* byte offset just past "EI" */
    QwPdfViewImage image; /* payload is malloc-owned; name is NULL */
} QwPdfViewInlineImage;

typedef struct QwPdfViewPageInlineImages {
    size_t struct_size;
    QwPdfViewInlineImage *items; /* malloc-owned */
    size_t count;
} QwPdfViewPageInlineImages;

/* Scans the decoded page content for inline images. */
QW_API QwStatus qw_pdf_view_page_inline_images(
    const QwPdfViewDoc *doc, size_t index,
    QwPdfViewPageInlineImages *out_images);

/* Releases an inline-image snapshot. NULL is accepted. */
QW_API void qw_pdf_view_page_inline_images_free(
    QwPdfViewPageInlineImages *images);

/* A tiling pattern reduced to what the display list can express. v1 accepts
 * PatternType 1 (tiling) and keeps the tile content borrowed from the handle. */
typedef struct QwPdfViewPattern {
    int type;             /* /PatternType (1 = tiling) */
    int paint_type;       /* 1 = coloured, 2 = uncoloured */
    int tiling_type;      /* /TilingType */
    double bbox[4];       /* tile bounding box in pattern space */
    double xstep;         /* horizontal tile spacing */
    double ystep;         /* vertical tile spacing */
    QwPdfViewMatrix matrix; /* pattern space -> default space */
    int has_matrix;
    const uint8_t *content; /* borrowed decoded tile content */
    size_t content_size;
} QwPdfViewPattern;

/*
 * One /PageLabels range: real pages [start_page, next_start) share this
 * numbering. `start_page` is a real 0-based page index, NOT a logical label.
 *
 * The logical label of a real page is `prefix` followed by the number derived
 * from `style` and `start_number`:
 *   style 0: decimal            ("1")
 *   style 1: upper roman        ("I", "II", ...; 1..3999)
 *   style 2: lower roman        ("i", "ii", ...)
 *   style 3: upper alpha        ("A".."Z", "AA", ...)
 *   style 4: lower alpha        ("a".."z", "aa", ...)
 * Pages before the first range, and documents without /PageLabels, use the
 * PDF default decimal numbering starting at 1 ("1", "2", ...). Only the /Nums
 * array is read; /Kids trees are not expanded.
 */
typedef struct QwPdfViewPageLabel {
    size_t start_page;      /* real 0-based page index where this range starts */
    int style;              /* PDF /S: 0 decimal, 1 upper roman, 2 lower roman,
                             * 3 upper alpha, 4 lower alpha */
    int start_number;       /* /St, default 1 */
    char *prefix;           /* malloc-owned /P, may be "" */
} QwPdfViewPageLabel;

/*
 * Catalog /ViewerPreferences subset. These are viewer preferences only: they
 * never change the effective print permission (qw_pdf_view_security_info()).
 * `print_scaling_none` is 1 only when /PrintScaling is /None; an absent or
 * other value reports 0, meaning the viewer default applies (not "unknown").
 */
typedef struct QwPdfViewPreferences {
    int hide_toolbar;
    int hide_menubar;
    int hide_window_ui;
    int fit_window;
    int display_doc_title;
    int direction;          /* /Direction: 0 L2R, 1 R2L */
    int print_scaling_none;
} QwPdfViewPreferences;

/*
 * Resolves the /PageLabels ranges. Returns QW_STATUS_OK with *out_count == 0
 * (and *out_items == NULL) when there are no explicit labels; the PDF default
 * decimal numbering then applies. Returns QW_STATUS_ERR_SECURITY while locked
 * and QW_STATUS_ERR_INVALID_ARGUMENT for a bad argument. The caller owns the
 * result and releases it with qw_pdf_view_page_labels_free().
 */
QW_API QwStatus qw_pdf_view_page_labels(const QwPdfViewDoc *doc,
                                        QwPdfViewPageLabel **out_items,
                                        size_t *out_count);
QW_API void qw_pdf_view_page_labels_free(QwPdfViewPageLabel *items,
                                         size_t count);

/*
 * Reads the viewer preferences. Missing /ViewerPreferences or missing keys
 * report zero/false (known defaults). Returns QW_STATUS_ERR_SECURITY while
 * locked and QW_STATUS_ERR_INVALID_ARGUMENT for a bad argument. The value is
 * independent of the effective print permission.
 */
QW_API QwStatus qw_pdf_view_preferences(const QwPdfViewDoc *doc,
                                        QwPdfViewPreferences *out_prefs);

/*
 * Document metadata snapshot read from the opened document's /Info
 * dictionary.  Values are decoded with the PDF parser's existing metadata
 * decoder (PDFDocEncoding, UTF-16BE with BOM, or UTF-8 with BOM) into UTF-8;
 * no path is reopened and no page content is extracted.
 *
 * The snapshot is decoded once when the handle is opened (and again after a
 * successful qw_pdf_view_unlock()), so repeated queries neither touch the file
 * nor grow the document arena.  Strings are borrowed from the handle arena:
 * they must not be freed and stay valid until qw_pdf_view_close() or the next
 * successful qw_pdf_view_unlock().
 */
typedef enum QwPdfViewMetadataState {
    QW_PDF_VIEW_METADATA_ABSENT = 0,     /* /Info or the key is missing */
    QW_PDF_VIEW_METADATA_EMPTY = 1,      /* present, decodes to zero bytes */
    QW_PDF_VIEW_METADATA_PRESENT = 2,    /* present, non-empty UTF-8 */
    QW_PDF_VIEW_METADATA_INVALID = 3,    /* present but unusable: wrong type,
                                            embedded NUL, invalid UTF-8, or
                                            over the field size limit */
    QW_PDF_VIEW_METADATA_UNAVAILABLE = 4 /* encrypted and locked */
} QwPdfViewMetadataState;

/* State of the /Info dictionary as a whole. */
typedef enum QwPdfViewMetadataInfoState {
    QW_PDF_VIEW_METADATA_INFO_ABSENT = 0,      /* trailer has no /Info */
    QW_PDF_VIEW_METADATA_INFO_PRESENT = 1,     /* /Info is a dictionary */
    QW_PDF_VIEW_METADATA_INFO_INVALID = 2,     /* /Info is broken or not a dict */
    QW_PDF_VIEW_METADATA_INFO_UNAVAILABLE = 3  /* encrypted and locked */
} QwPdfViewMetadataInfoState;

/* Raw PDF string bytes accepted for one field; larger fields are INVALID. */
#define QW_PDF_VIEW_METADATA_MAX_FIELD_BYTES 65536u

typedef struct QwPdfViewMetadata {
    size_t struct_size;      /* sizeof(QwPdfViewMetadata) */
    QwPdfViewMetadataInfoState info_state;
    QwPdfViewMetadataState title_state;
    QwPdfViewMetadataState author_state;
    QwPdfViewMetadataState subject_state;
    QwPdfViewMetadataState keywords_state;
    QwPdfViewMetadataState creator_state;
    QwPdfViewMetadataState producer_state;
    QwPdfViewMetadataState created_state;
    QwPdfViewMetadataState modified_state;
    const char *title;       /* /Title, UTF-8; NULL unless EMPTY/PRESENT */
    const char *author;      /* /Author, UTF-8 */
    const char *subject;     /* /Subject, UTF-8 */
    const char *keywords;    /* /Keywords, UTF-8 */
    const char *creator;     /* /Creator, UTF-8 */
    const char *producer;    /* /Producer, UTF-8 */
    const char *created;     /* /CreationDate, raw PDF date string */
    const char *modified;    /* /ModDate, raw PDF date string */
} QwPdfViewMetadata;

/*
 * Fills `out_metadata` with the metadata cached for the opened snapshot.
 * A malformed or oversized field only changes its own state; page queries
 * keep working afterwards.  Missing /Info, malformed /Info and a locked
 * encrypted document all return QW_STATUS_OK and are reported by the states.
 * Returns QW_STATUS_ERR_INVALID_ARGUMENT for a NULL handle or output; when the
 * output is provided it then reports UNAVAILABLE, never ABSENT/EMPTY.
 */
QW_API QwStatus qw_pdf_view_metadata(const QwPdfViewDoc *doc,
                                     QwPdfViewMetadata *out_metadata);

/* Outline (bookmark) node. Children are malloc-owned and recursively freed. */
typedef struct QwPdfViewOutlineItem {
    char *title;             /* malloc-owned UTF-8 */
    int has_destination;     /* destination resolvable to a page */
    size_t page_index;
    int has_xy;              /* destination carries an explicit position */
    double x;
    double y;
    int open;                /* /Count >= 0 */
    struct QwPdfViewOutlineItem *children;
    size_t child_count;
} QwPdfViewOutlineItem;

/* Page link annotation target. */
typedef struct QwPdfViewLink {
    QwPdfViewBox rect;
    int kind;                /* 0 none, 1 page destination, 2 URI */
    size_t page_index;       /* kind 1 */
    int has_xy;
    double x;
    double y;
    char *uri;               /* malloc-owned, kind 2 */
} QwPdfViewLink;

typedef struct QwPdfViewPageLinks {
    size_t struct_size;
    QwPdfViewLink *items;    /* malloc-owned */
    size_t count;
} QwPdfViewPageLinks;

/* Top-level outline items; *out_count may be 0. */
QW_API QwStatus qw_pdf_view_outline(const QwPdfViewDoc *doc,
                                    QwPdfViewOutlineItem **out_items,
                                    size_t *out_count);
QW_API void qw_pdf_view_outline_free(QwPdfViewOutlineItem *items,
                                     size_t count);

/* Link annotations of page `index`. */
QW_API QwStatus qw_pdf_view_page_links(const QwPdfViewDoc *doc, size_t index,
                                       QwPdfViewPageLinks *out_links);
QW_API void qw_pdf_view_page_links_free(QwPdfViewPageLinks *links);

/* Gouraud-shaded triangle mesh (ShadingType 4). Vertices carry position and an
 * RGB colour; triangles index into the vertex array. */
typedef struct QwPdfViewMeshVertex {
    double x;
    double y;
    double rgb[3];
} QwPdfViewMeshVertex;

typedef struct QwPdfViewMeshTriangle {
    uint32_t v0;
    uint32_t v1;
    uint32_t v2;
} QwPdfViewMeshTriangle;

typedef struct QwPdfViewMesh {
    int type;              /* /ShadingType (4) */
    QwPdfViewMeshVertex *vertices;   /* malloc-owned */
    size_t vertex_count;
    QwPdfViewMeshTriangle *triangles; /* malloc-owned */
    size_t triangle_count;
} QwPdfViewMesh;

/* Parses a free-form Gouraud mesh shading from the scope's /Shading dict.
 * Returns ERR_UNSUPPORTED for other shading types or invalid data. */
QW_API QwStatus qw_pdf_view_mesh_in_scope(const QwPdfViewDoc *doc,
                                          const QwPdfViewScope *scope,
                                          const char *name,
                                          QwPdfViewMesh *out_mesh);

/* Releases a mesh. NULL is accepted. */
QW_API void qw_pdf_view_mesh_free(QwPdfViewMesh *mesh);

/* Resolves the pattern named `name` in the scope's /Pattern dictionary. */
QW_API QwStatus qw_pdf_view_pattern_in_scope(const QwPdfViewDoc *doc,
                                             const QwPdfViewScope *scope,
                                             const char *name,
                                             QwPdfViewPattern *out_pattern);

/* Scope for the pattern's own /Resources (parent when the pattern has none). */
QW_API QwStatus qw_pdf_view_scope_pattern(const QwPdfViewDoc *doc,
                                          size_t index,
                                          const QwPdfViewScope *parent,
                                          const char *name,
                                          QwPdfViewScope **out_scope);

/* Type3 glyph: the CharProc content stream plus the font matrix. */
typedef struct QwPdfViewType3Glyph {
    size_t struct_size;
    const uint8_t *content; /* arena owned */
    size_t size;
    int has_matrix;
    double matrix[6];
} QwPdfViewType3Glyph;

QW_API QwStatus qw_pdf_view_font_is_type3(const QwPdfViewDoc *doc,
                                          size_t page_index,
                                          const char *font_name,
                                          int *out_is_type3);
QW_API QwStatus qw_pdf_view_font_is_type3_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *font_name, int *out_is_type3);

QW_API QwStatus qw_pdf_view_type3_glyph(const QwPdfViewDoc *doc,
                                        size_t page_index,
                                        const char *font_name, uint32_t code,
                                        QwPdfViewType3Glyph *out_glyph);
QW_API QwStatus qw_pdf_view_type3_glyph_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *font_name, uint32_t code, QwPdfViewType3Glyph *out_glyph);

/* Embedded font program of a page font resource (FontFile/FontFile2/FontFile3),
 * decoded and owned by the document arena. */
typedef struct QwPdfViewFontProgram {
    size_t struct_size;
    const uint8_t *data;
    size_t size;
    int is_cff;             /* 1 for CFF/OpenType outlines (FontFile3) */
    uint16_t units_per_em;  /* TrueType units per em; 0 for CFF */
} QwPdfViewFontProgram;

/* One glyph of a text run: glyph id and advance width in 1000/em units. */
typedef struct QwPdfViewGlyph {
    uint32_t gid;
    uint16_t advance;
} QwPdfViewGlyph;

/* Resolves a shown string in the given scope: the embedded font program plus
 * one glyph entry per character code (2-byte codes for Type0). The caller owns
 * `*out_glyphs` (free with free()). */
QW_API QwStatus qw_pdf_view_text_run_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope, const char *font_name,
    const uint8_t *text, size_t length, QwPdfViewFontProgram *out_program,
    QwPdfViewGlyph **out_glyphs, size_t *out_count);

QW_API QwStatus qw_pdf_view_font_program_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope, const char *font_name,
    QwPdfViewFontProgram *out_program);

/* Soft mask (/SMask) of an ExtGState: the mask form content and its matrix.
 * `scope` is an owned scope for the form's resources (free with
 * qw_pdf_view_scope_free); `luminosity` is 1 for /S /Luminosity, 0 for Alpha. */
typedef struct QwPdfViewSoftMask {
    size_t struct_size;
    const uint8_t *content;
    size_t size;
    int has_matrix;
    double matrix[6];
    int luminosity;
    QwPdfViewScope *scope;
} QwPdfViewSoftMask;

QW_API QwStatus qw_pdf_view_soft_mask_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *extgstate_name, QwPdfViewSoftMask *out_mask);

QW_API QwStatus qw_pdf_view_soft_mask(const QwPdfViewDoc *doc,
                                      size_t page_index,
                                      const char *extgstate_name,
                                      QwPdfViewSoftMask *out_mask);

/* Unicode scalar for a simple-font character code, using the font's /Encoding
 * (base encoding + /Differences) and /ToUnicode. */
QW_API QwStatus qw_pdf_view_font_unicode(const QwPdfViewDoc *doc,
                                         size_t page_index,
                                         const char *font_name, uint32_t code,
                                         uint32_t *out_codepoint);

/* Glyph name for a simple-font code (/Differences name, else the base
 * encoding's name for the code's Unicode scalar). `out` receives a NUL
 * terminated name. */
QW_API QwStatus qw_pdf_view_font_glyph_name(const QwPdfViewDoc *doc,
                                            size_t page_index,
                                            const char *font_name,
                                            uint32_t code, char *out,
                                            size_t capacity);

/* 1 when the page font is Type0 (composite, 2-byte codes under Identity-H). */
QW_API QwStatus qw_pdf_view_font_is_type0(const QwPdfViewDoc *doc,
                                          size_t page_index,
                                          const char *font_name,
                                          int *out_is_type0);

/* Maps a Type0 character code (CID) to a glyph id through /CIDToGIDMap;
 * Identity is assumed when the map is absent or named Identity. */
QW_API QwStatus qw_pdf_view_font_cid_gid(const QwPdfViewDoc *doc,
                                         size_t page_index,
                                         const char *font_name, uint32_t cid,
                                         uint32_t *out_gid);

/* Advance width of one character code in 1000/em units, from the font's
 * /Widths (simple fonts) or the Type0 descendant's /W and /DW. */
QW_API QwStatus qw_pdf_view_font_advance(const QwPdfViewDoc *doc,
                                         size_t page_index,
                                         const char *font_name, uint32_t code,
                                         uint16_t *out_advance);
QW_API QwStatus qw_pdf_view_font_advance_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *font_name, uint32_t code, uint16_t *out_advance);

QW_API QwStatus qw_pdf_view_font_program(const QwPdfViewDoc *doc,
                                         size_t page_index,
                                         const char *font_name,
                                         QwPdfViewFontProgram *out_program);

/* /ExtGState subset used by the render pipeline. */
typedef struct QwPdfViewExtGState {
    size_t struct_size;
    double fill_alpha;      /* /ca, default 1 */
    double stroke_alpha;    /* /CA, default 1 */
    char blend_mode[32];    /* /BM, default "Normal" */
    int has_soft_mask;      /* /SMask present (not interpreted yet) */
} QwPdfViewExtGState;

/* Resolves the ExtGState named `name` in the scope's /ExtGState dictionary. */
/* Optional-content visibility for a /Properties name in `scope`. A group is
 * visible by default and hidden when listed in /OCProperties /D /OFF. */
QW_API QwStatus qw_pdf_view_oc_visible_in_scope(const QwPdfViewDoc *doc,
                                                const QwPdfViewScope *scope,
                                                const char *property_name,
                                                int *out_visible);

/*
 * Optional-content visibility for a /Properties name for the requested
 * purpose. VIEW consults the default configuration's /AS /Event /View and
 * /Usage /View; PRINT consults /AS /Event /Print and /Usage /Print. The
 * historical qw_pdf_view_oc_visible_in_scope() keeps the /ON /OFF-only rule.
 */
QW_API QwStatus qw_pdf_view_oc_visible_in_scope_for_purpose(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *property_name, QwPdfPurpose purpose, int *out_visible);

QW_API QwStatus qw_pdf_view_extgstate_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope, const char *name,
    QwPdfViewExtGState *out_state);

/* Resolves the shading named `name` in the scope's /Shading dictionary. */
QW_API QwStatus qw_pdf_view_shading_in_scope(const QwPdfViewDoc *doc,
                                             const QwPdfViewScope *scope,
                                             const char *name,
                                             QwPdfViewShading *out_shading);

/* What an embedder should do about a failure (R12 mapping). */
typedef enum QwPdfViewAction {
    QW_PDF_VIEW_ACTION_NONE = 0,
    QW_PDF_VIEW_ACTION_RETRY = 1,           /* transient: I/O, memory, cancel */
    QW_PDF_VIEW_ACTION_PROMPT_PASSWORD = 2, /* ask the user, then unlock */
    QW_PDF_VIEW_ACTION_REPAIR = 3,          /* try repair_level 1/2 */
    QW_PDF_VIEW_ACTION_REJECT = 4,          /* unsupported or out of budget */
    QW_PDF_VIEW_ACTION_FAIL = 5             /* internal: report a bug */
} QwPdfViewAction;

/* Fills `options` with the defaults (no password, repair_level 0). */
QW_API void qw_pdf_view_options_init(QwPdfViewOptions *options);

/*
 * Document-level font policy. The policy belongs to the view handle and is
 * copied when set; two handles are independent. The default is
 * QW_PDF_VIEW_FONT_ALLOW_USER_DIRS with no configured directories and system
 * fonts off, which behaves as an offline deterministic policy.
 *
 * - ALLOW_USER_DIRS: probe the configured user_dirs in order.
 * - ALLOW_SYSTEM: probe system_dirs, or the platform default directories when
 *   system_dirs is NULL/0. System fonts are read-only.
 * - DETERMINISTIC: ignore user_dirs/system_dirs; use embedded programs and
 *   built-in assets only.
 *
 * The effective policy is applied to page layouts and font diagnostics created
 * after the change. Changing it or calling qw_pdf_view_refresh_fonts() clears
 * the document's font cache for this handle only.
 */
#define QW_PDF_VIEW_FONT_ALLOW_USER_DIRS (1u << 0)
#define QW_PDF_VIEW_FONT_ALLOW_SYSTEM (1u << 1)
#define QW_PDF_VIEW_FONT_DETERMINISTIC (1u << 2)
#define QW_PDF_VIEW_FONT_FLAGS_KNOWN \
    (QW_PDF_VIEW_FONT_ALLOW_USER_DIRS | QW_PDF_VIEW_FONT_ALLOW_SYSTEM | \
     QW_PDF_VIEW_FONT_DETERMINISTIC)
#define QW_PDF_VIEW_FONT_DEFAULT QW_PDF_VIEW_FONT_ALLOW_USER_DIRS

typedef struct QwPdfViewFontOptions {
    size_t struct_size;
    uint32_t flags;
    uint32_t reserved;
    size_t user_dir_count;
    const char *const *user_dirs;
    size_t system_dir_count;
    const char *const *system_dirs;
} QwPdfViewFontOptions;

QW_API void qw_pdf_view_font_options_init(QwPdfViewFontOptions *options);
QW_API QwStatus qw_pdf_view_set_font_options(
    QwPdfViewDoc *doc, const QwPdfViewFontOptions *options, QwError *error);
/* Fills `out_options`; directory pointers are borrowed from the handle and
 * valid until the next set/refresh/close. */
QW_API QwStatus qw_pdf_view_font_options(
    const QwPdfViewDoc *doc, QwPdfViewFontOptions *out_options,
    QwError *error);
QW_API QwStatus qw_pdf_view_refresh_fonts(QwPdfViewDoc *doc, QwError *error);

/*
 * Opens a PDF from memory. The bytes are copied into the handle arena, so the
 * caller may release its buffer as soon as the call returns.
 *
 * An encrypted document opens successfully with lock state LOCKED: callers use
 * qw_pdf_view_unlock() to supply the password. Only structurally broken input
 * fails here.
 */
QW_API QwStatus qw_pdf_view_open_memory(const void *data, size_t size,
                                        const QwPdfViewOptions *options,
                                        QwPdfViewDoc **out_doc,
                                        QwError *error);

/* Opens a PDF from a UTF-8 path. The file is closed before returning, even
 * on error. A successful handle owns a snapshot as in open_memory. */
QW_API QwStatus qw_pdf_view_open_file(const char *utf8_path,
                                      const QwPdfViewOptions *options,
                                      QwPdfViewDoc **out_doc, QwError *error);

/*
 * Reference counting. A document starts with one reference; qw_pdf_view_retain
 * returns the same pointer and qw_pdf_view_release drops one reference. The
 * handle is destroyed when the last reference is released. qw_pdf_view_close
 * is equivalent to qw_pdf_view_release. The counter is atomic, so retain and
 * release may come from different threads; snapshot buffers are charged to an
 * atomic budget as well, so snapshots may be freed by any thread. Read-only
 * page queries are safe concurrently once each thread holds a reference.
 * NULL is accepted by both calls.
 */
QW_API QwPdfViewDoc *qw_pdf_view_retain(QwPdfViewDoc *doc);
QW_API void qw_pdf_view_release(QwPdfViewDoc *doc);

/* Releases the handle. NULL is accepted. */
QW_API void qw_pdf_view_close(QwPdfViewDoc *doc);

/*
 * A weak observation of final release, for caches associated with a live
 * handle. The caller must hold a reference while registering. Installation
 * returns NULL for invalid arguments or allocation failure. A successful
 * observation does not retain the handle. The final releasing thread calls
 * notify(context) once unless the observation was removed first. Callbacks
 * must be short, must not use the dying handle, and must not unregister
 * themselves or wait for another observer.
 *
 * The caller owns the returned token. Unwatch it exactly once, even after
 * notification. Unwatch accepts NULL and waits for an in-flight callback
 * before it returns. Keep the callback code and context live until then.
 */
typedef struct QwPdfViewReleaseWatch QwPdfViewReleaseWatch;
QW_API QwPdfViewReleaseWatch *qw_pdf_view_watch_release(
    const QwPdfViewDoc *doc, void (*notify)(void *), void *context);
QW_API void qw_pdf_view_unwatch_release(QwPdfViewReleaseWatch *watch);

/*
 * Cooperative cancellation and single-operation lifecycle.
 *
 * Long renders can be cancelled from another thread. The application creates
 * an operation id before submitting work, optionally cancels it while it is
 * queued (before the native call starts), and requests cancellation while the
 * native call is running. The call returns QW_STATUS_ERR_CANCELLED once a
 * request is observed; an operation that already finished is never cancelled
 * retroactively.
 *
 * Ownership and concurrency:
 *   - An operation id is allocated by qw_pdf_view_op_open() and released with
 *     qw_pdf_view_op_release(). Ids are process-unique and never reused.
 *   - qw_pdf_view_op_cancel() may be called from any thread and is idempotent.
 *   - A document handle must stay alive until every call using it has
 *     returned. Cancelling never closes or invalidates the handle: after a
 *     cancelled call, the handle remains usable for further calls until
 *     qw_pdf_view_close()/release(). Do not close the handle while a call is
 *     still executing; wait for the call to return first.
 *   - An operation is single-use. After COMPLETED, CANCELLED or FAILED it must
 *     not be submitted again; open a new operation. The result of a running
 *     call is authoritatively its return status: a cancel accepted while
 *     RUNNING may still lose the race and return QW_STATUS_OK (COMPLETED).
 *   - At most 64 operations are tracked at once; when the table is full, the
 *     oldest finished entry is recycled. Release operations to keep their
 *     state and status queryable.
 */
typedef uint64_t QwPdfViewOpId;

#define QW_PDF_VIEW_OP_NONE ((QwPdfViewOpId)0u)

typedef struct QwPdfViewCancel QwPdfViewCancel;

/* Lifecycle state of one operation. */
typedef enum QwPdfViewOpState {
    QW_PDF_VIEW_OP_STATE_UNKNOWN = 0,
    QW_PDF_VIEW_OP_STATE_QUEUED = 1,    /* opened, native call not started */
    QW_PDF_VIEW_OP_STATE_RUNNING = 2,   /* native call executing */
    QW_PDF_VIEW_OP_STATE_COMPLETED = 3, /* native call returned OK */
    QW_PDF_VIEW_OP_STATE_CANCELLED = 4, /* cancel observed; call returned -12 */
    QW_PDF_VIEW_OP_STATE_FAILED = 5     /* native call returned another error */
} QwPdfViewOpState;

/* Return values for qw_pdf_view_op_cancel(). */
#define QW_PDF_VIEW_CANCEL_ACCEPTED 0
#define QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED 1
#define QW_PDF_VIEW_CANCEL_TOO_LATE 2
#define QW_PDF_VIEW_CANCEL_UNKNOWN_OP 3

/* Return values for qw_pdf_view_op_release(). */
#define QW_PDF_VIEW_RELEASE_DONE 0
#define QW_PDF_VIEW_RELEASE_UNKNOWN 1
#define QW_PDF_VIEW_RELEASE_BUSY 2

/* Registers a queued operation and writes its id to *out_op. Returns
 * QW_STATUS_OK, QW_STATUS_ERR_INVALID_ARGUMENT for a NULL out pointer, or
 * QW_STATUS_ERR_RESOURCE_LIMIT when the table is full and every entry is
 * active, or QW_STATUS_ERR_OUT_OF_MEMORY. */
QW_API QwStatus qw_pdf_view_op_open(QwPdfViewOpId *out_op);

/* Requests cancellation of a queued or running operation. Returns one of the
 * QW_PDF_VIEW_CANCEL_* values, or -1 (ERR_INVALID_ARGUMENT) for op == NONE.
 * A queued operation becomes CANCELLED immediately; a running operation sets
 * its request flag and stays RUNNING until the call returns. */
QW_API int qw_pdf_view_op_cancel(QwPdfViewOpId op);

/* Reads the state and the last QwStatus of an operation. Returns 0 on success
 * (unknown ids return 1) and -1 for a NULL state pointer. *out_status is
 * optional and is 0 until the operation finishes. */
QW_API int qw_pdf_view_op_state(QwPdfViewOpId op, int *out_state,
                                int *out_status);

/* Releases a finished (or never started) operation. Returns
 * QW_PDF_VIEW_RELEASE_DONE, QW_PDF_VIEW_RELEASE_UNKNOWN, or
 * QW_PDF_VIEW_RELEASE_BUSY while the operation is RUNNING. */
QW_API int qw_pdf_view_op_release(QwPdfViewOpId op);

/*
 * Binds an operation to the calling thread and marks it RUNNING. Used by the
 * cancellable render/raster entry points and by embedder wrappers that run
 * their own polling code. On QW_STATUS_OK the token is bound; pass the
 * returned previous token to qw_pdf_view_op_leave(). A pre-cancelled operation
 * returns QW_STATUS_ERR_CANCELLED without binding. Unknown, running, finished
 * or released ids return QW_STATUS_ERR_INVALID_ARGUMENT. The caller must call
 * qw_pdf_view_op_leave() exactly once for every successful enter.
 */
QW_API QwStatus qw_pdf_view_op_enter(QwPdfViewOpId op,
                                     QwPdfViewCancel **out_previous);

/* Restores the previous token binding and records the final state from the
 * call's status (OK -> COMPLETED, ERR_CANCELLED -> CANCELLED, other -> FAILED).
 * `previous` is the value written by qw_pdf_view_op_enter(). */
QW_API void qw_pdf_view_op_leave(QwPdfViewOpId op, QwPdfViewCancel *previous,
                                 QwStatus call_status);

/*
 * Low-level token API for embedders with their own cancellation source.
 * qw_pdf_view_cancel_poll() returns 1 when a cancellation has been requested
 * for the token bound to the current thread's cancellable call; render and
 * raster internals poll it at defined checkpoints.
 */
QW_API QwPdfViewCancel *qw_pdf_view_cancel_create(void);
QW_API void qw_pdf_view_cancel_request(QwPdfViewCancel *cancel);
QW_API int qw_pdf_view_cancel_requested(const QwPdfViewCancel *cancel);
QW_API void qw_pdf_view_cancel_destroy(QwPdfViewCancel *cancel);
QW_API int qw_pdf_view_cancel_poll(void);
QW_API QwPdfViewCancel *qw_pdf_view_cancel_enter(QwPdfViewCancel *cancel);
QW_API void qw_pdf_view_cancel_leave(QwPdfViewCancel *previous);

/* Last error recorded on the handle; never NULL while the handle is open. */
QW_API const QwError *qw_pdf_view_last_error(const QwPdfViewDoc *doc);

/* Number of pages, or 0 when the page tree could not be indexed. */
QW_API size_t qw_pdf_view_page_count(const QwPdfViewDoc *doc);

/* Repair actions recorded during open or the last successful unlock.
 * This counts actions (e.g. one xref rebuild), not recovered objects.
 * Returns zero for NULL, a clean document, or the default repair level 0. */
QW_API size_t qw_pdf_view_repair_count(const QwPdfViewDoc *doc);

/*
 * Bytes currently held by the document arena: the input snapshot, the parsed
 * object graph and any decoded font programs. Diagnostic only. The arena never
 * rewinds, so this value only grows until close; a render loop that keeps
 * increasing it by a page's worth is re-decoding per render instead of reusing.
 * Returns zero for NULL.
 */
QW_API size_t qw_pdf_view_document_bytes(const QwPdfViewDoc *doc);

/* Monotonic handle identity assigned at open and never reused across opens,
 * even if the allocator reuses the same address. Returns zero for NULL. */
QW_API uint64_t qw_pdf_view_document_serial(const QwPdfViewDoc *doc);

/* Current encryption state. */
QW_API QwPdfViewLockState qw_pdf_view_lock_state(const QwPdfViewDoc *doc);

/*
 * Fills the independent encryption fact, current unlock state, effective print
 * permission and session identity.  A valid handle always reports NONE or
 * ENCRYPTED and UNLOCKED/LOCKED/WRONG_PASSWORD; other fields may be UNKNOWN.
 * The call never needs to decrypt and works while the handle is locked.
 * Returns QW_STATUS_ERR_INVALID_ARGUMENT for a NULL handle or output; the
 * output (when provided) is then filled with the conservative unknown/locked
 * values instead of zero-initialized UNLOCKED.  ViewerPreferences such as
 * PrintScaling are not permission bits and are queried separately with
 * qw_pdf_view_preferences().
 */
QW_API QwStatus qw_pdf_view_security_info(
    const QwPdfViewDoc *doc, QwPdfViewSecurityInfo *out_info);

/*
 * Reopens the document with `password`. Returns QW_STATUS_OK and leaves the
 * state UNLOCKED when the password is accepted; returns
 * QW_STATUS_ERR_SECURITY and sets WRONG_PASSWORD otherwise. The handle stays
 * usable in both cases.  An empty password is tried only as the user password;
 * an empty owner password is not a separate credential.  A handle that is
 * already UNLOCKED is left unchanged, including its session identity, so
 * reopen the document with the owner password to obtain owner permission.
 */
QW_API QwStatus qw_pdf_view_unlock(QwPdfViewDoc *doc, const char *password,
                                   QwError *error);

/*
 * Fills the geometry of page `index`. Returns QW_STATUS_ERR_SECURITY while the
 * document is locked, QW_STATUS_ERR_INVALID_ARGUMENT for an out-of-range index
 * or a bad out pointer, and QW_STATUS_OK on success.
 */
QW_API QwStatus qw_pdf_view_page_info(const QwPdfViewDoc *doc, size_t index,
                                      QwPdfViewPageInfo *out_info);

/*
 * Extracts the positioned runs of page `index` (text plus image placeholders).
 * line_id groups runs that share a visual line; the grouping is a heuristic
 * based on vertical overlap, not a full layout analysis.
 *
 * The snapshot owns its strings and array: release it with
 * qw_pdf_view_page_text_free(). Returns QW_STATUS_ERR_SECURITY while locked.
 */
QW_API QwStatus qw_pdf_view_page_text(QwPdfViewDoc *doc, size_t index,
                                      QwPdfViewPageText *out_text);

/* Releases a snapshot. Resets the struct; NULL is accepted. */
QW_API void qw_pdf_view_page_text_free(QwPdfViewPageText *text);

/*
 * Enumerates the image XObjects of page `index` (R4). Codec payloads
 * (DCTDecode/JPXDecode/CCITTFaxDecode/JBIG2Decode) are returned still encoded,
 * after any preceding general filters have been removed; images without an
 * image codec filter are returned as decoded raw samples with
 * media_type "application/octet-stream".
 *
 * The snapshot owns its strings and buffers: release it with
 * qw_pdf_view_page_images_free(). Returns QW_STATUS_ERR_SECURITY while locked.
 */
QW_API QwStatus qw_pdf_view_page_images(QwPdfViewDoc *doc, size_t index,
                                        QwPdfViewPageImages *out_images);

/* Like qw_pdf_view_page_images(), with /OC visibility for `purpose`. */
QW_API QwStatus qw_pdf_view_page_images_for_purpose(
    QwPdfViewDoc *doc, size_t index, QwPdfPurpose purpose,
    QwPdfViewPageImages *out_images);

/* Releases an image snapshot. Resets the struct; NULL is accepted. */
QW_API void qw_pdf_view_page_images_free(QwPdfViewPageImages *images);

/*
 * Enumerates the font resources of page index (R4): /BaseFont, /Subtype,
 * embedded-file flags, a best-effort glyph count, /FontBBox and
 * Ascent/Descent in em units. Release with qw_pdf_view_page_fonts_free().
 * Returns QW_STATUS_ERR_SECURITY while locked.
 */
QW_API QwStatus qw_pdf_view_page_fonts(QwPdfViewDoc *doc, size_t index,
                                       QwPdfViewPageFonts *out_fonts);

/* Releases a font snapshot. Resets the struct; NULL is accepted. */
QW_API void qw_pdf_view_page_fonts_free(QwPdfViewPageFonts *fonts);

/*
 * Borrowed decoded content stream of page `index` (all filters applied, page
 * content arrays concatenated). The pointer stays valid until the handle is
 * closed and must not be freed by the caller. Returns ERR_SECURITY while
 * locked.
 */
QW_API QwStatus qw_pdf_view_page_content(const QwPdfViewDoc *doc, size_t index,
                                         const uint8_t **out_bytes,
                                         size_t *out_size);

/*
 * Content flags of page `index`.  Each value is tri-state: -1 = not
 * determined, 0 = absent, 1 = present.  The call is read-only, allocates no
 * caller-owned memory and does not rasterise or run the text extractor, so the
 * geometry fast path (qw_pdf_view_page_info) is not made more expensive.
 *
 *   has_text            a text-showing operator (Tj, TJ, ' or ") with a
 *                       non-empty string occurs in the page content stream,
 *                       in an invoked Form XObject or tiling pattern, or in a
 *                       painted annotation appearance.  Optional-content
 *                       layers hidden by default are still content here.
 *   has_visible_text    such text is painted (text render mode other than 3
 *                       and 7, effective paint alpha not zero), is not under a
 *                       hidden optional-content group, and its approximate
 *                       box (half an em per character byte) intersects the
 *                       crop box and current clip.
 *                       Contrast, exact glyph coverage and overpainting by
 *                       later opaque content are not analysed.
 *   has_searchable_text text-showing operators in the page content stream
 *                       itself, which is the scope qw_pdf_view_page_text()
 *                       extracts.  Invisible (Tr 3) and clipped text still
 *                       count; text only inside Form XObjects, tiling patterns
 *                       or annotation appearances does not.
 *   has_transparency    a reachable /ExtGState with fill or stroke alpha
 *                       below 1, a non-Normal blend mode or an /SMask; an
 *                       image with /SMask, /Mask, /SMaskInData or /ImageMask
 *                       true; a page or invoked Form XObject /Group
 *                       /S /Transparency; or an inline image with /IM true
 *                       or /Mask.
 *                       Hidden optional-content layers are included: this is
 *                       a structural property of the reachable content.
 *
 * A field is -1 only when no evidence was found and the scan could not
 * establish absence; `unknown_reason` names the cause with the bits below.
 * Callers must treat -1 as unknown, never as false.
 */
#define QW_PDF_VIEW_CONTENT_UNKNOWN_CONTENT_FILTER (1u << 0)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_STREAM_DECODE (1u << 1)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_FORM_DEPTH (1u << 2)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_FORM_CYCLE (1u << 3)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_OP_LIMIT (1u << 4)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_RESOURCE (1u << 5)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_SYNTAX (1u << 6)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_PATTERN (1u << 7)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_ANNOTATION (1u << 8)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_VISIBILITY (1u << 9)
#define QW_PDF_VIEW_CONTENT_UNKNOWN_INLINE_IMAGE (1u << 10)

typedef struct QwPdfViewPageContentFlags {
    size_t struct_size;         /* sizeof(QwPdfViewPageContentFlags) */
    int has_text;               /* -1 unknown, 0 absent, 1 present */
    int has_visible_text;
    int has_searchable_text;
    int has_transparency;
    unsigned int unknown_reason; /* QW_PDF_VIEW_CONTENT_UNKNOWN_* bits */
} QwPdfViewPageContentFlags;

/*
 * Fills the content flags of page `index`.  Returns QW_STATUS_ERR_SECURITY
 * while the document is locked, QW_STATUS_ERR_INVALID_ARGUMENT for a NULL
 * handle or output or an out-of-range page, and QW_STATUS_OK on success (the
 * tri-state fields may still be -1).  The output struct is zeroed and its
 * struct_size written before any other work.
 */
QW_API QwStatus qw_pdf_view_page_content_flags(
    const QwPdfViewDoc *doc, size_t index,
    QwPdfViewPageContentFlags *out_flags);

/* Maps a status to the action an embedder should take (R12). */
QW_API QwPdfViewAction qw_pdf_view_status_action(QwStatus status);

/* Maps a recorded error to an action; the error code refines the status. */
QW_API QwPdfViewAction qw_pdf_view_error_action(const QwError *error);

/*
 * Measured advance of `bytes` in font resource `font_name` (the /Font key used
 * by Tf, e.g. "F1"), in text space points. Simple fonts use /Widths plus
 * MissingWidth; Type0 fonts use /W with /DW. Unknown codes fall back to half an
 * em. `out_width` receives the advance; returns ERR_SECURITY while locked and
 * ERR_UNSUPPORTED when the font resource cannot be resolved.
 */
QW_API QwStatus qw_pdf_view_text_width(const QwPdfViewDoc *doc, size_t index,
                                       const char *font_name, double font_size,
                                       const uint8_t *bytes, size_t length,
                                       double *out_width);

/* Font source and selection diagnostics for one page. The view resolves the
 * page layout and all of its glyphs under the handle's font policy so
 * substitution, missing-glyph, fallback and directory events are populated.
 * Items and all three strings are malloc-owned; release them with
 * qw_pdf_view_font_diagnostics_free(). */
typedef struct QwPdfViewFontDiagnostic {
    uint32_t severity;      /* 0 info, 1 warning, 2 error */
    uint32_t stage;         /* 0 source, 1 selection */
    uint32_t codepoint;
    uint32_t reserved;
    char *code;
    char *message;
    char *path;
} QwPdfViewFontDiagnostic;

QW_API QwStatus qw_pdf_view_page_font_diagnostics(
    const QwPdfViewDoc *doc, size_t page_index,
    QwPdfViewFontDiagnostic **out_items, size_t *out_count, QwError *error);
QW_API void qw_pdf_view_font_diagnostics_free(
    QwPdfViewFontDiagnostic *items, size_t count);

/* Extracts the explicit page analysis (hidden text, scan/OCR layers, duplicate
 * layers, structure and geometry visibility). Locked handles return
 * QW_STATUS_ERR_SECURITY; out-of-range pages return INVALID_ARGUMENT. The
 * caller initialises out_info->struct_size to sizeof(QwPdfPageAnalysisInfo).
 * This query does not change page_info or content_flags and does not raster. */
QW_API QwStatus qw_pdf_view_page_analysis(
    const QwPdfViewDoc *doc, size_t page_index,
    QwPdfPageAnalysisInfo *out_info, QwError *error);

/* ABI version of the linked library. */
QW_API uint32_t qw_pdf_view_abi_version(void);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_PDF_VIEW_PDF_VIEW_H */
