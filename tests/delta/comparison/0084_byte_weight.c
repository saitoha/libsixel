/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sixel.h>
#include "src/encoder.h"
#include "src/gpu-palette.h"

#define BW_WIDTH   96
#define BW_HEIGHT  72
#define BW_FRAMES  5
#define BW_REQUIRE(c) do { if (!(c)) { \
    fprintf(stderr, "byte_weight line %d: %s (%s)\n", __LINE__, #c, \
        sixel_helper_get_additional_message()); return 1; } } while (0)

typedef struct bw_output {
    unsigned char data[1 << 19];
    size_t size;
} bw_output_t;

static int
bw_write(char *bytes, int size, void *context)
{
    bw_output_t *out;

    out = context;
    if (size < 0 || (size_t)size > sizeof(out->data) - out->size) {
        return -1;
    }
    memcpy(out->data + out->size, bytes, (size_t)size);
    out->size += (size_t)size;
    return size;
}

/* Soft gradients with fixed low-amplitude noise move one pixel per frame. */
static void
bw_scene(unsigned char *rgb, int frame)
{
    unsigned int noise;
    int x;
    int y;
    int n;

    for (y = 0; y < BW_HEIGHT; ++y) {
        for (x = 0; x < BW_WIDTH; ++x) {
            noise = (unsigned int)((x + frame) * 7919 + y * 104729);
            noise = (noise ^ (noise >> 7)) * 2654435761u;
            for (n = 0; n < 3; ++n) {
                *rgb++ = (unsigned char)(60 + (x + frame) * (n + 1) / 3
                    + y / (n + 1) + (int)((noise >> (20 + n * 3)) & 7u));
            }
        }
    }
}

/* Encode the moving scene with the -d and -~ arguments DITHER and LOOKUP.
 * Without a PRECISION the output is high color, which retains no plane.
 * A negative LIMIT leaves the runtime threshold uncapped.
 * Delta bytes exclude frame 0, which paints everything under every policy. */
static int
bw_encode_with(char const *policy, char const *gpu, char const *dither,
               char const *lookup, char const *precision, int limit,
               bw_output_t *out, size_t *delta, unsigned char *shown)
{
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_frame_t *frame;
    unsigned char *rgb;
    int n;

    encoder = NULL;
    output = NULL;
    out->size = 0u;
    *delta = 0u;
    BW_REQUIRE(sixel_encoder_new(&encoder, NULL) == SIXEL_OK);
    BW_REQUIRE(sixel_encoder_setopt(encoder, 'G', gpu) == SIXEL_OK);
    BW_REQUIRE(sixel_encoder_setopt(encoder, 'd', dither) == SIXEL_OK);
    if (lookup != NULL) {
        BW_REQUIRE(sixel_encoder_setopt(encoder, '~', lookup) == SIXEL_OK);
    }
    if (precision != NULL) {
        BW_REQUIRE(sixel_encoder_setopt(encoder, 'p', "64") == SIXEL_OK);
        BW_REQUIRE(sixel_encoder_setopt(encoder, '.', precision)
            == SIXEL_OK);
    } else {
        BW_REQUIRE(sixel_encoder_setopt(encoder, 'I', NULL) == SIXEL_OK);
    }
    BW_REQUIRE(sixel_encoder_setopt(encoder, 'Z', policy) == SIXEL_OK);
    BW_REQUIRE(sixel_output_new(&output, bw_write, out, NULL) == SIXEL_OK);
    if (limit >= 0) {
        BW_REQUIRE(sixel_encoder_set_6delta_threshold_limit(encoder, limit)
            == SIXEL_OK);
    }
    for (n = 0; n < BW_FRAMES; ++n) {
        if (n == 1) {
            *delta = out->size;
        }
        rgb = malloc(BW_WIDTH * BW_HEIGHT * 3);
        BW_REQUIRE(rgb != NULL);
        bw_scene(rgb, n);
        frame = NULL;
        BW_REQUIRE(sixel_frame_new(&frame, NULL) == SIXEL_OK);
        BW_REQUIRE(sixel_frame_init(frame, rgb, BW_WIDTH, BW_HEIGHT,
            SIXEL_PIXELFORMAT_RGB888, NULL, 0) == SIXEL_OK);
        BW_REQUIRE(sixel_encoder_encode_frame(encoder, frame, output)
            == SIXEL_OK);
        sixel_frame_unref(frame);
    }
    *delta = out->size - *delta;
    if (precision != NULL) {
        BW_REQUIRE(encoder->accumulation_pixels != NULL &&
            encoder->accumulation_pixels_size >= BW_WIDTH * BW_HEIGHT * 3);
        memcpy(shown, encoder->accumulation_pixels, BW_WIDTH * BW_HEIGHT * 3);
    }
    sixel_output_unref(output);
    sixel_encoder_unref(encoder);
    return 0;
}

static int
bw_encode(char const *policy, char const *gpu, int limit, bw_output_t *out,
          size_t *delta, unsigned char *shown)
{
    return bw_encode_with(policy, gpu, "lso2", NULL, "8bit", limit, out,
        delta, shown);
}

/* Largest difference between 12x12 block means of the source and the
 * retained plane, in code values. */
static int
bw_mean_error(unsigned char const *shown)
{
    unsigned char source[BW_WIDTH * BW_HEIGHT * 3];
    int worst;
    int sum;
    int x;
    int y;
    int n;
    int i;
    int at;

    worst = 0;
    bw_scene(source, BW_FRAMES - 1);
    for (y = 0; y < BW_HEIGHT; y += 12) {
        for (x = 0; x < BW_WIDTH; x += 12) {
            for (n = 0; n < 3; ++n) {
                sum = 0;
                for (i = 0; i < 144; ++i) {
                    at = ((y + i / 12) * BW_WIDTH + x + i % 12) * 3 + n;
                    sum += (int)shown[at] - (int)source[at];
                }
                sum = abs(sum) / 144;
                worst = sum > worst ? sum : worst;
            }
        }
    }
    return worst;
}

static int
bw_rejected(char const *policy)
{
    sixel_encoder_t *encoder;
    SIXELSTATUS status;

    encoder = NULL;
    BW_REQUIRE(sixel_encoder_new(&encoder, NULL) == SIXEL_OK);
    status = sixel_encoder_setopt(encoder, 'Z', policy);
    sixel_encoder_unref(encoder);
    BW_REQUIRE(status == SIXEL_BAD_ARGUMENT);
    return 0;
}

static int
bw_metal(void)
{
    sixel_gpu_device_interface_t *device;
    char const *format;
    int metal;

    device = NULL;
    if (sixel_gpu_device_acquire(&device) != SIXEL_OK) {
        return 0;
    }
    format = device->vtbl->program_format(device);
    metal = format != NULL && strcmp(format, "metal.lookup-rgb8.v1") == 0;
    device->vtbl->unref(device);
    return metal;
}

/* The weight must shrink updates by a quarter and keep local means. */
static int
bw_effective(char const *gpu, char const *dither, char const *lookup)
{
    static bw_output_t plain;
    static bw_output_t weighted;
    static unsigned char shown[2][BW_WIDTH * BW_HEIGHT * 3];
    size_t bytes[2];

    BW_REQUIRE(bw_encode_with("delta", gpu, dither, lookup, "8bit", -1,
        &plain, bytes, shown[0]) == 0);
    BW_REQUIRE(bw_encode_with("delta:W65", gpu, dither, lookup, "8bit", -1,
        &weighted, bytes + 1, shown[1]) == 0);
    fprintf(stderr, "%s %s %s: bytes %lu -> %lu, block mean error %d -> %d\n",
        gpu, dither, lookup != NULL ? lookup : "auto",
        (unsigned long)bytes[0], (unsigned long)bytes[1],
        bw_mean_error(shown[0]), bw_mean_error(shown[1]));
    BW_REQUIRE(bytes[1] * 4u < bytes[0] * 3u);
    BW_REQUIRE(bw_mean_error(shown[1]) <= 6);
    return 0;
}

/* POLICY must produce the same bytes with the weight and without it. */
static int
bw_inert(char const *policy, char const *gpu, char const *dither,
         char const *precision)
{
    static bw_output_t plain;
    static bw_output_t weighted;
    static unsigned char shown[BW_WIDTH * BW_HEIGHT * 3];
    char value[64];
    size_t bytes;

    (void)snprintf(value, sizeof(value), "%s:W65", policy);
    fprintf(stderr, "%s %s %s %s\n", value, gpu, dither,
        precision != NULL ? precision : "highcolor");
    BW_REQUIRE(bw_encode_with(policy, gpu, dither, NULL, precision, -1,
        &plain, &bytes, shown) == 0);
    BW_REQUIRE(bw_encode_with(value, gpu, dither, NULL, precision, -1,
        &weighted, &bytes, shown) == 0);
    BW_REQUIRE(plain.size == weighted.size &&
        memcmp(plain.data, weighted.data, plain.size) == 0);
    return 0;
}

int
test_delta_compare_0084(int argc, char **argv)
{
    static bw_output_t plain;
    static bw_output_t weighted;
    static unsigned char shown[2][BW_WIDTH * BW_HEIGHT * 3];
    static char const *const diffusions[] = {
        "fs", "fs:scan=raster", "fs:perturb=0.5", "atkinson", "jajuni",
        "stucki", "burkes", "sierra:variant=1", "sierra:variant=2",
        "sierra:variant=3", "lso2"
    };
    static char const *const positional[] = {
        "none", "a_dither", "x_dither", "bluenoise"
    };
    static char const *const lookups[] = {
        "none", "ordered", "delaunay", "fhedt", "5bit", "6bit", "gridlut",
        "certlut", "eytzinger", "vptree", "rbc", "mahalanobis", "blockcull"
    };
    char const *gpu;
    size_t bytes[2];
    size_t n;

    BW_REQUIRE(argc >= 2);
    gpu = argc >= 3 && strcmp(argv[2], "metal") == 0 ? "force" : "off";
    if (strcmp(gpu, "force") == 0 && !bw_metal()) {
        return 77;
    }
    if (strcmp(argv[1], "size") == 0) {
        BW_REQUIRE(bw_encode("delta", "off", -1, &plain, bytes,
            shown[0]) == 0);
        BW_REQUIRE(bw_encode("delta:W65", "off", -1, &weighted, bytes + 1,
            shown[1]) == 0);
        fprintf(stderr, "bytes %lu -> %lu, block mean error %d -> %d\n",
            (unsigned long)bytes[0], (unsigned long)bytes[1],
            bw_mean_error(shown[0]), bw_mean_error(shown[1]));
        BW_REQUIRE(bytes[1] * 2u < bytes[0]);
        BW_REQUIRE(bw_mean_error(shown[1]) <= 4);
    } else if (strcmp(argv[1], "metal") == 0) {
        if (!bw_metal()) {
            return 77;
        }
        /* Twelve bands place the segment joints at different columns. */
        BW_REQUIRE(bw_encode("delta", "force", -1, &plain, bytes,
            shown[0]) == 0);
        BW_REQUIRE(bw_encode("delta:W65", "force", -1, &weighted, bytes + 1,
            shown[1]) == 0);
        fprintf(stderr, "bytes %lu -> %lu, block mean error %d -> %d\n",
            (unsigned long)bytes[0], (unsigned long)bytes[1],
            bw_mean_error(shown[0]), bw_mean_error(shown[1]));
        BW_REQUIRE(bytes[1] * 2u < bytes[0]);
        BW_REQUIRE(bw_mean_error(shown[1]) <= 4);
        /* The suspended weight is the ordinary phased solver again. */
        BW_REQUIRE(bw_encode("delta", "force", 0, &plain, bytes,
            shown[0]) == 0);
        BW_REQUIRE(bw_encode("delta:W65", "force", 0, &weighted, bytes + 1,
            shown[1]) == 0);
        BW_REQUIRE(plain.size == weighted.size &&
            memcmp(plain.data, weighted.data, plain.size) == 0);
    } else if (strcmp(argv[1], "off") == 0) {
        BW_REQUIRE(bw_encode("delta", "off", -1, &plain, bytes,
            shown[0]) == 0);
        BW_REQUIRE(bw_encode("delta:byte_weight=0", "off", -1, &weighted,
            bytes + 1, shown[1]) == 0);
        BW_REQUIRE(plain.size == weighted.size &&
            memcmp(plain.data, weighted.data, plain.size) == 0);
    } else if (strcmp(argv[1], "limit") == 0) {
        BW_REQUIRE(bw_encode("delta", "off", 0, &plain, bytes, shown[0]) == 0);
        BW_REQUIRE(bw_encode("delta:W10000", "off", 0, &weighted, bytes + 1,
            shown[1]) == 0);
        BW_REQUIRE(plain.size == weighted.size &&
            memcmp(plain.data, weighted.data, plain.size) == 0);
    } else if (strcmp(argv[1], "diffusions") == 0) {
        for (n = 0u; n < sizeof(diffusions) / sizeof(*diffusions); ++n) {
            BW_REQUIRE(bw_effective(gpu, diffusions[n], NULL) == 0);
        }
    } else if (strcmp(argv[1], "lookups") == 0) {
        for (n = 0u; n < sizeof(lookups) / sizeof(*lookups); ++n) {
            BW_REQUIRE(bw_effective(gpu, "lso2", lookups[n]) == 0);
            BW_REQUIRE(bw_effective(gpu, "fs", lookups[n]) == 0);
        }
    } else if (strcmp(argv[1], "positional") == 0) {
        for (n = 0u; n < sizeof(positional) / sizeof(*positional); ++n) {
            BW_REQUIRE(bw_inert("delta", gpu, positional[n], "8bit") == 0);
        }
    } else {
        BW_REQUIRE(strcmp(argv[1], "options") == 0);
        /* The threshold decides first, then the weight. */
        BW_REQUIRE(bw_encode("delta:T8:J5", "off", -1, &plain, bytes,
            shown[0]) == 0);
        BW_REQUIRE(bw_encode("delta:T8:J5:W65", "off", -1, &weighted,
            bytes + 1, shown[1]) == 0);
        BW_REQUIRE(bytes[1] * 2u < bytes[0]);
        /* These select another update rule or another pixel type. */
        BW_REQUIRE(bw_inert("delta:P1", "off", "lso2", "8bit") == 0);
        BW_REQUIRE(bw_inert("delta:T8:R1:Drgb241", "off", "none",
            "8bit") == 0);
        BW_REQUIRE(bw_inert("delta", "off", "lso2", "float32") == 0);
        BW_REQUIRE(bw_inert("delta", "off", "lso2", NULL) == 0);
        BW_REQUIRE(bw_rejected("delta:W10001") == 0);
    }
    return 0;
}
