/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include "src/simd-config.h"

#if defined(HAVE_METAL) && SIXEL_SIMD_NEON_A64
#include <mach/mach.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "src/filter-sample-metal-float32.h"
#include "src/gpu-palette.h"
#endif

int
test_sample_metal_float32_grid(int argc, char **argv)
{
#if defined(HAVE_METAL) && SIXEL_SIMD_NEON_A64
    enum { WIDTH = 257, HEIGHT = 77, X = 3, STEP = 3,
           COLUMNS = (WIDTH - 1 - X) / STEP + 1,
           ROWS = (HEIGHT - 1) / STEP + 1 };
    uint32_t actual[ROWS * COLUMNS * 3];
    uint32_t *input;
    void *allocation;
    size_t words;
    size_t i, row, col;
    SIXELSTATUS status;
    int failed;
#endif

    (void)argc;
    (void)argv;
#if defined(HAVE_METAL) && SIXEL_SIMD_NEON_A64
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    words = WIDTH * HEIGHT * 3u;
    if (posix_memalign(&allocation, vm_page_size,
            (words + 1u) * sizeof(*input)) != 0) {
        return 1;
    }
    /* The clipped grid crosses both ends of the mapped page range. */
    input = (uint32_t *)allocation + 1;
    for (i = 0; i < words; ++i) {
        input[i] = i % 2u ? 0x80000000u : 0x7fc00000u + (uint32_t)i;
    }
    status = sixel_filter_sample_metal_float32(NULL, input, WIDTH, HEIGHT,
        X, 0, STEP, COLUMNS, ROWS, actual);
    failed = status != SIXEL_OK;
    for (row = 0; !failed && row < ROWS; ++row) {
        for (col = 0; !failed && col < COLUMNS; ++col) {
            i = (row * STEP * WIDTH + X + col * STEP) * 3u;
            failed = memcmp(actual + (row * COLUMNS + col) * 3u,
                input + i, 3u * sizeof(*input)) != 0;
        }
    }
    free(allocation);
    return failed;
#else
    return 77;
#endif
}
