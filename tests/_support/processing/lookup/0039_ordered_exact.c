/*
 * SPDX-License-Identifier: MIT
 *
 * Policy: docs/encoder/palette-application/lookup-policy/ordered.md
 *
 * Distance-ordered candidates must preserve exhaustive results and the
 * lowest-index tie rule, including reverse strides and short tails.
 * Cold VP-tree queries also check exact DotProd refinement with a hint.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#include "src/simd-config.h"
#endif

#include <limits.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>
#include <6cells.h>

#include "src/cpu.h"
#include "src/factory.h"
#include "src/lookup-policy-ordered-cpu-8bit.h"

enum {
    ORDERED_EXACT_QUERIES = 8193
};

static unsigned int
ordered_exact_next(unsigned int *state)
{
    *state = (unsigned int)((uint64_t)*state * 1664525U
        + 1013904223U);
    return *state >> 8;
}

/* Random colors; every fifth entry repeats an earlier one so duplicate
 * coordinates must resolve to the lower index. */
static void
ordered_exact_palette(unsigned char *palette, int ncolors,
                        unsigned int seed)
{
    unsigned int state;
    int i;

    state = seed;
    for (i = 0; i < ncolors * 3; ++i) {
        palette[i] = (unsigned char)(ordered_exact_next(&state) & 255U);
    }
    /* The midpoint query must retain an equality at the radius cutoff. */
    if (ncolors == 2) {
        memset(palette, 0, 6);
        palette[3] = 2;
    }
    if (ncolors == 129) {
        memset(palette, 42, (size_t)ncolors * 3U);
    }
    for (i = 5; i < ncolors; i += 5) {
        memcpy(palette + i * 3, palette + (i - 5) * 3, 3);
    }
}

static void
ordered_exact_pixels(unsigned char *pixels, unsigned char const *palette,
                       int ncolors, unsigned int seed)
{
    unsigned int state;
    int q;
    int c;
    int a;
    int b;
    int cell;

    state = seed;
    for (q = 0; q < ORDERED_EXACT_QUERIES; ++q) {
        cell = q / 8;
        /* Every cell corner, including the closed 31/32 boundaries. */
        if (q < 4096) {
            pixels[q * 3 + 0] = (unsigned char)
                ((cell >> 6) * 32 + ((q & 1) != 0 ? 31 : 0));
            pixels[q * 3 + 1] = (unsigned char)
                (((cell >> 3) & 7) * 32 + ((q & 2) != 0 ? 31 : 0));
            pixels[q * 3 + 2] = (unsigned char)
                ((cell & 7) * 32 + ((q & 4) != 0 ? 31 : 0));
            continue;
        }
        a = (int)(ordered_exact_next(&state) % (unsigned int)ncolors);
        b = (int)(ordered_exact_next(&state) % (unsigned int)ncolors);
        for (c = 0; c < 3; ++c) {
            switch ((q / 97) % 4) {
            case 0:
                /* Smooth ramp: narrow boxes. */
                pixels[q * 3 + c] = (unsigned char)((q * (c + 1)) / 7);
                break;
            case 1:
                pixels[q * 3 + c] = (unsigned char)
                    (ordered_exact_next(&state) & 255U);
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
ordered_exact_byte_oracle(unsigned char const *palette, int ncolors,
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
ordered_exact_create(char const *class_name, sixel_allocator_t *allocator)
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
 * regression in distance evaluation. */
static int
ordered_exact_float_oracle(float const *palette, int ncolors,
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
ordered_exact_run(sixel_allocator_t *allocator, char const *class_name,
                  int is_float, int ncolors)
{
    static unsigned char pixels[ORDERED_EXACT_QUERIES * 3];
    static float pixels_float[ORDERED_EXACT_QUERIES * 3];
    static sixel_index_t actual[ORDERED_EXACT_QUERIES];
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
    policy = ordered_exact_create(class_name, allocator);
    if (policy == NULL) {
        fprintf(stderr, "%s: create failed\n", class_name);
        return 0;
    }
    if (is_float) {
        reference = ordered_exact_create("lookup/vptree.float32",
                                           allocator);
        if (reference == NULL) {
            fprintf(stderr, "ordered: reference create failed\n");
            goto end;
        }
    }
    ordered_exact_palette(palette, ncolors, (unsigned int)ncolors * 7U);
    ordered_exact_pixels(pixels, palette, ncolors,
                           (unsigned int)ncolors * 13U + 1U);
    if (ncolors == 2) {
        pixels[0] = 1;
        pixels[1] = pixels[2] = 0;
    }
    for (i = 0; i < ncolors * 3; ++i) {
        palette_float[i] = (float)palette[i] / 255.0f;
    }
    for (q = 0; q < ORDERED_EXACT_QUERIES * 3; ++q) {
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
        fprintf(stderr, "%s: prepare failed\n", class_name);
        goto end;
    }
    stride = is_float ? 3 * (int)sizeof(float) : 3;
    query = is_float ? (unsigned char const *)(void const *)pixels_float
                     : pixels;
    for (direction = -1; direction <= 1; direction += 2) {
        for (length = 1; length <= ORDERED_EXACT_QUERIES;
                length = length < 70 ? length + 1
                                     : ORDERED_EXACT_QUERIES) {
            start = direction == 1 ? 0 : length - 1;
            memset(actual, 0xff, sizeof(actual));
            policy->vtbl->map_pixels(policy, query + start * stride,
                (size_t)length, direction * stride, actual + start,
                direction, NULL);
            for (q = 0; q < length; ++q) {
                expected = is_float
                    ? ordered_exact_float_oracle(palette_float, ncolors,
                                                  pixels_float + q * 3)
                    : ordered_exact_byte_oracle(palette, ncolors,
                                                  pixels + q * 3);
                if ((!is_float && policy->vtbl->map_pixel_hint(policy,
                        query + q * stride, ncolors - 1) != expected)
                        || (int)actual[q] != expected
                        || policy->vtbl->map_pixel(policy,
                               query + q * stride) != expected
                        || (reference != NULL
                            && (q < 600 || q > 603)
                            && reference->vtbl->map_pixel(reference,
                                   query + q * stride) != expected)) {
                    fprintf(stderr,
                            "%s colors=%d length=%d dir=%d "
                            "q=%d expected=%d actual=%d\n",
                            class_name, ncolors, length,
                            direction, q, expected, (int)actual[q]);
                    goto end;
                }
            }
            if (length == ORDERED_EXACT_QUERIES) {
                break;
            }
        }
    }
    if (!is_float) {
        /* Reuse unchanged data, then invalidate at the same palette size. */
        if (SIXEL_FAILED(policy->vtbl->prepare(policy, &request))) {
            goto end;
        }
        palette[0] ^= 255U;
        if (SIXEL_FAILED(policy->vtbl->prepare(policy, &request))) {
            goto end;
        }
        for (q = 0; q < ORDERED_EXACT_QUERIES; ++q) {
            expected = ordered_exact_byte_oracle(palette, ncolors,
                                                  pixels + q * 3);
            if (policy->vtbl->map_pixel(policy, pixels + q * 3) != expected) {
                fprintf(stderr, "%s: palette invalidation failed\n",
                        class_name);
                goto end;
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
vptree_dotprod_hint_exact(void)
{
#if SIXEL_SIMD_NEON_DOTPROD
    static unsigned char const palette[][3] = {
        {136, 128, 128}, {120, 128, 128},
        {128, 136, 128}, {128, 120, 128},
        {128, 128, 136}, {128, 128, 120},
        {0, 128, 128}, {24, 128, 128}, {48, 128, 128},
        {72, 128, 128}, {96, 128, 128}
    };
    static struct {
        char const *name;
        unsigned char pixel[3];
        int hint;
    } const queries[] = {
        {"restart", {124, 129, 129}, 6},
        {"tie", {128, 128, 128}, 5}
    };
    sixel_allocator_t *allocator;
    sixel_lookup_policy_interface_t *policy;
    sixel_lookup_policy_prepare_request_t request;
    size_t i;
    int actual, expected, result;

    if (!sixel_cpu_neon_dotprod_available()) {
        return 77;
    }
    if (SIXEL_FAILED(sixel_allocator_new(&allocator, NULL, NULL, NULL,
                                         NULL))) {
        return EXIT_FAILURE;
    }
    policy = ordered_exact_create("lookup/vptree.8bit", allocator);
    if (policy == NULL) {
        sixel_allocator_unref(allocator);
        return EXIT_FAILURE;
    }
    memset(&request, 0, sizeof(request));
    request.palette = palette[0];
    request.depth = 3;
    request.reqcolor = sizeof(palette) / sizeof(palette[0]);
    request.pixelformat = SIXEL_PIXELFORMAT_RGB888;
    request.allocator = allocator;
    result = EXIT_FAILURE;
    if (SIXEL_FAILED(policy->vtbl->prepare(policy, &request))) {
        goto end;
    }

    /* Each RGB key is new to this instance. The distant hint walks through
     * successive centers. The other hint starts on the tied shell, where
     * at least four neighbors fit the bound and index zero must win. */
    for (i = 0; i < sizeof(queries) / sizeof(queries[0]); ++i) {
        expected = ordered_exact_byte_oracle(request.palette,
            request.reqcolor, queries[i].pixel);
        fprintf(stderr, "vptree-hint-case=%s\n", queries[i].name);
        actual = policy->vtbl->map_pixel_hint(policy, queries[i].pixel,
                                              queries[i].hint);
        if (actual != expected) {
            fprintf(stderr, "vptree hinted index=%d expected=%d\n",
                    actual, expected);
            goto end;
        }
    }
    result = EXIT_SUCCESS;
end:
    policy->vtbl->unref(policy);
    sixel_allocator_unref(allocator);
    return result;
#else
    return 77;
#endif
}

static int
vptree_cold8_available(int i8mm)
{
    if (i8mm) {
#if SIXEL_SIMD_NEON_I8MM
        return sixel_cpu_neon_i8mm_available();
#else
        return 0;
#endif
    }
#if SIXEL_SIMD_NEON_DOTPROD
    return sixel_cpu_neon_dotprod_available();
#else
    return 0;
#endif
}

static int
vptree_cold8_exact(int i8mm)
{
    static unsigned char const queries[][3] = {
        {0, 0, 0}, {4, 0, 0}, {255, 255, 255}, {8, 0, 0},
        {17, 240, 1}, {201, 23, 71}, {123, 129, 128}, {219, 230, 216},
        {253, 255, 255}
    };
    sixel_allocator_t *allocator;
    sixel_lookup_policy_interface_t *policy;
    sixel_lookup_policy_prepare_request_t request;
    unsigned char palette[256][3];
    sixel_index_t indexes[sizeof(queries) / sizeof(queries[0])];
    size_t i, count;
    int ncolors, pass, expected, result;

    if (!vptree_cold8_available(i8mm)) {
        return 77;
    }
    if (SIXEL_FAILED(sixel_allocator_new(&allocator, NULL, NULL, NULL,
                                         NULL))) {
        return EXIT_FAILURE;
    }
    policy = ordered_exact_create("lookup/vptree.8bit", allocator);
    if (policy == NULL) {
        sixel_allocator_unref(allocator);
        return EXIT_FAILURE;
    }
    memset(&request, 0, sizeof(request));
    request.palette = palette[0];
    request.depth = 3;
    request.pixelformat = SIXEL_PIXELFORMAT_RGB888;
    request.allocator = allocator;
    result = EXIT_FAILURE;
    for (ncolors = 255; ncolors <= 256; ++ncolors) {
        /* Query 1 ties colors 3 and 6 in different palette pairs. White
         * uniquely selects the odd last entry or index 255, respectively. */
        memset(palette, 128, sizeof(palette));
        memset(palette[3], 0, 3);
        memset(palette[6], 0, 3);
        palette[6][0] = 8;
        /* Distinct colors in both pair lanes catch channel and lane swaps. */
        memcpy(palette[17], queries[4], 3);
        memcpy(palette[54], queries[5], 3);
        memset(palette[ncolors - 1], 255, 3);
        request.reqcolor = ncolors;
        if (SIXEL_FAILED(policy->vtbl->prepare(policy, &request))) {
            goto end;
        }
        count = sizeof(queries) / sizeof(queries[0]);
        /* The first pass has eight distinct cold keys followed by a tail.
         * On replay, even the uncacheable white index cannot fill a batch. */
        for (pass = 0; pass < 2; ++pass) {
            fprintf(stderr, "vptree-cold8-case=%d/%d\n", ncolors, pass);
            memset(indexes, 7, sizeof(indexes));
            policy->vtbl->map_pixels(policy, queries[0], count, 3,
                                     indexes, 1, NULL);
            for (i = 0; i < count; ++i) {
                expected = ordered_exact_byte_oracle(palette[0], ncolors,
                                                     queries[i]);
                if (indexes[i] != expected) {
                    fprintf(stderr, "vptree cold8 query %d: %d != %d\n",
                            (int)i, (int)indexes[i], expected);
                    goto end;
                }
            }
        }
    }
    result = EXIT_SUCCESS;
end:
    policy->vtbl->unref(policy);
    sixel_allocator_unref(allocator);
    return result;
}

static int
vptree_cell_seed_exact(void)
{
    static unsigned char const queries[][3] = {
        {8, 0, 0}, {4, 0, 0}, {1, 0, 0}, {4, 0, 0}
    };
    sixel_lookup_policy_prepare_request_t request;
    sixel_lookup_policy_interface_t *policy;
    sixel_allocator_t *allocator;
    unsigned char palette[64][3];
    size_t i;
    int expected, actual, result;

    if (SIXEL_FAILED(sixel_allocator_new(&allocator, NULL, NULL, NULL,
                                         NULL))) {
        return EXIT_FAILURE;
    }
    policy = ordered_exact_create("lookup/vptree.8bit", allocator);
    if (policy == NULL) {
        sixel_allocator_unref(allocator);
        return EXIT_FAILURE;
    }
    memset(palette, 128, sizeof(palette));
    memset(palette[5], 0, 3);
    memset(palette[10], 0, 3);
    palette[10][0] = 8;
    memset(&request, 0, sizeof(request));
    request.palette = palette[0];
    request.depth = 3;
    request.reqcolor = 64;
    request.pixelformat = SIXEL_PIXELFORMAT_RGB888;
    request.allocator = allocator;
    result = EXIT_FAILURE;
    if (SIXEL_FAILED(policy->vtbl->prepare(policy, &request))) {
        goto end;
    }

    /* The first miss teaches index 10. The next miss has a distant
     * caller hint and must still find the lower-index tie at index 5.
     * The last query is an exact memo hit and skips the cell entirely. */
    for (i = 0; i < sizeof(queries) / sizeof(queries[0]); ++i) {
        fprintf(stderr, "vptree-cell-case=%d\n", (int)i);
        actual = policy->vtbl->map_pixel_hint(policy, queries[i], 63);
        expected = ordered_exact_byte_oracle(palette[0], 64, queries[i]);
        if (actual != expected) {
            goto end;
        }
    }
    result = EXIT_SUCCESS;
end:
    policy->vtbl->unref(policy);
    sixel_allocator_unref(allocator);
    return result;
}

static int
ordered_exact_key_compare(void const *left, void const *right)
{
    uint32_t a, b;

    a = *(uint32_t const *)left;
    b = *(uint32_t const *)right;
    return (a > b) - (a < b);
}

static int
ordered_exact_distance_rows(void)
{
    static int const sizes[] = {1, 3, 4, 5, 6, 7, 63, 64, 65, 255, 256};
    unsigned char palette[SIXEL_PALETTE_MAX * 3];
    uint32_t packed[SIXEL_PALETTE_MAX];
    uint32_t expected[SIXEL_PALETTE_MAX];
    uint32_t actual[SIXEL_PALETTE_MAX + 2];
    size_t size;
    int ncolors, row, index, mode, dotprod, r, g, b;

    dotprod = 0;
#if SIXEL_SIMD_NEON_DOTPROD
    dotprod = sixel_cpu_neon_dotprod_available();
#endif
    fprintf(stderr, "distance-row dotprod-available=%d\n", dotprod);
    for (size = 0; size < sizeof(sizes) / sizeof(sizes[0]); ++size) {
        ncolors = sizes[size];
        ordered_exact_palette(palette, ncolors, 19);
        /* Include maximum distance, tied keys, and a duplicate at the tail. */
        memset(palette, 0, 3);
        if (ncolors >= 3) {
            memset(palette + 3, 255, 3);
            memset(palette + 3 * (ncolors - 1), 0, 3);
        }
        sixel_lookup_ordered_pack_palette(palette, ncolors, packed);
        for (row = 0; row < ncolors; ++row) {
            for (index = 0; index < ncolors; ++index) {
                r = (int)palette[3 * row] - palette[3 * index];
                g = (int)palette[3 * row + 1] - palette[3 * index + 1];
                b = (int)palette[3 * row + 2] - palette[3 * index + 2];
                expected[index] = ((uint32_t)(r * r + g * g + b * b) << 8)
                    | (uint32_t)index;
            }
            qsort(expected, (size_t)ncolors, sizeof(expected[0]),
                  ordered_exact_key_compare);
            for (mode = 0; mode <= dotprod; ++mode) {
                /* Poison every slot with an impossible distance in radix
                 * bin three, so missing writes cannot reuse prior keys. */
                for (index = 0; index < ncolors; ++index) {
                    actual[index + 1] = 0x03000000U;
                }
                actual[0] = 0xdeadbeefU;
                actual[ncolors + 1] = 0xdeadbeefU;
                sixel_lookup_ordered_row(palette, ncolors, row, actual + 1,
                                         mode ? packed : NULL);
                if (actual[0] != 0xdeadbeefU
                        || actual[ncolors + 1] != 0xdeadbeefU
                        || memcmp(actual + 1, expected,
                                  (size_t)ncolors * sizeof(expected[0])) != 0) {
                    fprintf(stderr, "distance row colors=%d row=%d mode=%d\n",
                            ncolors, row, mode);
                    return EXIT_FAILURE;
                }
            }
        }
    }
    return EXIT_SUCCESS;
}

int
test_lookup_0039_ordered_exact(int argc, char **argv)
{
    static int const sizes[] = {1, 2, 7, 33, 64, 129, 200, 256};
    sixel_allocator_t *allocator;
    char const *class_name;
    int is_float;
    size_t i;
    int ok;

    if (argc > 1 && strcmp(argv[1], "distance-rows") == 0) {
        return ordered_exact_distance_rows();
    }
    if (argc > 1 && strcmp(argv[1], "vptree-dotprod-hint") == 0) {
        return vptree_dotprod_hint_exact();
    }
    if (argc > 1 && strcmp(argv[1], "vptree-cell-seed") == 0) {
        return vptree_cell_seed_exact();
    }
    if (argc > 2 && strcmp(argv[1], "vptree-cold8") == 0) {
        return vptree_cold8_exact(strcmp(argv[2], "i8mm") == 0);
    }
    allocator = NULL;
    is_float = argc > 1 && strcmp(argv[1], "float") == 0;
    class_name = is_float ? "lookup/ordered.float32" : "lookup/ordered.8bit";
    if (argc > 1 && strcmp(argv[1], "vptree-byte") == 0) {
        class_name = "lookup/vptree.8bit";
    }
    if (SIXEL_FAILED(sixel_allocator_new(&allocator, NULL, NULL, NULL,
                                         NULL))) {
        return EXIT_FAILURE;
    }
    ok = 1;
    for (i = 0; ok && i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        ok = ordered_exact_run(allocator, class_name, is_float, sizes[i]);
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
