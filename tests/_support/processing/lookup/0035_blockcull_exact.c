/*
 * SPDX-License-Identifier: MIT
 *
 * Policy: docs/encoder/palette-application/lookup-policy/blockcull.md
 *
 * Bulk blockcull lookup must equal the exhaustive palette-order scan. Byte
 * results are checked against an independent integer oracle. Float results
 * use an independent double scan, including nonfinite samples, and a
 * supplementary VP-tree comparison for ordinary finite samples. Runs mix
 * smooth gradients, where culling removes most colors,
 * with random bursts, exact palette hits, duplicate entries and equidistant
 * midpoints, in both scan directions and across partial runs.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#include "src/simd-config.h"
#endif

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>
#include <6cells.h>

#include "src/cpu.h"
#include "src/factory.h"
#include "src/options.h"

enum {
    BLOCKCULL_EXACT_QUERIES = 3001
};

static unsigned int
blockcull_exact_next(unsigned int *state)
{
    *state = (unsigned int)((uint64_t)*state * 1664525U
        + 1013904223U);
    return *state >> 8;
}

/* Random colors; every fifth entry repeats an earlier one so duplicate
 * coordinates must resolve to the lower index. */
static void
blockcull_exact_palette(unsigned char *palette, int ncolors,
                        unsigned int seed)
{
    unsigned int state;
    int i;

    state = seed;
    for (i = 0; i < ncolors * 3; ++i) {
        palette[i] = (unsigned char)(blockcull_exact_next(&state) & 255U);
    }
    for (i = 5; i < ncolors; i += 5) {
        memcpy(palette + i * 3, palette + (i - 5) * 3, 3);
    }
}

static void
blockcull_exact_pixels(unsigned char *pixels, unsigned char const *palette,
                       int ncolors, unsigned int seed)
{
    unsigned int state;
    int q;
    int c;
    int a;
    int b;

    state = seed;
    for (q = 0; q < BLOCKCULL_EXACT_QUERIES; ++q) {
        a = (int)(blockcull_exact_next(&state) % (unsigned int)ncolors);
        b = (int)(blockcull_exact_next(&state) % (unsigned int)ncolors);
        for (c = 0; c < 3; ++c) {
            switch ((q / 97) % 4) {
            case 0:
                /* Smooth ramp: narrow boxes. */
                pixels[q * 3 + c] = (unsigned char)((q * (c + 1)) / 7);
                break;
            case 1:
                pixels[q * 3 + c] = (unsigned char)
                    (blockcull_exact_next(&state) & 255U);
                break;
            case 2:
                pixels[q * 3 + c] = palette[a * 3 + c];
                break;
            default:
                pixels[q * 3 + c] = (unsigned char)
                    (((palette[a * 3 + c] & 0xfe)
                      + (palette[b * 3 + c] & 0xfe)) / 2);
                break;
            }
        }
    }
}

static int
blockcull_exact_byte_oracle(unsigned char const *palette, int ncolors,
                            unsigned char const *pixel)
{
    int best;
    int minimum;
    int distance;
    int d;
    int i;
    int c;

    best = 0;
    minimum = INT_MAX;
    for (i = 0; i < ncolors; ++i) {
        distance = 0;
        for (c = 0; c < 3; ++c) {
            d = (int)pixel[c] - (int)palette[i * 3 + c];
            distance += d * d;
        }
        if (distance < minimum) {
            minimum = distance;
            best = i;
        }
    }
    return best;
}

static sixel_lookup_policy_interface_t *
blockcull_exact_create(char const *class_name, sixel_allocator_t *allocator)
{
    sixel_factory_t *factory;
    sixel_lookup_policy_interface_t *policy;
    void *service;

    policy = NULL;
    service = NULL;
    if (SIXEL_FAILED(sixel_components_getservice("services/factory",
                                                 &service))) {
        return NULL;
    }
    factory = (sixel_factory_t *)service;
    if (SIXEL_FAILED(factory->vtbl->create(factory, class_name, allocator,
                                           (void **)&policy))) {
        policy = NULL;
    }
    factory->vtbl->unref(factory);
    return policy;
}

/* RGBFLOAT32 has unit channel ranges. Evaluate the distance independently
 * in double, including nonfinite queries: no finite winner selects zero.
 * Comparing bulk output only to its own scalar method would miss a shared
 * regression in the delegated float backend. */
static int
blockcull_exact_float_oracle(float const *palette, int ncolors,
                           float const *pixel)
{
    double minimum;
    double distance;
    double d;
    int best;
    int i;
    int c;

    best = 0;
    minimum = DBL_MAX;
    for (i = 0; i < ncolors; ++i) {
        distance = 0.0;
        for (c = 0; c < 3; ++c) {
            d = (double)pixel[c] - (double)palette[i * 3 + c];
            distance += d * d;
        }
        if (distance < minimum) {
            minimum = distance;
            best = i;
        }
    }
    return best;
}

static int
blockcull_exact_run(sixel_allocator_t *allocator, char const *class_name,
                    int is_float, int ncolors, int trace_route)
{
    static unsigned char pixels[BLOCKCULL_EXACT_QUERIES * 3];
    static float pixels_float[BLOCKCULL_EXACT_QUERIES * 3];
    static sixel_index_t actual[BLOCKCULL_EXACT_QUERIES];
    unsigned char palette[SIXEL_PALETTE_MAX * 3];
    float palette_float[SIXEL_PALETTE_MAX * 3];
    sixel_lookup_policy_interface_t *policy;
    sixel_lookup_policy_interface_t *reference;
    sixel_lookup_policy_prepare_request_t request;
    unsigned char const *query;
    int expected;
    int stride;
    int direction;
    int start;
    int length;
    int q;
    int i;
    int ok;

    ok = 0;
    reference = NULL;
    policy = blockcull_exact_create(class_name, allocator);
    if (policy == NULL) {
        fprintf(stderr, "blockcull: create failed\n");
        return 0;
    }
    if (is_float) {
        reference = blockcull_exact_create("lookup/vptree.float32",
                                           allocator);
        if (reference == NULL) {
            fprintf(stderr, "blockcull: reference create failed\n");
            goto end;
        }
    }
    blockcull_exact_palette(palette, ncolors, (unsigned int)ncolors * 7U);
    blockcull_exact_pixels(pixels, palette, ncolors,
                           (unsigned int)ncolors * 13U + 1U);
    for (i = 0; i < ncolors * 3; ++i) {
        palette_float[i] = (float)palette[i] / 255.0f;
    }
    for (q = 0; q < BLOCKCULL_EXACT_QUERIES * 3; ++q) {
        pixels_float[q] = (float)pixels[q] / 255.0f;
    }
    if (is_float) {
        /* Nonfinite and far out-of-range samples disable culling for
         * their run without changing the exhaustive answer. */
        pixels_float[600 * 3 + 0] = NAN;
        pixels_float[601 * 3 + 1] = INFINITY;
        pixels_float[602 * 3 + 2] = -1.0e30f;
        pixels_float[603 * 3 + 0] = 3.0e38f;
    }

    memset(&request, 0, sizeof(request));
    request.palette = palette;
    request.depth = 3;
    request.reqcolor = ncolors;
    request.pixelformat = SIXEL_PIXELFORMAT_RGB888;
    request.allocator = allocator;
    if (is_float) {
        request.palette_float = palette_float;
        request.float_depth = 3 * (int)sizeof(float);
        request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    }
    if (SIXEL_FAILED(policy->vtbl->prepare(policy, &request))
            || (reference != NULL
                && SIXEL_FAILED(reference->vtbl->prepare(reference,
                                                         &request)))) {
        fprintf(stderr, "blockcull: prepare failed\n");
        goto end;
    }
    stride = is_float ? 3 * (int)sizeof(float) : 3;
    query = is_float ? (unsigned char const *)(void const *)pixels_float
                     : pixels;
    /* A mixed RGB run spans the palette and leaves SIMD-eligible
     * candidates after culling. Keep the traced case to one bulk call. */
    if (trace_route) {
        query += 97 * stride;
    }
    for (direction = trace_route ? 1 : -1; direction <= 1; direction += 2) {
        for (length = trace_route ? 32 : 1; length <= BLOCKCULL_EXACT_QUERIES;
                length = length < 70 ? length + 1
                                     : BLOCKCULL_EXACT_QUERIES) {
            start = direction == 1 ? 0 : length - 1;
            memset(actual, 0xff, sizeof(actual));
            policy->vtbl->map_pixels(policy, query + start * stride,
                (size_t)length, direction * stride, actual + start,
                direction, NULL);
            for (q = 0; q < length; ++q) {
                expected = is_float
                    ? blockcull_exact_float_oracle(palette_float, ncolors,
                        pixels_float + q * 3)
                    : blockcull_exact_byte_oracle(palette, ncolors,
                                                 query + q * stride);
                if ((int)actual[q] != expected
                        || policy->vtbl->map_pixel(policy,
                               query + q * stride) != expected
                        || (reference != NULL
                            && (q < 600 || q > 603)
                            && reference->vtbl->map_pixel(reference,
                                   query + q * stride) != expected)) {
                    fprintf(stderr,
                            "blockcull %s colors=%d length=%d dir=%d "
                            "q=%d expected=%d actual=%d\n",
                            is_float ? "float32" : "8bit", ncolors, length,
                            direction, q, expected, (int)actual[q]);
                    goto end;
                }
            }
            if (trace_route || length == BLOCKCULL_EXACT_QUERIES) {
                break;
            }
        }
    }
    ok = 1;
end:
    if (reference != NULL) {
        reference->vtbl->unref(reference);
    }
    policy->vtbl->unref(policy);
    return ok;
}

static int
lookup_rgb8_exact_tail(char const *class_name, char const *kernel)
{
    static unsigned char const colors[][3] = {
        {0, 0, 0}, {8, 0, 0}, {12, 0, 0}, {16, 0, 0}, {24, 0, 0}
    };
    static int const candidates[] = {3, 6, 19, 34, 255};
    static unsigned char const pixels[] = {
        0, 0, 0, 12, 0, 0, 16, 0, 0, 8, 0, 0,
        24, 0, 0, 4, 0, 0, 24, 0, 0
    };
    unsigned char palette[256 * 3];
    sixel_index_t actual[9];
    sixel_allocator_t *allocator;
    sixel_lookup_policy_interface_t *policy;
    sixel_lookup_policy_prepare_request_t request;
    size_t i, count;
    int expected, ok, available, smallest_palette, check_point;

    available = strcmp(kernel, "scalar") == 0;
#if SIXEL_SIMD_NEON_DOTPROD
    if (strcmp(kernel, "dotprod") == 0) {
        available = sixel_cpu_neon_dotprod_available();
    }
#endif
#if SIXEL_SIMD_NEON_I8MM
    if (strcmp(kernel, "i8mm") == 0) {
        available = sixel_cpu_neon_i8mm_available();
    }
#endif
    if (!available) {
        return 77;
    }

    if (SIXEL_FAILED(sixel_allocator_new(&allocator, NULL, NULL, NULL,
                                         NULL))) {
        return EXIT_FAILURE;
    }
    policy = blockcull_exact_create(class_name, allocator);
    if (policy == NULL) {
        sixel_allocator_unref(allocator);
        return EXIT_FAILURE;
    }
    /* Five colors lie in the query box, and white is beyond its bound.
     * The final candidate wins in the tail. Red=4 ties indexes 3 and 6. */
    memset(palette, 255, sizeof(palette));
    for (i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        memcpy(palette + 3 * candidates[i], colors[i],
               sizeof(colors[i]));
    }
    memset(&request, 0, sizeof(request));
    request.palette = palette;
    request.depth = 3;
    request.pixelformat = SIXEL_PIXELFORMAT_RGB888;
    request.allocator = allocator;

    ok = 0;
    check_point = strcmp(class_name, "lookup/none.8bit") == 0;
    smallest_palette = check_point ? 255 : 256;
    for (request.reqcolor = 256; request.reqcolor >= smallest_palette;
            --request.reqcolor) {
        /* On the exhaustive scan an odd palette ends at index 254.
         * Move the unique final color there for the second preparation. */
        memcpy(palette + 3 * (request.reqcolor - 1),
               colors[4], sizeof(colors[4]));
        if (SIXEL_FAILED(policy->vtbl->prepare(policy, &request))) {
            goto end;
        }
        for (count = 6; count <= 7; ++count) {
            /* Use a byte absent from the winners, including index 255. */
            memset(actual, 0xa5, sizeof(actual));
            policy->vtbl->map_pixels(policy, pixels, count, 3,
                                     actual + 1, 1, NULL);
            for (i = 0; i < count; ++i) {
                expected = blockcull_exact_byte_oracle(
                    palette, request.reqcolor, pixels + 3 * i);
                if (check_point
                        && (policy->vtbl->map_pixel(
                                policy, pixels + 3 * i) != expected
                            || policy->vtbl->map_pixel_hint(
                                policy, pixels + 3 * i,
                                request.reqcolor - 1) != expected)) {
                    fprintf(stderr, "point index mismatch for %d colors\n",
                            request.reqcolor);
                    goto end;
                }
                if (actual[i + 1] != expected) {
                    fprintf(stderr,
                        "%s %s n=%d pixel=%d index=%d expected=%d\n",
                        class_name, kernel, (int)count, (int)i,
                        (int)actual[i + 1], expected);
                    goto end;
                }
            }
            if (actual[0] != 0xa5) {
                goto end;
            }
            for (i = count + 1; i < sizeof(actual) / sizeof(actual[0]); ++i) {
                if (actual[i] != 0xa5) {
                    goto end;
                }
            }
        }
    }
    ok = 1;
end:
    policy->vtbl->unref(policy);
    sixel_allocator_unref(allocator);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

int
test_lookup_0035_blockcull_exact(int argc, char **argv)
{
    static int const sizes[] = {1, 2, 7, 33, 64, 200, 255, 256};
    sixel_allocator_t *allocator;
    char const *class_name;
    int is_float, trace_route;
    size_t i;
    int ok;

    if (argc > 2 && strcmp(argv[1], "tail") == 0) {
        return lookup_rgb8_exact_tail("lookup/blockcull.8bit", argv[2]);
    }
    if (argc > 2 && strcmp(argv[1], "none-tail") == 0) {
        return lookup_rgb8_exact_tail("lookup/none.8bit", argv[2]);
    }
    allocator = NULL;
    trace_route = argc > 1 && strcmp(argv[1], "route") == 0;
    if (trace_route && argc > 2) {
        if (strcmp(argv[2], "native") == 0) {
#if SIXEL_SIMD_NEON_DOTPROD
            if (sixel_cpu_neon_dotprod_available()) {
                fputs("blockcull-native=dotprod\n", stderr);
            }
#endif
#if SIXEL_SIMD_NEON_I8MM
            if (sixel_cpu_neon_i8mm_available()) {
                fputs("blockcull-native=i8mm\n", stderr);
            }
#endif
        } else if (SIXEL_FAILED(sixel_option_apply_runtime_policy_argument(
                       argv[2], SIXEL_OPTION_SCOPE_ENCODER, NULL, 0U))) {
            return EXIT_FAILURE;
        }
    }
    if (trace_route) {
        /* Report the resolved cap even on builds with no ARM extensions. */
        (void)sixel_cpu_simd_level();
    }
    is_float = argc > 1 && strcmp(argv[1], "float") == 0;
    class_name = is_float ? "lookup/blockcull.float32"
                          : "lookup/blockcull.8bit";
    if (argc > 1 && strcmp(argv[1], "none-byte") == 0) {
        class_name = "lookup/none.8bit";
    }
    if (SIXEL_FAILED(sixel_allocator_new(&allocator, NULL, NULL, NULL,
                                         NULL))) {
        return EXIT_FAILURE;
    }
    if (trace_route) {
        ok = blockcull_exact_run(allocator, class_name, 0, 64, 1);
    } else {
        ok = 1;
        for (i = 0; ok && i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
            ok = blockcull_exact_run(allocator, class_name, is_float,
                                     sizes[i], 0);
        }
    }
    sixel_allocator_unref(allocator);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
