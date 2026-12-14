/* SPDX-License-Identifier: MIT */

/* This policy owns its palette representation even when another
 * policy happens to use the same matrix arithmetic. */
/* Palette tiles for the GEMM kernel: tile t holds colors 8t .. 8t + 7 as
 * columns of an 8x8 row-major matrix with rows -2r, -2g, -2b, |c|^2 and
 * zero rows 4..7.  Missing colors get an unreachable score. */
static NSUInteger
blockcull_metal_tiles(unsigned char const *palette,
                                         int ncolors,
                                         float *tiles)
{
    NSUInteger tile_count;
    int index;
    int column;
    float *tile;
    float r;
    float g;
    float b;

    tile_count = (NSUInteger)((ncolors + 7) / 8);
    memset(tiles, 0, tile_count * 64u * sizeof(float));
    for (index = 0; index < (int)tile_count * 8; ++index) {
        tile = tiles + (size_t)(index / 8) * 64u;
        column = index % 8;
        if (index < ncolors) {
            r = (float)palette[index * 3 + 0];
            g = (float)palette[index * 3 + 1];
            b = (float)palette[index * 3 + 2];
            tile[0 * 8 + column] = -2.0f * r;
            tile[1 * 8 + column] = -2.0f * g;
            tile[2 * 8 + column] = -2.0f * b;
            tile[3 * 8 + column] = r * r + g * g + b * b;
        } else {
            tile[3 * 8 + column] = 1.0e30f;
        }
    }
    return tile_count * 64u * (NSUInteger)sizeof(float);
}

static sixel_gpu_metal_cached_buffer_t blockcull_tiles = { nil, 0u };
static char const *const blockcull_metal_chunks[] = {
#include <generated-metal/lookup-policy-blockcull-metal-8bit-apply-shader.inc.h>
NULL
};
static char const *const blockcull_matrix_chunks[] = {
#include <generated-metal/lookup-policy-none-metal-8bit-gemm-shader.inc.h>
#include <generated-metal/lookup-policy-blockcull-metal-8bit-shader.inc.h>
NULL
};
static char const *const blockcull_native_matrix_chunks[] = {
    "#define SIXEL_NATIVE_MATRIX 1\n",
#include <generated-metal/lookup-policy-none-metal-8bit-gemm-shader.inc.h>
#include <generated-metal/lookup-policy-blockcull-metal-8bit-shader.inc.h>
NULL
};

static SIXELSTATUS
blockcull_metal_prepare(gpu_metal_lookup_run_t *run,
    sixel_gpu_palette_request_t const *request,
    sixel_gpu_metal_params_t *params)
{
    float tiles[(SIXEL_PALETTE_MAX + 7) / 8 * 64];
    NSUInteger length;
    id<MTLComputePipelineState> pipeline;
    char const *entry;
    int native;

    (void)params;
    run->kernel = "blockcull";
    run->kernel_id = 3;
    run->fixed_threads = 32u;
    run->block_width = run->block_height = 8u;
    run->threads_per_block = 32u;
    /* Short palettes use this policy's scan; larger palettes use culling.
     * Both paths and the overflow scan belong to BLOCKCULL itself. */
    entry = request->ncolors > 32 ? "sixel_gpu_palette_apply_blockcull"
        : "sixel_gpu_palette_apply_gemm";
    if (request->test_hooks != NULL && request->test_hooks->disable_matrix)
        return SIXEL_OK;
    /* The matrix instruction is Apple7+, but the same score tiles work
     * on other Metal devices and at every supported SIMD width. */
    native = [g_sixel_gpu_metal_device supportsFamily:MTLGPUFamilyApple7];
    pipeline = native ? gpu_metal_lookup_pipeline(
        blockcull_native_matrix_chunks, run->dither, entry) : nil;
    if (pipeline == nil || [pipeline maxTotalThreadsPerThreadgroup] < 32u) {
        native = 0;
        pipeline = gpu_metal_lookup_pipeline(blockcull_matrix_chunks,
            run->dither, entry);
    }
    if (pipeline == nil || [pipeline maxTotalThreadsPerThreadgroup] < 32u)
        return SIXEL_OK;
    length = blockcull_metal_tiles(request->palette, request->ncolors, tiles);
    run->buffers[3] = sixel_gpu_metal_upload_buffer(
        &blockcull_tiles, tiles, length);
    if (run->buffers[3] == nil) return SIXEL_BAD_ALLOCATION;
    run->pipeline = pipeline;
    run->thread_multiple = 32u;
    run->fixed_threads = 0u;
    if (request->ncolors <= 32) {
        run->kernel = native ? "gemm" : "gemm-portable";
        run->kernel_id = 2;
        run->block_width = run->block_height = run->threads_per_block = 0u;
    } else if (!native) {
        run->kernel = "blockcull-matrix-portable";
    }
    return SIXEL_OK;
}

static gpu_metal_lookup_t const blockcull_metal = {
    blockcull_metal_chunks, "lookup_blockcull_scalar",
    blockcull_metal_prepare, NULL, NULL
};

gpu_metal_lookup_t const *
sixel_lookup_blockcull_gpu_metal(void)
{
    return &blockcull_metal;
}
