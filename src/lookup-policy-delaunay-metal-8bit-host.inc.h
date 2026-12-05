/* SPDX-License-Identifier: MIT */

/* Delaunay has independent storage and identity: alternating lookup policies
 * must not reuse rows built for another palette or construction method. */
static id<MTLComputePipelineState> g_sixel_gpu_metal_delaunay_bounds = nil;
static id<MTLComputePipelineState> g_sixel_gpu_metal_delaunay_sort = nil;
static id<MTLComputePipelineState> g_sixel_gpu_metal_delaunay_seeds = nil;
static sixel_gpu_metal_cached_buffer_t g_sixel_gpu_metal_delaunay =
    { nil, 0U };
static unsigned char g_sixel_gpu_metal_delaunay_palette[SIXEL_PALETTE_MAX * 3];
static int g_sixel_gpu_metal_delaunay_colors = 0;

static char const *const delaunay_metal_chunks[] = {
#include <generated-metal/lookup-policy-delaunay-metal-8bit-shader.inc.h>
#include <generated-metal/lookup-policy-delaunay-metal-8bit-apply-shader.inc.h>
NULL
};

static char const *const delaunay_metal_voxel_chunks[] = {
    "#define SIXEL_DELAUNAY_NATIVE_VOXELS 1\n",
#include \
    <generated-metal/lookup-policy-delaunay-metal-8bit-fractional-shader.inc.h>
#include <generated-metal/lookup-policy-delaunay-metal-8bit-apply-shader.inc.h>
    NULL
};

static sixel_gpu_metal_cached_buffer_t g_delaunay_voxel_buffer = { nil, 0U };
static unsigned char g_delaunay_voxel_palette[SIXEL_PALETTE_MAX * 3];
static int g_delaunay_voxel_colors;
static id<MTLComputePipelineState> g_delaunay_voxel_builder;

/* Pipeline initialization overlaps image loading for native consumers. */
void
sixel_lookup_delaunay_metal_8bit_prepare_async(int method)
{
    static dispatch_once_t submitted[SIXEL_DIFFUSE_BLUENOISE_DITHER + 1];

    if (method != SIXEL_DIFFUSE_NONE && method != SIXEL_DIFFUSE_A_DITHER &&
            method != SIXEL_DIFFUSE_X_DITHER &&
            method != SIXEL_DIFFUSE_BLUENOISE_DITHER) return;
    dispatch_once(&submitted[method], ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                sixel_gpu_dither_program_t const *dither;
                char const *const *chunks;

                @autoreleasepool {
                    dither = sixel_gpu_dither_byte_program(method);
                    chunks = method == SIXEL_DIFFUSE_NONE
                        ? delaunay_metal_chunks : delaunay_metal_voxel_chunks;
                    (void)pthread_mutex_lock(&g_sixel_gpu_metal_lock);
                    (void)gpu_metal_lookup_pipeline(chunks, dither,
                                                   "lookup_delaunay_apply");
                    if (method == SIXEL_DIFFUSE_NONE) {
                        (void)gpu_metal_lookup_pipeline(chunks, dither,
                            "sixel_gpu_delaunay_bounds");
                        (void)gpu_metal_lookup_pipeline(chunks, dither,
                            "sixel_gpu_delaunay_sort");
                        (void)gpu_metal_lookup_pipeline(chunks, dither,
                            "sixel_gpu_delaunay_seeds");
                    } else {
                        (void)gpu_metal_lookup_pipeline(chunks, dither,
                            "sixel_gpu_delaunay_voxels");
                    }
                    (void)pthread_mutex_unlock(&g_sixel_gpu_metal_lock);
                }
            });
    });
}

static NSUInteger
delaunay_metal_cell_count(int colors)
{
    return colors <= 32 ? 4096U : 32768U;
}

static int
delaunay_metal_prepare_builders(char const *const *chunks,
    sixel_gpu_dither_program_t const *dither,
    id<MTLComputePipelineState> *builders, int colors, int positional)
{
    NSUInteger sort_width;

    if (positional) {
        builders[0] = gpu_metal_lookup_pipeline(chunks, dither,
                                                "sixel_gpu_delaunay_voxels");
        return [builders[0] maxTotalThreadsPerThreadgroup] >= 128U;
    }
    builders[0] = gpu_metal_lookup_pipeline(chunks, dither,
                                           "sixel_gpu_delaunay_bounds");
    builders[1] = gpu_metal_lookup_pipeline(chunks, dither,
                                           "sixel_gpu_delaunay_sort");
    builders[2] = gpu_metal_lookup_pipeline(chunks, dither,
                                           "sixel_gpu_delaunay_seeds");
    sort_width = 32U;
    while (sort_width < (NSUInteger)colors)
        sort_width <<= 1;
    return builders[2] != nil &&
        [builders[0] threadExecutionWidth] == 32U &&
        [builders[1] threadExecutionWidth] == 32U &&
        [builders[0] maxTotalThreadsPerThreadgroup] >= 32U &&
        [builders[1] maxTotalThreadsPerThreadgroup] >= sort_width;
}

static SIXELSTATUS
delaunay_metal_prepare_voxels(gpu_metal_lookup_run_t *run,
    sixel_gpu_palette_request_t const *request)
{
    NSUInteger cells;

    run->pipeline = gpu_metal_lookup_pipeline(delaunay_metal_voxel_chunks,
        run->dither, "lookup_delaunay_apply");
    if (run->pipeline == nil ||
            !delaunay_metal_prepare_builders(delaunay_metal_voxel_chunks,
                run->dither, &g_delaunay_voxel_builder, request->ncolors, 1))
        return SIXEL_FEATURE_ERROR;
    cells = delaunay_metal_cell_count(request->ncolors);
    run->buffers[5] = sixel_gpu_metal_ensure_buffer(
        &g_delaunay_voxel_buffer, cells * 12U * sizeof(uint32_t));
    if (run->buffers[5] == nil) return SIXEL_BAD_ALLOCATION;
    run->rebuild = g_delaunay_voxel_colors != request->ncolors ||
        memcmp(g_delaunay_voxel_palette, request->palette,
               (size_t)request->ncolors * 3U) != 0;
    run->kernel = "delaunay";
    run->kernel_id = 6;
    if (sixel_trace_topic_is_enabled("gpu_contract"))
        fprintf(stderr, "LSXGPU3|lookup=delaunay|table=%s\n",
            run->rebuild ? "rebuild" : "reuse");
    return SIXEL_OK;
}

static SIXELSTATUS
delaunay_metal_prepare(gpu_metal_lookup_run_t *run,
    sixel_gpu_palette_request_t const *request,
    sixel_gpu_metal_params_t *params)
{
    SIXELSTATUS status;
    id<MTLComputePipelineState> builders[3];

    (void)params;
    if (request->method_for_diffuse != SIXEL_DIFFUSE_NONE)
        return delaunay_metal_prepare_voxels(run, request);
    /* Bounds and sorted adjacency assume 32-lane SIMD groups. */
    if (!delaunay_metal_prepare_builders(delaunay_metal_chunks, run->dither,
                                        builders, request->ncolors, 0)) {
        sixel_helper_set_additional_message(
            "gpu palette apply: delaunay pipelines unavailable.");
        status = SIXEL_FEATURE_ERROR;
        return status;
    }
    g_sixel_gpu_metal_delaunay_bounds = builders[0];
    g_sixel_gpu_metal_delaunay_sort = builders[1];
    g_sixel_gpu_metal_delaunay_seeds = builders[2];
    run->buffers[5] = sixel_gpu_metal_ensure_buffer(
        &g_sixel_gpu_metal_delaunay, 137472U * sizeof(uint32_t));
    run->rebuild =
        g_sixel_gpu_metal_delaunay_colors != request->ncolors ||
        memcmp(g_sixel_gpu_metal_delaunay_palette, request->palette,
               (size_t)request->ncolors * 3U) != 0;
    run->kernel = "delaunay";
    run->kernel_id = 6;
    if (run->buffers[5] == nil)
        return SIXEL_BAD_ALLOCATION;
    if (sixel_trace_topic_is_enabled("gpu_contract"))
        fprintf(stderr, "LSXGPU3|lookup=delaunay|table=%s\n",
            run->rebuild ? "rebuild" : "reuse");
    return SIXEL_OK;
}

static SIXELSTATUS
delaunay_metal_record_build(id<MTLCommandBuffer> command,
    id<MTLBuffer> palette, id<MTLBuffer> params, id<MTLBuffer> table,
    id<MTLComputePipelineState> const *builders, int colors, int positional)
{
    id<MTLComputeCommandEncoder> encoder;
    NSUInteger threads_per_group, groups;
    NSUInteger sort_width, build_stage;

    encoder = [command computeCommandEncoder];
    if (encoder == nil) return SIXEL_RUNTIME_ERROR;
    if (positional) {
        [encoder setComputePipelineState:builders[0]];
        [encoder setBuffer:palette offset:0 atIndex:2];
        [encoder setBuffer:params offset:0 atIndex:6];
        [encoder setBuffer:table offset:0 atIndex:15];
        groups = delaunay_metal_cell_count(colors) / 128U;
        [encoder dispatchThreadgroups:MTLSizeMake(groups, 1U, 1U)
            threadsPerThreadgroup:MTLSizeMake(128U, 1U, 1U)];
        [encoder endEncoding];
        return SIXEL_OK;
    }
    sort_width = 32U;
    while (sort_width < (NSUInteger)colors) sort_width <<= 1;
    /* Bounds, compact sorted adjacency and seeds stay on the GPU.
     * Encoder boundaries establish tracked-buffer visibility; apply
     * follows in this command buffer with no intermediate wait. */
    for (build_stage = 0U; build_stage < 3U; ++build_stage) {
        [encoder setComputePipelineState:builders[build_stage]];
        [encoder setBuffer:palette offset:0 atIndex:2];
        [encoder setBuffer:params offset:0 atIndex:6];
        [encoder setBuffer:table offset:0 atIndex:15];
        threads_per_group = build_stage == 0U ? 32U : sort_width;
        groups = (NSUInteger)colors;
        if (build_stage == 2U) {
            threads_per_group = [builders[2]
                maxTotalThreadsPerThreadgroup];
            if (threads_per_group > 128U) {
                threads_per_group = 128U;
            }
            groups = (4096U + threads_per_group - 1U)
                / threads_per_group;
        }
        [encoder dispatchThreadgroups:MTLSizeMake(groups, 1U, 1U)
            threadsPerThreadgroup:
                MTLSizeMake(threads_per_group, 1U, 1U)];
        [encoder endEncoding];
        encoder = [command computeCommandEncoder];
        if (encoder == nil) {
            return SIXEL_RUNTIME_ERROR;
        }
    }
    [encoder endEncoding];
    return SIXEL_OK;
}

static SIXELSTATUS
delaunay_metal_build(gpu_metal_lookup_run_t *run,
    id<MTLCommandBuffer> command, id<MTLBuffer> palette, id<MTLBuffer> params,
    sixel_gpu_palette_request_t const *request)
{
    id<MTLComputePipelineState> builders[3];
    int positional;

    positional = request->method_for_diffuse != SIXEL_DIFFUSE_NONE;
    builders[0] = positional ? g_delaunay_voxel_builder :
        g_sixel_gpu_metal_delaunay_bounds;
    builders[1] = g_sixel_gpu_metal_delaunay_sort;
    builders[2] = g_sixel_gpu_metal_delaunay_seeds;
    return delaunay_metal_record_build(command, palette, params,
        run->buffers[5], builders, request->ncolors, positional);
}

/* Identity publication follows successful GPU completion, including every
 * consumer range. A failed rebuild must invalidate the overwritten table. */
static void
delaunay_metal_finish(gpu_metal_lookup_run_t *run,
    sixel_gpu_palette_request_t const *request, SIXELSTATUS status)
{
    if (!run->rebuild) return;
    if (request->method_for_diffuse != SIXEL_DIFFUSE_NONE) {
        g_delaunay_voxel_colors = status == SIXEL_OK ? request->ncolors : 0;
        if (status == SIXEL_OK)
            memcpy(g_delaunay_voxel_palette, request->palette,
                   (size_t)request->ncolors * 3U);
        return;
    }
    g_sixel_gpu_metal_delaunay_colors =
        status == SIXEL_OK ? request->ncolors : 0;
    if (status != SIXEL_OK) return;
    memcpy(g_sixel_gpu_metal_delaunay_palette, request->palette,
        (size_t)request->ncolors * 3U);
}

static gpu_metal_lookup_t const delaunay_metal = {
    delaunay_metal_chunks, "lookup_delaunay_apply",
    delaunay_metal_prepare, delaunay_metal_build, delaunay_metal_finish
};

gpu_metal_lookup_t const *
sixel_lookup_delaunay_gpu_metal(void)
{
    return &delaunay_metal;
}
