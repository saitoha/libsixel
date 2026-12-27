/* SPDX-License-Identifier: MIT */
#include "config.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/compat_stub.h"
#include "src/palette-bin-histogram.h"
#include "src/palette-common-merge.h"
#if defined(HAVE_METAL)
#include "src/frame-private.h"
#include "src/palette.h"
#include "src/palette-kmeans-metal-float32-refine.h"
#endif
#include "src/palette-kmeans-refine.h"
#include "src/palette-resident-vulkan-8bit.h"

/* Emit the minimum eligible Q10 sample population. Using the CLI resizer
 * would round-trip the profile and change the exact binary32 coordinates. */
static int
test_kmgpu_emit_q10_tiff(void)
{
    static unsigned char const header[] = {
        'I', 'I', 42, 0, 8, 0, 0, 0, 11, 0,
        0, 1, 4, 0, 1, 0, 0, 0, 128, 0, 0, 0, /* Width */
        1, 1, 4, 0, 1, 0, 0, 0, 128, 0, 0, 0, /* Height */
        2, 1, 3, 0, 3, 0, 0, 0, 146, 0, 0, 0, /* BitsPerSample */
        3, 1, 3, 0, 1, 0, 0, 0, 1, 0, 0, 0,   /* Compression */
        6, 1, 3, 0, 1, 0, 0, 0, 2, 0, 0, 0,   /* Photometric */
        17, 1, 4, 0, 1, 0, 0, 0, 158, 0, 0, 0, /* StripOffsets */
        21, 1, 3, 0, 1, 0, 0, 0, 3, 0, 0, 0,  /* SamplesPerPixel */
        22, 1, 4, 0, 1, 0, 0, 0, 128, 0, 0, 0, /* RowsPerStrip */
        23, 1, 4, 0, 1, 0, 0, 0, 0, 0, 3, 0,  /* StripByteCounts */
        28, 1, 3, 0, 1, 0, 0, 0, 1, 0, 0, 0,  /* PlanarConfiguration */
        83, 1, 3, 0, 3, 0, 0, 0, 152, 0, 0, 0, /* SampleFormat */
        0, 0, 0, 0, 32, 0, 32, 0, 32, 0, 3, 0, 3, 0, 3, 0
    };
    static unsigned int const strides[3] = {13u, 29u, 41u};
    static unsigned int const rows[3] = {17u, 7u, 3u};
    static unsigned int const endpoint[3] = {0u, 1024u, 512u};
    unsigned char row[128 * 3 * 4];
    unsigned char colors[16][3 * 4];
    uint32_t bits;
    float coordinate;
    unsigned int x;
    unsigned int y;
    unsigned int i;
    unsigned int c;
    unsigned int value;

    if (sizeof(float) != sizeof(bits) ||
            fwrite(header, 1, sizeof(header), stdout) != sizeof(header))
        return EXIT_FAILURE;
    for (y = 0u; y < 16u; ++y) {
        for (x = 0u; x < 16u; ++x) {
            i = y * 16u + x;
            for (c = 0u; c < 3u; ++c) {
                value = i < 12u ? 1023u : i == 12u ? endpoint[c] :
                    (strides[c] * i + rows[c] * y) % 1024u;
                coordinate = (float)value / 1024.0f;
                memcpy(&bits, &coordinate, sizeof(bits));
                colors[x][4u * c] = (unsigned char)bits;
                colors[x][4u * c + 1u] = (unsigned char)(bits >> 8u);
                colors[x][4u * c + 2u] = (unsigned char)(bits >> 16u);
                colors[x][4u * c + 3u] = (unsigned char)(bits >> 24u);
            }
        }
        for (x = 0u; x < 128u; ++x)
            memcpy(row + 12u * x, colors[x / 8u], sizeof(colors[0]));
        for (i = 0u; i < 8u; ++i) {
            if (fwrite(row, 1, sizeof(row), stdout) != sizeof(row))
                return EXIT_FAILURE;
        }
    }
    return fflush(stdout) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

int
test_kmgpu_emit_raster(int argc, char **argv)
{
    unsigned char tga_header[18] = {
        0, 0, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 30, 224, 16, 32, 40
    };
    unsigned char row[7680 * 3];
    unsigned char packets[12][64 * 5];
    int small;
    uint32_t state;
    int i;
    int x;
    int y;
    int v;

    if (argc != 2)
        return EXIT_FAILURE;
    if (strcmp(argv[1], "q10") == 0)
        return test_kmgpu_emit_q10_tiff();
    if (strcmp(argv[1], "adaptive") == 0) {
        /* The dark ramp and bright stripes activate the range policy. */
        puts("P3\n64 64\n255");
        for (y = 0; y < 64; ++y) {
            for (x = 0; x < 64; ++x) {
                v = x < 61 ? (x + y) % 24 :
                    x == 61 ? 244 : x == 62 ? 250 : 255;
                printf("%d %d %d\n", v, v, v);
            }
        }
    } else if (strcmp(argv[1], "continued") == 0) {
        puts("P3\n129 129\n255");
        for (i = 0; i < 256; ++i)
            puts("13 29 41");
        for (i = 0; i < 4097; ++i)
            printf("%d %d 0\n", 13 + i % 3, 29 + i % 3);
        state = 1u;
        for (i = 0; i < (129 * 129 - 256 - 4097) * 3; ++i) {
            state = state * 1664525u + 1013904223u;
            printf("%u\n", (unsigned int)(state >> 24));
        }
    } else if (strcmp(argv[1], "large") == 0) {
        puts("P3\n512 384\n255");
        for (i = 0; i < 32768; ++i)
            puts("13 29 41");
        for (i = 0; i < 512 * 384 - 32768; ++i)
            printf("%d %d %d\n", 13 * i % 256, 29 * i % 256, 41 * i % 256);
    } else if (strcmp(argv[1], "8k") == 0) {
        puts("P6\n7680 4320\n255");
        for (x = 0; x < 7680; ++x) {
            v = x / 120;
            row[3 * x] = (unsigned char)(13 + v);
            row[3 * x + 1] = (unsigned char)(10 + (29 + v * 3) % 228);
            row[3 * x + 2] = (unsigned char)(10 + (41 + v * 5) % 226);
        }
        for (y = 0; y < 4320; ++y) {
            if (fwrite(row, 1, sizeof(row), stdout) != sizeof(row))
                return EXIT_FAILURE;
        }
    } else if (strcmp(argv[1], "8k-masked") == 0 ||
               strcmp(argv[1], "window-masked") == 0) {
        /* 480 x 288 spans two Vulkan contribution windows. */
        small = strcmp(argv[1], "window-masked") == 0;
        if (small) {
            tga_header[12] = 224;
            tga_header[13] = 1;
            tga_header[14] = 32;
            tga_header[15] = 1;
        }
        /* Each packet encodes 120 identical BGRA pixels. */
        for (y = 0; y < 12; ++y) {
            for (v = 0; v < 64; ++v) {
                i = v * 5;
                packets[y][i] = 247;
                packets[y][i + 1] =
                    (unsigned char)(13 + (41 + v * 11 + y * 7) % 230);
                packets[y][i + 2] =
                    (unsigned char)(12 + (29 + v * 7 + y * 5) % 231);
                packets[y][i + 3] =
                    (unsigned char)(10 + (13 + v * 3 + y * 3) % 235);
                packets[y][i + 4] = (unsigned char)(
                    (v + y / 3) % 4 == 0 ? 0 :
                    (v + y) % 7 == 0 ? 129 : 255);
            }
        }
        if (fwrite(tga_header, 1, sizeof(tga_header), stdout) !=
                sizeof(tga_header))
            return EXIT_FAILURE;
        for (y = 0; y < (small ? 288 : 4320); ++y) {
            if (fwrite(packets[y % 12], 5, small ? 4 : 64, stdout) !=
                    (small ? 4u : 64u))
                return EXIT_FAILURE;
        }
    } else {
        return EXIT_FAILURE;
    }
    return fflush(stdout) == 0 && !ferror(stdout) ? EXIT_SUCCESS
                                                  : EXIT_FAILURE;
}

int
test_kmgpu_restart_trace(int argc, char **argv)
{
    char line[512];
    char const *record;
    unsigned int requested;
    unsigned int completed;
    unsigned int winner;
    double first;
    double best;

    (void)argc;
    (void)argv;
    while (fgets(line, sizeof(line), stdin) != NULL) {
        record = strstr(line, "LSXKMF32RESTART1|");
        if (record != NULL &&
                sixel_compat_sscanf(record,
                    "LSXKMF32RESTART1|requested=%u|completed=%u|"
                    "winner=%u|first_sse=%lf|best_sse=%lf", &requested,
                    &completed, &winner, &first, &best) == 5 &&
                requested == 32 && completed == 32 &&
                winner > 1 && winner <= 32 && best < first) {
            return EXIT_SUCCESS;
        }
    }
    return EXIT_FAILURE;
}

int
test_kmgpu_available(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return sixel_kmeans_gpu_is_available() ? EXIT_SUCCESS : 77;
}

int
test_kmeans_sparse_soft_moments(int argc, char **argv)
{
    sixel_palette_bin_histogram_t cpu, sparse;
    sixel_palette_bin_entry_t const *entry, *reference;
    sixel_allocator_t *allocator;
    uint32_t state;
    double sample[3], mapped[3];
    unsigned int slots, i, pass, c;
    int result;

    (void)argc;
    (void)argv;
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return EXIT_FAILURE;
    sixel_palette_bin_histogram_clear(&cpu);
    sixel_palette_bin_histogram_clear(&sparse);
    result = EXIT_FAILURE;
    if (sixel_palette_bin_histogram_init(&cpu, 65536u, 8u, allocator) !=
            SIXEL_OK ||
            sixel_palette_bin_histogram_init_sparse(&sparse, 65536u, 8u,
                allocator) != SIXEL_OK)
        goto cleanup;
    slots = sparse.capacity;
    /* Revisit the same fractional addresses with different coordinates
     * after growth. Negative sums and cancellation exercise FP64 rounding. */
    for (pass = 0u; pass < 3u; ++pass) {
        state = 314159265u;
        for (i = 0u; i < 2400u; ++i) {
            for (c = 0u; c < 3u; ++c) {
                state ^= state << 13u;
                state ^= state >> 17u;
                state ^= state << 5u;
                mapped[c] = (double)(state >> 16u) / 65535.0;
                sample[c] = (mapped[c] - 0.55) * (pass == 1u ? -1.01 : 1.0);
            }
            if (sixel_palette_bin_histogram_add_soft_trilinear(&cpu,
                    sample, mapped, 1.0, allocator) != SIXEL_OK ||
                    sixel_palette_bin_histogram_add_soft_trilinear(&sparse,
                        sample, mapped, 1.0, allocator) != SIXEL_OK)
                goto cleanup;
        }
    }
    if (sparse.size != cpu.size || sparse.capacity <= slots ||
            sparse.capacity >= cpu.capacity || sparse.reference_mask !=
                cpu.mask)
        goto cleanup;
    for (i = 0u; i < sparse.capacity; ++i) {
        entry = sparse.entries + i;
        if (entry->weight == 0.0)
            continue;
        if (entry->reference_slot >= cpu.capacity)
            goto cleanup;
        reference = cpu.entries + entry->reference_slot;
        if (entry->key != reference->key ||
                memcmp(&entry->weight, &reference->weight,
                       sizeof(entry->weight)) != 0 ||
                memcmp(entry->sum, reference->sum, sizeof(entry->sum)) != 0) {
            fprintf(stderr, "Soft histogram differs at reference slot %u\n",
                    entry->reference_slot);
            goto cleanup;
        }
    }
    result = EXIT_SUCCESS;
cleanup:
    sixel_palette_bin_histogram_dispose(&sparse, allocator);
    sixel_palette_bin_histogram_dispose(&cpu, allocator);
    sixel_allocator_unref(allocator);
    return result;
}

int
test_kmgpu_icc_soft_moments(int argc, char **argv)
{
#if defined(HAVE_METAL)
    sixel_palette_bin_histogram_t cpu, metal;
    sixel_palette_bin_entry_t const *entry, *reference;
    sixel_palette_binning_state_t binning;
    sixel_filter_binning_config_t config;
    sixel_palette_icc_samples_t icc;
    sixel_palette_icc_sample_cache_t cache;
    sixel_color_def_t *linear;
    sixel_allocator_t *allocator;
    unsigned char *mask;
    float *pixels, converted[3];
    double sample[3], mapped[3];
    uint32_t state;
    unsigned int i, c, pass, slot, bits, patterned, count, expected;
    unsigned int cluster[3], group, visible;
    double coordinate;
    float jitter;
    int result, interleaved, selective, concentrated, paged, tail, compact;

    if (test_kmgpu_available(argc, argv) != EXIT_SUCCESS)
        return 77;
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return EXIT_FAILURE;
    result = EXIT_FAILURE;
    linear = sixel_color_def_new_named("srgb-linear");
    interleaved = argc == 2 && strcmp(argv[1], "interleaved") == 0;
    patterned = interleaved ? (1u << 17u) : (1u << 20u);
    selective = argc == 2 && strcmp(argv[1], "selective") == 0;
    concentrated = argc == 2 && strcmp(argv[1], "concentrated") == 0;
    paged = argc == 2 && strcmp(argv[1], "paged") == 0;
    compact = argc == 2 && strcmp(argv[1], "compact") == 0;
    tail = compact || (argc == 2 && strcmp(argv[1], "tail") == 0);
    count = patterned + 12000u;
    expected = 131072u;
    if (tail) {
        patterned = 0u;
        count = 60075u;
    } else if (selective || concentrated || paged) {
        patterned = 0u;
        count = paged ? 69000u : 68000u;
        expected = paged ? 131072u : 524288u;
    }
    pixels = malloc(count * 3u * sizeof(float));
    mask = malloc(count);
    sixel_palette_bin_histogram_clear(&cpu);
    sixel_palette_bin_histogram_clear(&metal);
    if (linear == NULL || pixels == NULL || mask == NULL)
        goto cleanup;

    memset(&config, 0, sizeof(config));
    memset(&binning, 0, sizeof(binning));
    icc.source = linear;
    icc.destination = linear;
    icc.linearize = 0;
    config.icc_samples = &icc;
    config.binning = &binning;
    binning.grid_map = SIXEL_PALETTE_BINNING_GRID_UNIFORM;
    for (c = 0u; c < 3u; ++c) {
        config.scale[c] = 73.0;
        config.offset[c] = 117.75;
    }
    state = 314159265u;
    for (i = 0u; i < count; ++i) {
        mask[i] = i % (tail ? 4u : 19u) == 0u;
        config.visible_sample_count += mask[i] == 0u;
        /* The prefix crosses power-of-two boundaries in common bins.
         * The interleaved case alternates both signs there, then ends
         * with enough distinct colors to exercise the hash window. */
        pass = interleaved ? (i & 3u) : (i >> 17u);
        visible = 0u;
        if (paged || tail) {
            group = i % 30u;
            if (tail) {
                visible = (i / 4u) * 3u + (i % 4u ? i % 4u - 1u : 0u);
                group = visible % (compact ? 23u : 16u);
                /* Keep eight short lists alongside the 128 dense lists
                 * in the second window to exercise the decision boundary. */
                if (!compact && visible >= 32768u &&
                        (visible - 32768u) % 171u == 0u)
                    group = 16u;
            }
            cluster[0] = group % 5u;
            cluster[1] = group / 5u % 3u;
            cluster[2] = group / 15u;
        }
        for (c = 0u; c < 3u; ++c) {
            if (paged || tail) {
                /* Distinct trilinear neighborhoods give eight lists each.
                 * Jitter stays inside a cell. */
                coordinate = 19.375 + 9.0 * cluster[c];
                jitter = (float)(i + 1u) * 0x1p-26f;
                if (compact && visible >= 32768u && group == 0u && c == 0u) {
                    /* The shared bin receives different corner ordinals
                     * on opposite sides of the cell boundary. */
                    coordinate = 19.0;
                    if ((visible / 23u) & 1u)
                        jitter = -jitter;
                }
                pixels[3u * i + c] = (float)((coordinate * (255.0 / 127.0) -
                    config.offset[c]) / config.scale[c]) + jitter;
                continue;
            }
            if (i < patterned) {
                pixels[3u * i + c] = (float)(1u + c) * 0x1.3bc79p-11f *
                    ((pass & 1u) ? -1.03125f : 1.0f);
                if (interleaved && (pass & 2u))
                    pixels[3u * i + c] *= 1.015625f;
                continue;
            }
            /* Distinct signed values revisit the same bins across both
             * windows, interspersed with the ordinary short hash lists. */
            if ((selective && (i % 128u) < 2u) ||
                    (concentrated && (i % 8u) < 2u)) {
                pixels[3u * i + c] = (float)c * 0x1p-12f +
                    ((i & 1u) ? -1.0f : 1.0f) * (float)(i + 1u) * 0x1p-28f;
                continue;
            }
            state ^= state << 13u;
            state ^= state >> 17u;
            state ^= state << 5u;
            pixels[3u * i + c] = (float)(state >> 8u) * 0x1p-22f - 1.5f;
        }
    }

    for (bits = 7u; bits <= ((concentrated || paged || tail) ? 7u : 8u);
            ++bits) {
        if (sixel_palette_bin_histogram_init(&cpu, expected, bits,
                                            allocator) != SIXEL_OK ||
                sixel_palette_bin_histogram_init_sparse(&metal, expected,
                    bits, allocator) != SIXEL_OK)
            goto cleanup;
        cache.valid = 0;
        for (i = 0u; i < count; ++i) {
            if (mask[i])
                continue;
            if (sixel_palette_read_icc_sample(converted, pixels + 3u * i,
                    &icc, &cache) != SIXEL_OK)
                goto cleanup;
            for (c = 0u; c < 3u; ++c) {
                sample[c] = converted[c];
                mapped[c] = sixel_palette_bin_map_sample_to_unit(sample[c],
                    1, c, config.scale, config.offset, binning.grid_map);
            }
            if (sixel_palette_bin_histogram_add_soft_trilinear(&cpu, sample,
                    mapped, 1.0, allocator) != SIXEL_OK)
                goto cleanup;
        }
        if (sixel_kmeans_metal_icc_soft_bins(&metal, pixels, mask, count,
                &config, allocator) != SIXEL_OK ||
                metal.size != cpu.size ||
                (!(paged || tail) && metal.capacity <= 8192u) ||
                metal.reference_mask != cpu.mask)
            goto cleanup;
        for (slot = 0u; slot < metal.capacity; ++slot) {
            entry = metal.entries + slot;
            if (entry->weight == 0.0)
                continue;
            if (entry->reference_slot >= cpu.capacity)
                goto cleanup;
            reference = cpu.entries + entry->reference_slot;
            if (entry->key != reference->key ||
                    memcmp(&entry->weight, &reference->weight,
                           sizeof(entry->weight)) != 0 ||
                    memcmp(entry->sum, reference->sum, sizeof(entry->sum))) {
                fprintf(stderr, "%u-bit ICC moments differ at slot %u\n",
                        bits, entry->reference_slot);
                goto cleanup;
            }
        }
        sixel_palette_bin_histogram_dispose(&metal, allocator);
        sixel_palette_bin_histogram_dispose(&cpu, allocator);
    }
    result = EXIT_SUCCESS;
cleanup:
    sixel_palette_bin_histogram_dispose(&metal, allocator);
    sixel_palette_bin_histogram_dispose(&cpu, allocator);
    free(mask);
    free(pixels);
    if (linear != NULL)
        sixel_color_def_free(linear);
    sixel_allocator_unref(allocator);
    return result;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}

int
test_kmgpu_soft_q31_moments(int argc, char **argv)
{
#if defined(HAVE_METAL)
    sixel_palette_bin_histogram_t cpu, metal;
    sixel_allocator_t *allocator;
    double *samples, sample[3], mapped[3];
    float *fp32, *pixel;
    double const scale[3] = {255.0, 255.0, 255.0};
    double const offset[3] = {0.0, 0.0, 0.0};
    unsigned int const mixed[3][3] = {{13u, 29u, 0u}, {14u, 30u, 0u},
                                     {12u, 28u, 0u}};
    uint32_t state;
    size_t expected, limit;
    unsigned int i, c, bits, slot, count, value;
    int batched, native_fp32;
    int result;
    SIXELSTATUS status;

    if (test_kmgpu_available(argc, argv) != EXIT_SUCCESS)
        return 77;
    count = 16385u;
    if (argc == 2 && strcmp(argv[1], "batches") == 0)
        count = 524289u;
    if (argc == 2 && strcmp(argv[1], "full-hd") == 0)
        count = 1920u * 1080u;
    if (argc == 2 && strcmp(argv[1], "4k") == 0)
        count = 3840u * 2160u;
    if (argc == 2 && strcmp(argv[1], "8k") == 0)
        count = 7680u * 4320u;
    native_fp32 = count >= 3840u * 2160u;
    batched = count > 16385u;
    status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
    if (SIXEL_FAILED(status))
        return EXIT_FAILURE;
    sixel_palette_bin_histogram_clear(&cpu);
    sixel_palette_bin_histogram_clear(&metal);
    samples = NULL;
    /* Fixture storage intentionally exceeds the allocator's single-buffer
     * limit at 8K. The production path borrows a prepared working frame. */
    fp32 = malloc(count * 3u * sizeof(float));
    result = EXIT_FAILURE;
    if (fp32 == NULL)
        goto cleanup;
    state = 314159265u;
    /* Include repeated and singleton runs, zero-weight corners, and an
     * incomplete sort tile. The high bytes of the PRNG form RGB888 colors. */
    for (i = 0u; i < count; ++i) {
        pixel = fp32 + 3u * i;
        if (i > 0u && i % 16u == 0u) {
            memcpy(pixel, pixel - 3u, 3u * sizeof(float));
            continue;
        }
        for (c = 0u; c < 3u; ++c) {
            state ^= state << 13u;
            state ^= state >> 17u;
            state ^= state << 5u;
            value = state >> 24u;
            if (batched)
                value &= 0xf0u;
            pixel[c] = (float)((double)value / 255.0);
        }
    }
    /* Exercise the short reducer and a run crossing a continuation pass. */
    for (i = 1u; i <= 4353u; ++i) {
        pixel = fp32 + 3u * i;
        pixel[0] = i <= 256u ? (float)(13.0 / 255.0) : (float)(220.0 / 255.0);
        pixel[1] = i <= 256u ? (float)(29.0 / 255.0) : (float)(173.0 / 255.0);
        pixel[2] = i <= 256u ? (float)(41.0 / 255.0) : (float)(131.0 / 255.0);
    }
    /* Interleave nearby colors in one long bin, including a zero channel. */
    for (; i <= 8706u; ++i)
        for (c = 0u; c < 3u; ++c)
            fp32[3u * i + c] = (float)(mixed[i % 3u][c] / 255.0);
    fp32[0] = 0.0f;
    fp32[1] = 1.0f;
    fp32[2] = (float)(1.0 / 255.0);
    /* The ninth batch is a singleton in bins already populated earlier.
     * Its products must be rounded against the carried FP64 accumulators. */
    if (count == 524289u)
        memcpy(fp32 + 3u * (count - 1u), fp32 + 3u, 3u * sizeof(float));
    if (count == 7680u * 4320u) {
        /* Reserve new corner keys in the last, partial batch. */
        pixel = fp32 + 3u * (count - 1u);
        pixel[0] = (float)(241.0 / 255.0);
        pixel[1] = (float)(123.0 / 255.0);
        pixel[2] = (float)(7.0 / 255.0);
    }
    if (!native_fp32) {
        samples = sixel_allocator_malloc(allocator,
                                         count * 3u * sizeof(double));
        if (samples == NULL)
            goto cleanup;
        for (i = 0u; i < count * 3u; ++i)
            samples[i] = fp32[i];
    }

    expected = count * 8u;
    limit = sixel_palette_bin_histogram_entry_limit();
    if (expected > limit)
        expected = limit;
    for (bits = batched ? 8u : 4u; bits <= 8u; ++bits) {
        if (sixel_palette_bin_histogram_init(&cpu, expected, bits,
                                            allocator) != SIXEL_OK ||
                sixel_palette_bin_histogram_init(&metal, expected, bits,
                                                 allocator) != SIXEL_OK)
            goto cleanup;
        for (i = 0u; i < count; ++i) {
            for (c = 0u; c < 3u; ++c) {
                sample[c] = fp32[3u * i + c];
                mapped[c] = sixel_palette_bin_map_sample_to_unit(sample[c],
                    1, c, scale, offset, SIXEL_PALETTE_BINNING_GRID_UNIFORM);
            }
            if (sixel_palette_bin_histogram_add_soft_trilinear(&cpu,
                    sample, mapped, 1.0, allocator) != SIXEL_OK)
                goto cleanup;
        }
        if (sixel_kmeans_metal_soft_bins(&metal,
                native_fp32 ? (void const *)fp32 : samples, count,
                native_fp32) != SIXEL_OK ||
                metal.size != cpu.size || metal.capacity != cpu.capacity)
            goto cleanup;
        for (slot = 0u; slot < cpu.capacity; ++slot) {
            if (cpu.entries[slot].weight != metal.entries[slot].weight ||
                    cpu.entries[slot].key != metal.entries[slot].key ||
                    memcmp(cpu.entries[slot].sum, metal.entries[slot].sum,
                           sizeof(mapped)) != 0) {
                fprintf(stderr, "%u-bit Q31 histogram differs at slot %u\n",
                        bits, slot);
                goto cleanup;
            }
        }
        sixel_palette_bin_histogram_dispose(&metal, allocator);
        sixel_palette_bin_histogram_dispose(&cpu, allocator);
    }
    result = EXIT_SUCCESS;
cleanup:
    sixel_palette_bin_histogram_dispose(&metal, allocator);
    sixel_palette_bin_histogram_dispose(&cpu, allocator);
    sixel_allocator_free(allocator, samples);
    free(fp32);
    sixel_allocator_unref(allocator);
    return result;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}

int
test_gpu_ward_available(int argc, char **argv)
{
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
    unsigned long target;
    char *end;
    unsigned int count;
    sixel_ward_gpu_status_t status;

    if (argc != 2)
        return EXIT_FAILURE;
    target = strtoul(argv[1], &end, 10);
    if (*end != '\0' || !target || target > SIXEL_PALETTE_MAX)
        return EXIT_FAILURE;
    count = sixel_final_merge_target((unsigned int)target,
                                    SIXEL_FINAL_MERGE_WARD);
#if defined(HAVE_METAL)
    status = sixel_ward_metal_check(count);
#else
    status = sixel_ward_vulkan_check(count);
#endif
    if (status == SIXEL_WARD_GPU_ERROR) {
        fprintf(stderr, "Could not prepare GPU Ward for %u clusters\n", count);
        return EXIT_FAILURE;
    }
    return status == SIXEL_WARD_GPU_READY ? EXIT_SUCCESS : 77;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}

int
test_kmgpu_resident_available(int argc, char **argv)
{
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
    sixel_vk_runtime_t *runtime;
    sixel_vk_buffer_t staging;
    SIXELSTATUS status;
    int ready;

    if (argc > 1 && strcmp(argv[1], "ward") == 0) {
        memset(&staging, 0, sizeof(staging));
        sixel_vk_lock();
        runtime = sixel_vk_runtime_get_locked();
        ready = runtime != NULL && runtime->shader_int64 &&
            runtime->properties.limits.maxComputeSharedMemorySize >= 49152u &&
            runtime->properties.limits.maxPerStageDescriptorStorageBuffers
                >= 16u &&
            runtime->properties.limits.maxDescriptorSetStorageBuffers >= 16u &&
            sixel_vk_heckbert_threads(runtime) != 0u;
        if (ready) {
            status = sixel_vk_buffer_reserve_host_cached(runtime,
                &staging, 4096u);
            sixel_vk_buffer_release(runtime, &staging);
            ready = status == SIXEL_OK;
        }
        sixel_vk_unlock();
        if (!ready)
            return 77;
    }
#endif
    return test_kmgpu_available(argc, argv);
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
typedef struct resident_sink {
    uint64_t hash;
    size_t length;
} resident_sink_t;

static int
resident_write(char *bytes, int length, void *context)
{
    resident_sink_t *sink;
    int i;

    sink = context;
    for (i = 0; i < length; ++i) {
        sink->hash = (sink->hash ^ (unsigned char)bytes[i]) *
            UINT64_C(1099511628211);
    }
    sink->length += (size_t)length;
    return length;
}
#endif

static int
test_resident_playback(int heckbert, int ward)
{
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
    static struct {
        int option;
        char const *value;
    } const options[] = {
        { SIXEL_OPTFLAG_GPU_POLICY, "force" },
        /* Keep the output schedule identical for direct and queued calls. */
        { SIXEL_OPTFLAG_THREADING_POLICY, "greedy:global_budget=1" },
        { SIXEL_OPTFLAG_PRECISION_POLICY, "8bit" },
        { SIXEL_OPTFLAG_SAMPLING_POLICY, "adaptive-grid:solid=off" },
        { SIXEL_OPTFLAG_LUT_POLICY, "6bit" },
        { SIXEL_OPTFLAG_DIFFUSION, "none" },
        { SIXEL_OPTFLAG_COLORS, "32" },
        { SIXEL_OPTFLAG_COVER_POLICY, "edges:cover_mode=soft:cover_grow=1" },
        { SIXEL_OPTFLAG_SNAP_POLICY, "reversible:rate=0.5" }
    };
    unsigned char rgb[32u * 32u * 3u];
    sixel_encoder_t *encoder;
    sixel_output_t *direct;
    sixel_output_t *queued;
    sixel_frame_t *frame;
    sixel_playback_t *playback;
    sixel_playback_config_t config;
    resident_sink_t sink[2];
    sixel_gpu_statistics_t before, after;
    size_t i;
    SIXELSTATUS status;
    int result;
#if defined(HAVE_METAL)
    sixel_frame_t *metal_frame;
    sixel_output_t *metal_output;
    resident_sink_t metal_sink;
    void *metal_storage;
    unsigned char *metal_rgb;
#endif
#endif

    (void)heckbert;
    (void)ward;
#if !defined(HAVE_METAL) && !defined(HAVE_VULKAN)
    return 77;
#else
    if (!sixel_kmeans_gpu_is_available())
        return 77;
    encoder = NULL;
    direct = NULL;
    queued = NULL;
    frame = NULL;
    playback = NULL;
    memset(sink, 0, sizeof(sink));
    result = EXIT_FAILURE;
#if defined(HAVE_METAL)
    metal_frame = NULL;
    metal_output = NULL;
    metal_storage = NULL;
    metal_rgb = NULL;
    memset(&metal_sink, 0, sizeof(metal_sink));
#endif
    for (i = 0; i < sizeof(rgb) / 3u; ++i) {
        rgb[3u*i] = (unsigned char)(i * 7u);
        rgb[3u*i+1] = (unsigned char)(i / 5u);
        rgb[3u*i+2] = (unsigned char)(i / 13u + i * 29u);
    }

#define RESIDENT_CHECK(call) do { \
    status = (call); \
    if (status != SIXEL_OK) { \
        fprintf(stderr, "%s: 0x%x %s\n", #call, (unsigned int)status, \
                sixel_helper_get_additional_message()); \
        goto end; \
    } \
} while (0)
    RESIDENT_CHECK(sixel_encoder_new(&encoder, NULL));
#if defined(HAVE_METAL)
    if (heckbert && !ward) {
        RESIDENT_CHECK(sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_VERBOSE,
                                            NULL));
    }
#endif
    RESIDENT_CHECK(sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_QUANTIZE_MODEL,
        heckbert ? "heckbert" :
            "kmeans:backend=gpu:inittype=pca:binbits=5:iter=6"));
    RESIDENT_CHECK(sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_BINNING_POLICY,
                                        heckbert ? "auto" : "hard"));
    if (heckbert) {
        RESIDENT_CHECK(sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_SELECT_COLOR,
                                            ward ? "center" : "histogram"));
    }
    if (ward) {
        RESIDENT_CHECK(sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_MERGE_POLICY,
                                            "ward"));
    }
    for (i = 0; i < sizeof(options)/sizeof(options[0]); ++i)
        RESIDENT_CHECK(sixel_encoder_setopt(encoder, options[i].option,
                                   options[i].value));
    RESIDENT_CHECK(sixel_output_new(&direct, resident_write, &sink[0], NULL));
    RESIDENT_CHECK(sixel_output_new(&queued, resident_write, &sink[1], NULL));
    RESIDENT_CHECK(sixel_frame_new(&frame, NULL));
    RESIDENT_CHECK(sixel_frame_init_borrowed(frame, rgb, 32, 32,
                                   SIXEL_PIXELFORMAT_RGB888, NULL, -1));
    RESIDENT_CHECK(sixel_gpu_get_statistics(&before));
    RESIDENT_CHECK(sixel_encoder_encode_frame(encoder, frame, direct));
    RESIDENT_CHECK(sixel_gpu_get_statistics(&after));
    if (after.dispatches != before.dispatches + 1u) {
        fprintf(stderr, "direct resident encode must submit once.\n");
        goto end;
    }
    /* Reuse the same caller-owned frame after the direct call. */
    RESIDENT_CHECK(sixel_playback_config_init(&config, sizeof(config)));
    RESIDENT_CHECK(sixel_playback_new(&playback, encoder, queued,
                                      &config, NULL));
    RESIDENT_CHECK(sixel_gpu_get_statistics(&before));
    RESIDENT_CHECK(sixel_playback_submit(playback, frame, SIXEL_PLAYBACK_WAIT,
                                         -1, NULL));
    RESIDENT_CHECK(sixel_playback_drain(playback, -1));
    RESIDENT_CHECK(sixel_gpu_get_statistics(&after));
    if (after.dispatches != before.dispatches + 1u) {
        fprintf(stderr, "queued resident encode must submit once.\n");
        goto end;
    }
    if (!sink[0].length || sink[0].length != sink[1].length ||
            sink[0].hash != sink[1].hash) {
        fprintf(stderr, "direct and queued output differ: %zu vs %zu bytes\n",
                sink[0].length, sink[1].length);
        goto end;
    }
#if defined(HAVE_METAL)
    if (heckbert && !ward) {
        sixel_playback_unref(playback);
        playback = NULL;
        RESIDENT_CHECK(sixel_frame_new(&metal_frame, NULL));
        metal_rgb = sixel_frame_allocate_pixels(metal_frame->allocator,
                                                sizeof(rgb), &metal_storage);
        if (metal_storage == NULL) {
            fprintf(stderr, "unable to allocate Metal RGB888 test input\n");
            goto end;
        }
        memcpy(metal_rgb, rgb, sizeof(rgb));
        RESIDENT_CHECK(sixel_frame_init_borrowed(metal_frame, metal_rgb, 32,
                                    32, SIXEL_PIXELFORMAT_RGB888, NULL, -1));
        metal_frame->metal_pixels = metal_storage;
        metal_storage = NULL;
        metal_rgb = NULL;
        RESIDENT_CHECK(sixel_output_new(&metal_output, resident_write,
                                        &metal_sink, NULL));
        RESIDENT_CHECK(sixel_gpu_get_statistics(&before));
        RESIDENT_CHECK(sixel_encoder_encode_frame(encoder, metal_frame,
                                                 metal_output));
        RESIDENT_CHECK(sixel_gpu_get_statistics(&after));
        if (metal_sink.length != sink[0].length ||
                metal_sink.hash != sink[0].hash ||
                after.dispatches != before.dispatches + 1u) {
            fprintf(stderr, "Metal-backed resident encode differs\n");
            goto end;
        }
    }
#endif
#undef RESIDENT_CHECK
    result = EXIT_SUCCESS;
end:
#if defined(HAVE_METAL)
    if (metal_rgb != NULL)
        sixel_frame_free_pixels(metal_frame->allocator, metal_rgb,
                                 metal_storage);
    sixel_frame_unref(metal_frame);
    sixel_output_unref(metal_output);
#endif
    sixel_playback_unref(playback);
    sixel_frame_unref(frame);
    sixel_output_unref(queued);
    sixel_output_unref(direct);
    sixel_encoder_unref(encoder);
    return result;
#endif
}

#if defined(HAVE_METAL) && SIXEL_ENABLE_THREADS
typedef struct inflight_completion {
    uint64_t completed;
    int failed;
} inflight_completion_t;

static void
inflight_done(sixel_playback_result_t const *result, void *context)
{
    inflight_completion_t *completion;

    completion = context;
    ++completion->completed;
    if (result->sequence != completion->completed ||
            result->status != SIXEL_OK)
        completion->failed = 1;
}

static int
test_kmgpu_inflight_playback(int ward, int wide)
{
    enum { WIDTH = 128, HEIGHT = 96, FRAMES = 8 };
    static struct {
        int option;
        char const *value;
    } const options[] = {
        { SIXEL_OPTFLAG_GPU_POLICY, "force" },
        { SIXEL_OPTFLAG_THREADING_POLICY, "greedy:global_budget=4" },
        { SIXEL_OPTFLAG_PRECISION_POLICY, "float32" },
        { SIXEL_OPTFLAG_SAMPLING_POLICY, "adaptive-grid:solid=off" },
        { SIXEL_OPTFLAG_BINNING_POLICY, "hard" },
        { SIXEL_OPTFLAG_QUANTIZE_MODEL,
            "kmeans:backend=gpu:inittype=pca:binbits=5:iter=6" },
        { SIXEL_OPTFLAG_LUT_POLICY, "none" },
        { SIXEL_OPTFLAG_DIFFUSION, "none" },
        { SIXEL_OPTFLAG_WORKING_COLORSPACE, "srgb" },
        { SIXEL_OPTFLAG_CLUSTERING_COLORSPACE, "srgb" },
        { SIXEL_OPTFLAG_ENCODE_POLICY, "size" },
        { SIXEL_OPTFLAG_COLORS, "16" },
        { SIXEL_OPTFLAG_COVER_POLICY, "off" },
        { SIXEL_OPTFLAG_SNAP_POLICY, "none" }
    };
    sixel_frame_t *frames[FRAMES];
    sixel_color_def_t *linear;
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_playback_t *playback;
    sixel_playback_config_t config;
    resident_sink_t sinks[2];
    inflight_completion_t completion[2];
    void *storage;
    float *rgb, gray;
    unsigned int i, pixel, mode;
    int result;
    SIXELSTATUS status;

    if (!sixel_kmeans_gpu_is_available())
        return 77;
    memset(frames, 0, sizeof(frames));
    memset(sinks, 0, sizeof(sinks));
    memset(completion, 0, sizeof(completion));
    encoder = NULL;
    output = NULL;
    playback = NULL;
    result = EXIT_FAILURE;
    linear = sixel_color_def_new_named("srgb-linear");
    if (linear == NULL)
        goto end;

#define INFLIGHT_CHECK(call) do { \
    status = (call); \
    if (status != SIXEL_OK) { \
        fprintf(stderr, "%s: 0x%x %s\n", #call, (unsigned int)status, \
                sixel_helper_get_additional_message()); \
        goto end; \
    } \
} while (0)
    for (i = 0; i < FRAMES; ++i) {
        INFLIGHT_CHECK(sixel_frame_new(&frames[i], NULL));
        INFLIGHT_CHECK(sixel_frame_alloc_rgbf32_metal(frames[i], WIDTH, HEIGHT,
                                                    linear, &storage));
        rgb = (float *)sixel_frame_get_pixels(frames[i]);
        for (pixel = 0; pixel < WIDTH * HEIGHT; ++pixel) {
            gray = (float)((pixel * 7u + i * 3u) % 73u + i + 4u) / 128.0f;
            rgb[3u * pixel] = gray;
            rgb[3u * pixel + 1u] = gray;
            rgb[3u * pixel + 2u] = gray;
        }
    }
    for (mode = 0; mode < 2; ++mode) {
        INFLIGHT_CHECK(sixel_encoder_new(&encoder, NULL));
        for (i = 0; i < sizeof(options) / sizeof(options[0]); ++i)
            INFLIGHT_CHECK(sixel_encoder_setopt(encoder, options[i].option,
                                               options[i].value));
        if (wide)
            INFLIGHT_CHECK(sixel_encoder_setopt(encoder,
                SIXEL_OPTFLAG_QUANTIZE_MODEL,
                "kmeans:backend=gpu:inittype=pca:binbits=8:iter=6:restarts=4"));
        if (ward) {
            INFLIGHT_CHECK(sixel_encoder_setopt(encoder,
                SIXEL_OPTFLAG_MERGE_POLICY, "ward:O2:L2"));
            INFLIGHT_CHECK(sixel_encoder_setopt(encoder,
                SIXEL_OPTFLAG_LUT_POLICY, "gridlut"));
            INFLIGHT_CHECK(sixel_encoder_setopt(encoder,
                SIXEL_OPTFLAG_DIFFUSION, "bluenoise"));
        }
        INFLIGHT_CHECK(sixel_output_new(&output, resident_write, &sinks[mode],
                                       NULL));
        INFLIGHT_CHECK(sixel_playback_config_init(&config, sizeof(config)));
        config.capacity = mode == 0 ? 1u : 4u;
        config.done = inflight_done;
        config.done_context = &completion[mode];
        INFLIGHT_CHECK(sixel_playback_new(&playback, encoder, output, &config,
                                         NULL));
        for (i = 0; i < FRAMES; ++i)
            INFLIGHT_CHECK(sixel_playback_submit(playback, frames[i],
                                                 SIXEL_PLAYBACK_WAIT, -1,
                                                 NULL));
        INFLIGHT_CHECK(sixel_playback_drain(playback, -1));
        if (completion[mode].failed || completion[mode].completed != FRAMES)
            goto end;
        sixel_playback_unref(playback);
        sixel_output_unref(output);
        sixel_encoder_unref(encoder);
        playback = NULL;
        output = NULL;
        encoder = NULL;
    }
    if (sinks[0].length == 0 || sinks[0].length != sinks[1].length ||
            sinks[0].hash != sinks[1].hash) {
        fprintf(stderr, "serial and asynchronous playback output differ\n");
        goto end;
    }
    result = EXIT_SUCCESS;
end:
    sixel_playback_unref(playback);
    sixel_output_unref(output);
    sixel_encoder_unref(encoder);
    for (i = 0; i < FRAMES; ++i)
        sixel_frame_unref(frames[i]);
    sixel_color_def_free(linear);
    return result;
#undef INFLIGHT_CHECK
}
#endif

int
test_kmgpu_resident_playback(int argc, char **argv)
{
    if (argc > 1 && (strcmp(argv[1], "inflight") == 0 ||
            strcmp(argv[1], "inflight-ward") == 0 ||
            strcmp(argv[1], "inflight-wide") == 0)) {
#if defined(HAVE_METAL) && SIXEL_ENABLE_THREADS
        return test_kmgpu_inflight_playback(
            strcmp(argv[1], "inflight-ward") == 0,
            strcmp(argv[1], "inflight-wide") == 0);
#else
        return 77;
#endif
    }
    return test_resident_playback(0, argc > 1 &&
        strcmp(argv[1], "ward") == 0);
}

int
test_heckbert_resident_playback(int argc, char **argv)
{
    return test_resident_playback(1, argc > 1 &&
        strcmp(argv[1], "ward") == 0);
}
