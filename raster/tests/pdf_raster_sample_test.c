/*
 * 通用 generic device sampler : locked Alpha and coordinate conventions.
 *
 * Covers the conventions recorded in src/pdf_sample.h:
 *   - destination pixel (x, y) sampled at (x + 0.5, y + 0.5);
 *   - source pixel (i, j) covers [i, i+1) x [j, j+1), row 0 is the top row;
 *   - sx = m00*(x+0.5) + m01*(y+0.5) + m02 (same for sy);
 *   - straight sources are filtered in premultiplied space, so a transparent
 *     neighbour contributes coverage but never darkens the colour, and a
 *     transparent pixel returns alpha 0;
 *   - AREA = exact box for axis-aligned footprints, area supersampling for
 *     rotated/sheared footprints; BILINEAR and NEAREST are explicit modes;
 *   - TRANSPARENT drops outside samples; CLAMP extends the edge.
 *
 * The same sampler is the raster image entry for generic straight RGB/RGBA/
 * grey payloads (see pdf_raster_path.c). Expected values are hand-computed.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pdf_sample.h"

static int failures;

#define CHECK(cond, label)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "pdf_raster_sample_test: %s\n", label);            \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

#define NEAR(x, want) (fabs((x) - (want)) < 1e-9)

static int sample(const QwRasterSampleSource *source,
                  const QwRasterSampleAffine *affine, int x, int y, int mode,
                  int outside, double rgb[3], double *alpha) {
    return qw_raster_sample_pixel(source, affine, x, y, mode, outside, rgb,
                                  alpha);
}

static void test_identity_and_coordinates(void) {
    /* 2 rows x 3 columns, top row red/green/blue, bottom row white/black/grey */
    static const uint8_t pixels[2 * 3 * 3] = {
        255, 0, 0,    0, 255, 0,    0, 0, 255,
        255, 255, 255, 0, 0, 0,      128, 128, 128};
    QwRasterSampleSource source = {pixels, 3, 2, 3, 0};
    QwRasterSampleAffine identity = {1, 0, 0, 0, 1, 0};
    double rgb[3];
    double alpha;
    int mode;

    for (mode = 0; mode < 3; ++mode) {
        sample(&source, &identity, 0, 0, mode, QW_RASTER_SAMPLE_TRANSPARENT,
               rgb, &alpha);
        CHECK(NEAR(rgb[0], 1.0) && NEAR(rgb[1], 0.0) && NEAR(rgb[2], 0.0) &&
                  NEAR(alpha, 1.0),
              "identity samples source pixel (0,0) = top-left red");
        sample(&source, &identity, 2, 0, mode, QW_RASTER_SAMPLE_TRANSPARENT,
               rgb, &alpha);
        CHECK(NEAR(rgb[2], 1.0) && NEAR(rgb[0], 0.0),
              "identity samples source pixel (2,0) = top-right blue");
        /* Row 0 is the top row: y = 1 reads the second row. */
        sample(&source, &identity, 1, 1, mode, QW_RASTER_SAMPLE_TRANSPARENT,
               rgb, &alpha);
        CHECK(NEAR(rgb[0], 0.0) && NEAR(rgb[1], 0.0) && NEAR(rgb[2], 0.0),
              "identity samples source pixel (1,1) = bottom black");
        /* Pixel centres: x = 2 maps to source x 2.5 -> column 2. */
        sample(&source, &identity, 2, 1, mode, QW_RASTER_SAMPLE_TRANSPARENT,
               rgb, &alpha);
        CHECK(NEAR(rgb[0], 128.0 / 255.0), "pixel centre hits column 2");
    }
}

static void test_area_axis_aligned(void) {
    /* 2x2 opaque RGBA block, averaged by a 2x2 destination footprint. */
    static const uint8_t opaque[2 * 2 * 4] = {
        255, 0, 0, 255,     0, 0, 255, 255,
        0, 255, 0, 255,     255, 255, 255, 255};
    /* Same block with the top-left red pixel fully transparent. */
    static const uint8_t hole[2 * 2 * 4] = {
        255, 0, 0, 0,       0, 0, 255, 255,
        0, 255, 0, 255,     255, 255, 255, 255};
    QwRasterSampleSource source = {opaque, 2, 2, 4, 1};
    QwRasterSampleAffine down = {2, 0, 0, 0, 2, 0};
    double rgb[3];
    double alpha;

    sample(&source, &down, 0, 0, QW_RASTER_SAMPLE_AREA,
           QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha);
    CHECK(NEAR(rgb[0], 0.5) && NEAR(rgb[1], 0.5) && NEAR(rgb[2], 0.5) &&
              NEAR(alpha, 1.0),
          "AREA 2x2 box averages the four opaque pixels");

    source.pixels = hole;
    sample(&source, &down, 0, 0, QW_RASTER_SAMPLE_AREA,
           QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha);
    /* sum_alpha = 0 + 1 + 1 + 1 = 3; area = 4 -> coverage 0.75. */
    CHECK(NEAR(alpha, 0.75), "AREA coverage drops by the transparent area");
    CHECK(NEAR(rgb[0], 85.0 / 255.0) && NEAR(rgb[1], 170.0 / 255.0) &&
              NEAR(rgb[2], 170.0 / 255.0),
          "AREA un-premultiplies colour; transparent pixel does not darken");
    CHECK(NEAR(rgb[0], 85.0 / 255.0) && NEAR(rgb[2], 170.0 / 255.0),
          "AREA transparent black neighbour is excluded from colour");

    /* Fully transparent source: no coverage, no colour, empty pixel. */
    {
        static const uint8_t clear[4] = {255, 255, 255, 0};
        QwRasterSampleSource empty = {clear, 1, 1, 4, 1};
        QwRasterSampleAffine one = {1, 0, 0, 0, 1, 0};
        double out[3] = {1.0, 1.0, 1.0};
        double cov = 1.0;
        CHECK(sample(&empty, &one, 0, 0, QW_RASTER_SAMPLE_AREA,
                     QW_RASTER_SAMPLE_TRANSPARENT, out, &cov) == 0 &&
                  NEAR(cov, 0.0) && NEAR(out[0], 0.0),
              "fully transparent sample returns empty with zero colour");
    }

    /* Transparent outside: a 2x2 footprint centred on the left edge covers
     * half of the source, so coverage is 0.5 and the colour stays opaque. */
    source.pixels = opaque;
    {
        QwRasterSampleAffine edge = {2, 0, -1, 0, 2, 0};
        sample(&source, &edge, 0, 0, QW_RASTER_SAMPLE_AREA,
               QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha);
        CHECK(NEAR(alpha, 0.5), "AREA transparent outside halves coverage");
        /* Rows 0 and 1 of column 0 are red and green; blue is in column 1,
         * outside the footprint. */
        CHECK(NEAR(rgb[0], 0.5) && NEAR(rgb[1], 0.5) && NEAR(rgb[2], 0.0),
              "AREA transparent outside keeps the inside colour");
    }
}

static void test_bilinear_and_nearest(void) {
    /* 2x1 RGBA: transparent red at left, opaque blue at right. */
    static const uint8_t pixels[2 * 4] = {255, 0, 0, 128, 0, 0, 255, 255};
    QwRasterSampleSource source = {pixels, 2, 1, 4, 1};
    /* Destination centre (0.5, 0.5) maps to source pixel x = 1.0, which is
     * halfway between the two pixel centres (0.5 and 1.5). */
    QwRasterSampleAffine affine = {1, 0, 0.5, 0, 1, 0};
    double rgb[3];
    double alpha;

    CHECK(sample(&source, &affine, 0, 0, QW_RASTER_SAMPLE_BILINEAR,
                 QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha) == 1,
          "BILINEAR produces coverage between the two samples");
    /* Premultiplied: left alpha a0 = 128/255, right alpha 1. The two taps
     * have weight 0.5 each: coverage = 0.5*a0 + 0.5; colour = premul/cov. */
    {
        double a0 = 128.0 / 255.0;
        double cov = 0.5 * a0 + 0.5;
        CHECK(NEAR(alpha, cov), "BILINEAR alpha is the weighted alpha");
        CHECK(NEAR(rgb[0], 0.5 * a0 / cov) && NEAR(rgb[2], 0.5 / cov),
          "BILINEAR filters premultiplied and returns straight colour");
    }

    /* Transparent outside drops the pixel; CLAMP keeps the edge sample. */
    {
        QwRasterSampleAffine outside = {1, 0, -1.0, 0, 1, 0};
        CHECK(sample(&source, &outside, 0, 0, QW_RASTER_SAMPLE_BILINEAR,
                     QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha) == 0 &&
                  NEAR(alpha, 0.0),
              "BILINEAR transparent outside drops an outside centre");
        sample(&source, &outside, 0, 0, QW_RASTER_SAMPLE_BILINEAR,
               QW_RASTER_SAMPLE_CLAMP, rgb, &alpha);
        CHECK(NEAR(alpha, 128.0 / 255.0) && NEAR(rgb[0], 1.0),
              "BILINEAR clamp uses the edge sample");
    }

    /* NEAREST: floor of source coordinates; CLAMP vs TRANSPARENT outside. */
    {
        QwRasterSampleAffine near = {1, 0, 0, 0, 1, 0};
        QwRasterSampleAffine off = {1, 0, 0.4, 0, 1, 0};
        sample(&source, &near, 0, 0, QW_RASTER_SAMPLE_NEAREST,
               QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha);
        CHECK(NEAR(alpha, 128.0 / 255.0) && NEAR(rgb[0], 1.0),
              "NEAREST reads the left pixel at its centre");
        sample(&source, &off, 0, 0, QW_RASTER_SAMPLE_NEAREST,
               QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha);
        CHECK(NEAR(alpha, 128.0 / 255.0),
              "NEAREST stays on the left pixel below source x = 1");
        {
            QwRasterSampleAffine far = {1, 0, 2.5, 0, 1, 0};
            CHECK(sample(&source, &far, 0, 0, QW_RASTER_SAMPLE_NEAREST,
                         QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha) == 0,
                  "NEAREST transparent outside drops the pixel");
            CHECK(sample(&source, &far, 0, 0, QW_RASTER_SAMPLE_NEAREST,
                         QW_RASTER_SAMPLE_CLAMP, rgb, &alpha) == 1 &&
                      NEAR(rgb[2], 1.0),
                  "NEAREST clamp extends the last pixel");
        }
    }
}

static void test_area_rotated(void) {
    /* 8x8 opaque white source, 45 degree rotation around its centre mapped to
     * a 16x16 destination grid; coverage is the fraction of the rotated
     * destination footprint inside the source. */
    uint8_t pixels[8 * 8 * 3];
    QwRasterSampleSource source = {pixels, 8, 8, 3, 0};
    QwRasterSampleAffine affine;
    double angle = 0.7853981633974483; /* 45 degrees */
    double c = cos(angle);
    double s = sin(angle);
    double total = 0.0;
    int x, y;
    memset(pixels, 255, sizeof(pixels));
    /* Map destination (8, 8) to source (4, 4):
     * sx = c*(x+0.5) - s*(y+0.5) + m02 with m02 chosen for the centre. */
    affine.m00 = c;
    affine.m01 = -s;
    affine.m02 = 4.0 - c * 8.5 + s * 8.5;
    affine.m10 = s;
    affine.m11 = c;
    affine.m12 = 4.0 - s * 8.5 - c * 8.5;
    for (y = 0; y < 16; ++y) {
        for (x = 0; x < 16; ++x) {
            double rgb[3];
            double alpha = 0.0;
            int hit = sample(&source, &affine, x, y, QW_RASTER_SAMPLE_AREA,
                             QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha);
            if (hit) {
                CHECK(alpha > 0.0 && alpha <= 1.0,
                      "rotated AREA coverage stays in (0, 1]");
                CHECK(NEAR(rgb[0], 1.0) && NEAR(rgb[1], 1.0) &&
                          NEAR(rgb[2], 1.0),
                      "rotated AREA keeps the opaque white colour");
            }
            total += alpha;
        }
    }
    /* The rotation preserves area: total coverage ~= 8x8 = 64 source pixels.
     * The sampling grid has 16x16 pixels of area 1 each, so the integral is
     * bounded by the rotated square's area (64) plus the estimator error. */
    CHECK(total > 60.0 && total < 68.0,
          "rotated AREA conserves area under transparent outside");
    /* A destination pixel whose centre maps well inside the source has full
     * coverage; one mapping to the centre of the source is fully inside. */
    {
        double rgb[3];
        double alpha;
        sample(&source, &affine, 8, 8, QW_RASTER_SAMPLE_AREA,
               QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha);
        CHECK(NEAR(alpha, 1.0), "rotated AREA interior pixel is fully covered");
    }
}

static void test_invalid_arguments(void) {
    double rgb[3] = {1.0, 1.0, 1.0};
    double alpha = 1.0;
    QwRasterSampleSource bad = {NULL, 1, 1, 3, 0};
    QwRasterSampleAffine identity = {1, 0, 0, 0, 1, 0};
    CHECK(qw_raster_sample_pixel(&bad, &identity, 0, 0,
                                 QW_RASTER_SAMPLE_AREA,
                                 QW_RASTER_SAMPLE_TRANSPARENT, rgb,
                                 &alpha) == 0 &&
              NEAR(alpha, 0.0),
          "NULL pixels are rejected");
    CHECK(qw_raster_sample_pixel(NULL, &identity, 0, 0,
                                 QW_RASTER_SAMPLE_AREA,
                                 QW_RASTER_SAMPLE_TRANSPARENT, rgb,
                                 &alpha) == 0,
          "NULL source is rejected");
    CHECK(qw_raster_sample_pixel(&bad, &identity, 0, 0, 99,
                                 QW_RASTER_SAMPLE_TRANSPARENT, rgb,
                                 &alpha) == 0,
          "unknown mode is rejected");
}

int main(void) {
    test_identity_and_coordinates();
    test_area_axis_aligned();
    test_bilinear_and_nearest();
    test_area_rotated();
    test_invalid_arguments();
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_sample_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("pdf_raster_sample_test: ok\n");
    return 0;
}
