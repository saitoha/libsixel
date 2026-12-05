/* SPDX-License-Identifier: MIT */

/* The grid cache is protected by the same lock as all Metal dispatches.
 * Its palette identity is independent of the ordinary upload cache. */
static id<MTLComputePipelineState> g_sixel_gpu_metal_grid_build = nil;
static sixel_gpu_metal_cached_buffer_t g_sixel_gpu_metal_grid = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t gridlut_metal_pixel_tail = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t gridlut_metal_source_split = { nil, 0U };
static unsigned char g_sixel_gpu_metal_grid_palette[SIXEL_PALETTE_MAX * 3];
static int g_sixel_gpu_metal_grid_colors = 0;

static char const *const gridlut_metal_chunks[] = {
#include <generated-metal/lookup-policy-gridlut-metal-8bit-shader.inc.h>
#include <generated-metal/lookup-policy-gridlut-metal-8bit-apply-shader.inc.h>
NULL
};

static char const gridlut_metal_plain_entry[] = "lookup_gridlut_apply_plain";
static char const gridlut_metal_builder_entry[] = "sixel_gpu_grid_build";

static int
gridlut_metal_is_plain(sixel_gpu_palette_request_t const *request)
{
    return request->method_for_diffuse == SIXEL_DIFFUSE_NONE &&
        request->transparent_mask == NULL &&
        !request->has_6delta_accumulation;
}

void
sixel_lookup_gridlut_metal_8bit_prepare_async(void)
{
    static dispatch_once_t submitted;

    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    sixel_gpu_dither_program_t const *dither;

                    dither = sixel_gpu_dither_byte_program(SIXEL_DIFFUSE_NONE);
                    (void)pthread_mutex_lock(&g_sixel_gpu_metal_lock);
                    (void)gpu_metal_lookup_pipeline(gridlut_metal_chunks,
                        dither, gridlut_metal_plain_entry);
                    (void)gpu_metal_lookup_pipeline(gridlut_metal_chunks,
                        dither, gridlut_metal_builder_entry);
                    (void)pthread_mutex_unlock(&g_sixel_gpu_metal_lock);
                }
            });
    });
}

static SIXELSTATUS
gridlut_metal_prepare(gpu_metal_lookup_run_t *run,
    sixel_gpu_palette_request_t const *request,
    sixel_gpu_metal_params_t *params)
{
    size_t bytes, prefix;
    uint32_t source_split;
    SIXELSTATUS status;

    (void)params;
    g_sixel_gpu_metal_grid_build = gpu_metal_lookup_pipeline(
        gridlut_metal_chunks, run->dither, gridlut_metal_builder_entry);
    if (g_sixel_gpu_metal_grid_build == nil) {
        sixel_helper_set_additional_message(
            "gpu palette apply: gridlut pipeline is unavailable.");
        status = SIXEL_FEATURE_ERROR;
        return status;
    }
    run->buffers[4] = sixel_gpu_metal_ensure_buffer(
        &g_sixel_gpu_metal_grid, 4096U * 65U);
    run->rebuild = g_sixel_gpu_metal_grid_colors != request->ncolors
        || memcmp(g_sixel_gpu_metal_grid_palette, request->palette,
                  (size_t)request->ncolors * 3U) != 0;
    run->kernel = "gridlut";
    run->kernel_id = 4;
    if (run->buffers[4] == nil)
        return SIXEL_BAD_ALLOCATION;
    if (gridlut_metal_is_plain(request)) {
        run->preserves_result_mask = 1;
        run->pipeline = gpu_metal_lookup_pipeline(gridlut_metal_chunks,
            run->dither, gridlut_metal_plain_entry);
        if (run->pipeline == nil) return SIXEL_FEATURE_ERROR;
        bytes = request->pixel_count * 3U;
        run->pixel_prefix = sixel_gpu_metal_borrow_pages(
            g_sixel_gpu_metal_device, request->pixels, bytes, 3U, &prefix);
        source_split = (uint32_t)request->pixel_count;
        if (run->pixel_prefix != nil && prefix < bytes) {
            source_split = (uint32_t)(prefix / 3U);
            run->buffers[0] = sixel_gpu_metal_upload_buffer(
                &gridlut_metal_pixel_tail, request->pixels + prefix,
                bytes - prefix);
            if (run->buffers[0] == nil) return SIXEL_BAD_ALLOCATION;
        }
        run->buffers[1] = sixel_gpu_metal_upload_buffer(
            &gridlut_metal_source_split, &source_split, sizeof(source_split));
        if (run->buffers[1] == nil) return SIXEL_BAD_ALLOCATION;
        if (sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr, "LSXGPU3|lookup=gridlut|input_copy_bytes=%"
                SIXEL_PRI_SIZE "\n", SIXEL_PRINTF_SIZE(bytes - prefix));
        }
    }
    if (sixel_trace_topic_is_enabled("gpu_contract"))
        fprintf(stderr, "LSXGPU3|lookup=gridlut|table=%s\n",
            run->rebuild ? "rebuild" : "reuse");
    return SIXEL_OK;
}

static SIXELSTATUS
gridlut_metal_record_build(id<MTLCommandBuffer> command,
    id<MTLComputePipelineState> builder, id<MTLBuffer> palette,
    id<MTLBuffer> params, id<MTLBuffer> table)
{
    id<MTLComputeCommandEncoder> encoder;
    NSUInteger threads_per_group, groups;

    encoder = [command computeCommandEncoder];
    if (encoder == nil) return SIXEL_RUNTIME_ERROR;
    /* Separate encoders give tracked buffers a write/read dependency
     * without a CPU round trip between building and applying. */
    [encoder setComputePipelineState:builder];
    [encoder setBuffer:palette offset:0 atIndex:2];
    [encoder setBuffer:params offset:0 atIndex:6];
    [encoder setBuffer:table offset:0 atIndex:14];
    threads_per_group =
        [builder maxTotalThreadsPerThreadgroup];
    if (threads_per_group > 128U) {
        threads_per_group = 128U;
    }
    groups = (4096U + threads_per_group - 1U) / threads_per_group;
    [encoder dispatchThreadgroups:MTLSizeMake(groups, 1U, 1U)
            threadsPerThreadgroup:
                MTLSizeMake(threads_per_group, 1U, 1U)];
    [encoder endEncoding];
    return SIXEL_OK;
}

static SIXELSTATUS
gridlut_metal_build(gpu_metal_lookup_run_t *run,
    id<MTLCommandBuffer> command, id<MTLBuffer> palette, id<MTLBuffer> params,
    sixel_gpu_palette_request_t const *request)
{
    (void)request;
    return gridlut_metal_record_build(command, g_sixel_gpu_metal_grid_build,
        palette, params, run->buffers[4]);
}

/* Identity publication follows successful GPU completion, including every
 * consumer range. A failed rebuild must invalidate the overwritten table. */
static void
gridlut_metal_finish(gpu_metal_lookup_run_t *run,
    sixel_gpu_palette_request_t const *request, SIXELSTATUS status)
{
    if (!run->rebuild) return;
    g_sixel_gpu_metal_grid_colors = status == SIXEL_OK ? request->ncolors : 0;
    if (status != SIXEL_OK) return;
    memcpy(g_sixel_gpu_metal_grid_palette, request->palette,
        (size_t)request->ncolors * 3U);
}

static gpu_metal_lookup_t const gridlut_metal = {
    gridlut_metal_chunks, "lookup_gridlut_apply",
    gridlut_metal_prepare, gridlut_metal_build, gridlut_metal_finish
};

gpu_metal_lookup_t const *
sixel_lookup_gridlut_gpu_metal(void)
{
    return &gridlut_metal;
}
