/* SPDX-License-Identifier: MIT */

enum { SIXEL_GPU_METAL_EYTZINGER_KEY_MAX = 255 * 3 };
/*
 * The GPU lookup uses the same one-dimensional projection as the CPU
 * Eytzinger policy.  The sorted projection and its integer-key lower-bound
 * table are kept separate so each pixel can start at a rank without walking
 * a divergent tree.
 */
typedef struct sixel_gpu_metal_eytzinger_entry {
    float key;
    uint32_t palette_index;
} sixel_gpu_metal_eytzinger_entry_t;

typedef struct sixel_gpu_metal_eytzinger_params {
    uint32_t count;
    uint32_t window;
} sixel_gpu_metal_eytzinger_params_t;

typedef struct sixel_gpu_metal_eytzinger_pair {
    float key;
    uint32_t palette_index;
} sixel_gpu_metal_eytzinger_pair_t;

static sixel_gpu_metal_cached_buffer_t
    g_sixel_gpu_metal_eytzinger_sorted_buffer = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t
    g_sixel_gpu_metal_eytzinger_rank_buffer = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t
    g_sixel_gpu_metal_eytzinger_params_buffer = { nil, 0U };
static int
sixel_gpu_metal_eytzinger_compare(void const *left, void const *right)
{
    sixel_gpu_metal_eytzinger_pair_t const *a;
    sixel_gpu_metal_eytzinger_pair_t const *b;

    a = (sixel_gpu_metal_eytzinger_pair_t const *)left;
    b = (sixel_gpu_metal_eytzinger_pair_t const *)right;
    if (a->key < b->key) {
        return -1;
    }
    if (a->key > b->key) {
        return 1;
    }
    return 0;
}

static void
sixel_gpu_metal_eytzinger_build(
    unsigned char const *palette,
    int ncolors,
    sixel_gpu_metal_eytzinger_entry_t *sorted,
    uint32_t *rank_lut,
    sixel_gpu_metal_eytzinger_params_t *params)
{
    sixel_gpu_metal_eytzinger_pair_t pairs[SIXEL_PALETTE_MAX];
    int index;
    int key;
    int rank;

    memset(sorted,
           0,
           (size_t)SIXEL_PALETTE_MAX
           * sizeof(sixel_gpu_metal_eytzinger_entry_t));
    memset(rank_lut,
           0,
           (size_t)(SIXEL_GPU_METAL_EYTZINGER_KEY_MAX + 1)
           * sizeof(rank_lut[0]));
    memset(params, 0, sizeof(*params));
    for (index = 0; index < ncolors; ++index) {
        pairs[index].key = (float)palette[index * 3 + 0]
                         + (float)palette[index * 3 + 1]
                         + (float)palette[index * 3 + 2];
        pairs[index].palette_index = (uint32_t)index;
    }
    qsort(pairs,
          (size_t)ncolors,
          sizeof(pairs[0]),
          sixel_gpu_metal_eytzinger_compare);
    for (index = 0; index < ncolors; ++index) {
        sorted[index].key = pairs[index].key;
        sorted[index].palette_index = pairs[index].palette_index;
    }
    rank = 0;
    /* Increasing keys share a cursor. Stop at the first equal rank, or
     * the last palette entry if there is no upper neighbor. */
    for (key = 0; key <= SIXEL_GPU_METAL_EYTZINGER_KEY_MAX; ++key) {
        while (rank < ncolors - 1 && (float)key > sorted[rank].key)
            ++rank;
        rank_lut[key] = (uint32_t)rank;
    }
    params->count = (uint32_t)ncolors;
    params->window = 6U;
}

static sixel_gpu_metal_cached_buffer_t eytzinger_metal_tail = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t eytzinger_metal_split = { nil, 0U };

static char const *const eytzinger_metal_chunks[] = {
#include <generated-metal/lookup-policy-eytzinger-metal-8bit-shader.inc.h>
#include <generated-metal/lookup-policy-eytzinger-metal-8bit-apply-shader.inc.h>
NULL
};

static char const *const eytzinger_metal_positional_chunks[] = {
    "#define EYTZINGER_DIRECT_POSITIONAL 1\n",
#include <generated-metal/lookup-policy-eytzinger-metal-8bit-shader.inc.h>
#include <generated-metal/lookup-policy-eytzinger-metal-8bit-apply-shader.inc.h>
    NULL
};

static SIXELSTATUS
eytzinger_metal_prepare_direct(gpu_metal_lookup_run_t *run,
    sixel_gpu_palette_request_t const *request)
{
    size_t bytes, prefix;
    uint32_t split;

    run->pipeline = gpu_metal_lookup_pipeline(
        request->method_for_diffuse == SIXEL_DIFFUSE_NONE
            ? eytzinger_metal_chunks : eytzinger_metal_positional_chunks,
        run->dither, "lookup_eytzinger_apply_direct");
    if (run->pipeline == nil) return SIXEL_FEATURE_ERROR;

    run->preserves_result_mask = 1;
    bytes = request->pixel_count * 3U;
    run->pixel_prefix = sixel_gpu_metal_borrow_pages(
        g_sixel_gpu_metal_device, request->pixels, bytes, 3U, &prefix);
    split = (uint32_t)request->pixel_count;
    /* When Metal cannot borrow the source, the runtime uploads it whole. */
    if (run->pixel_prefix != nil && prefix < bytes) {
        split = (uint32_t)(prefix / 3U);
        run->buffers[3] = sixel_gpu_metal_upload_buffer(
            &eytzinger_metal_tail, request->pixels + prefix, bytes - prefix);
        if (run->buffers[3] == nil) return SIXEL_BAD_ALLOCATION;
    }
    run->buffers[4] = sixel_gpu_metal_upload_buffer(
        &eytzinger_metal_split, &split, sizeof(split));
    if (run->buffers[4] == nil) return SIXEL_BAD_ALLOCATION;
    if (sixel_trace_topic_is_enabled("gpu_contract")) {
        fprintf(stderr, "LSXGPU3|lookup=eytzinger|input_copy_bytes=%"
            SIXEL_PRI_SIZE "\n", SIXEL_PRINTF_SIZE(bytes - prefix));
    }
    return SIXEL_OK;
}

static SIXELSTATUS
eytzinger_metal_prepare(gpu_metal_lookup_run_t *run,
    sixel_gpu_palette_request_t const *request,
    sixel_gpu_metal_params_t *params)
{
    sixel_gpu_metal_eytzinger_entry_t sorted[SIXEL_PALETTE_MAX];
    uint32_t rank[SIXEL_GPU_METAL_EYTZINGER_KEY_MAX + 1];
    sixel_gpu_metal_eytzinger_params_t configuration;
    int method, positional;

    (void)params;
    sixel_gpu_metal_eytzinger_build(request->palette, request->ncolors,
        sorted, rank, &configuration);
    run->buffers[0] = sixel_gpu_metal_upload_buffer(
        &g_sixel_gpu_metal_eytzinger_rank_buffer, rank, sizeof(rank));
    run->buffers[1] = sixel_gpu_metal_upload_buffer(
        &g_sixel_gpu_metal_eytzinger_sorted_buffer, sorted,
        (size_t)request->ncolors * sizeof(sorted[0]));
    run->buffers[2] = sixel_gpu_metal_upload_buffer(
        &g_sixel_gpu_metal_eytzinger_params_buffer, &configuration,
        sizeof(configuration));
    if (run->buffers[0] == nil || run->buffers[1] == nil ||
            run->buffers[2] == nil) return SIXEL_BAD_ALLOCATION;
    run->kernel = "eytzinger";
    run->kernel_id = 1;
    method = request->method_for_diffuse;
    positional = method == SIXEL_DIFFUSE_A_DITHER ||
                 method == SIXEL_DIFFUSE_X_DITHER ||
                 method == SIXEL_DIFFUSE_BLUENOISE_DITHER;
    if (request->transparent_mask == NULL &&
            !request->has_6delta_accumulation &&
            (method == SIXEL_DIFFUSE_NONE ||
             (positional && !request->sixdelta_enabled))) {
        return eytzinger_metal_prepare_direct(run, request);
    }
    return SIXEL_OK;
}

static gpu_metal_lookup_t const eytzinger_metal = {
    eytzinger_metal_chunks, "lookup_eytzinger_apply",
    eytzinger_metal_prepare, NULL, NULL
};

gpu_metal_lookup_t const *
sixel_lookup_eytzinger_gpu_metal(void)
{
    return &eytzinger_metal;
}
