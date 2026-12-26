/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <dispatch/dispatch.h>
#include <float.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bit-scan.h"
#include "compat_stub.h"
#include "colorspace.h"
#include "delta-residual.h"
#include "dither-policy-atkinson-metal-float32.h"
#include "dither-policy-jajuni-metal-float32.h"
#include "dither-policy-stucki-metal-float32.h"
#include "dither-policy-burkes-metal-float32.h"
#include "dither-policy-sierra1-metal-float32.h"
#include "dither-policy-sierra2-metal-float32.h"
#include "dither-policy-sierra3-metal-float32.h"
#include "dither-policy-lso2-metal-float32.h"
#include "dither-policy-private.h"
#include "dither-cost-metal-float32.h"
#include "filter-colors-metal-float32.h"
#include "gpu-retained-metal-float32.h"
#include "pixelformat.h"
#include "gpu-palette.h"
#include "gpu-program.h"
#include "palette-apply-metal-float32.h"
#include "palette.h"
#include "gpu-runtime-metal.h"
#include "gpu-statistics.h"
#include "encode-result.h"
#include "encoder-body-metal-8bit.h"
#include "retained-plane-device.h"
#include "frame.h"
#include "threading.h"
#include "timer.h"
#include "loader-common.h"
#include "lookup-policy-fhedt-metal-float32-record.h"
#include "lookup-policy-fhedt-metal-float32.h"

/* Serialize staging and readback within the FP32 Metal context. */
static sixel_body_gpu_t *g_retained_body;
static pthread_mutex_t g_retained_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> g_retained_device = nil;
static id<MTLCommandQueue> g_retained_queue = nil;
static id<MTLComputePipelineState> g_retained_delta_pipeline = nil;
static id<MTLComputePipelineState> g_retained_lookup_delta_pipeline;
static id<MTLComputePipelineState> g_retained_lookup_builder;
static id<MTLComputePipelineState> g_retained_fhedt_seeds;
static id<MTLBuffer> g_retained_lookup_workspace;
static id<MTLBuffer> g_retained_fhedt_workspace;
static float g_retained_lookup_colors[3 * SIXEL_PALETTE_MAX];
static uint32_t g_retained_lookup_count;
static char const *const *g_retained_lookup_chunks;
static id<MTLBuffer> g_retained_uncertain = nil;
static id<MTLBuffer> g_retained_pixels = nil;
static id<MTLBuffer> g_retained_palette = nil;
static id<MTLBuffer> g_retained_diffusion_query, g_retained_diffusion_status;
static sixel_fs_metal_float32_scratch_t g_retained_fs_scratch;
static sixel_metal_float32_diffusion_scratch_t g_retained_atkinson_scratch;
static sixel_metal_float32_diffusion_scratch_t g_retained_jajuni_scratch;
static sixel_metal_float32_diffusion_scratch_t g_retained_stucki_scratch;
static sixel_metal_float32_diffusion_scratch_t g_retained_burkes_scratch;
static sixel_metal_float32_diffusion_scratch_t g_retained_sierra1_scratch;
static sixel_metal_float32_diffusion_scratch_t g_retained_sierra2_scratch;
static sixel_metal_float32_diffusion_scratch_t g_retained_sierra3_scratch;
static sixel_metal_float32_diffusion_scratch_t g_retained_lso2_scratch;
static sixel_metal_float32_diffusion_scratch_t g_retained_cost_scratch;
static id<MTLBuffer> g_retained_noise, g_retained_gradient;
static char const *const *g_retained_component;
static char const *const *g_retained_exhaustive_component;
static int g_retained_preindexed, g_retained_exhaustive_space;
static int g_retained_lookup_preindexed;
static int g_retained_lookup_space;
static char const *const gpu_rgbf32_retained_source[] = {
#include <generated-metal/gpu-retained-metal-float32-shader.inc.h>
    NULL
};

static void
sixel_metal_retained_set_message(char const *prefix, NSError *error)
{
    char const *detail;
    char message[512];

    detail = [[error localizedDescription] UTF8String];
    if (detail == NULL) {
        sixel_helper_set_additional_message(prefix);
        return;
    }
    (void)snprintf(message, sizeof(message), "%s: %s", prefix, detail);
    sixel_trace_topic_message("gpu_contract", "%s", message);
    sixel_helper_set_additional_message(message);
}

/* The queue, pipelines and scratch buffers stay on the first device. A
 * command cannot bind buffers from another device, so refuse such a frame
 * here as the K-means and Heckbert providers do. */
static int
sixel_metal_retained_prepare_device(id<MTLDevice> native)
{
    if (g_retained_queue != nil) {
        if (native == nil || native == g_retained_device) {
            return 1;
        }
        sixel_metal_retained_set_message(
            "gpu retain: frame uses another Metal device", nil);
        return 0;
    }
    g_retained_device = native != nil
        ? [native retain] : MTLCreateSystemDefaultDevice();
    if (g_retained_device == nil) {
        return 0;
    }
    g_retained_queue = [g_retained_device newCommandQueue];
    if (g_retained_queue == nil) {
        [g_retained_device release];
        g_retained_device = nil;
        return 0;
    }
    return 1;
}

static id<MTLBuffer>
sixel_metal_retained_reserve_on(id<MTLDevice> device,
    id<MTLBuffer> *buffer, NSUInteger size)
{
    id<MTLBuffer> replacement;

    if ([*buffer device] == device && [*buffer length] >= size) {
        return *buffer;
    }
    replacement = [device newBufferWithLength:size
        options:MTLResourceStorageModeShared];
    if (replacement != nil) {
        [*buffer release];
        *buffer = replacement;
    }
    return replacement;
}

static id<MTLBuffer>
sixel_metal_retained_reserve(id<MTLBuffer> *buffer, NSUInteger size)
{
    return sixel_metal_retained_reserve_on(g_retained_device, buffer, size);
}

/* S owns the recorder and its carry workspace. Only completed per-record
 * indexes and queries cross to R, which uses its own queue and scratch. */
static pthread_mutex_t g_diffusion_solve_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLCommandQueue> g_diffusion_solve_queue;
static id<MTLBuffer> g_diffusion_solve_palette, g_diffusion_solve_status;
static id<MTLBuffer> g_diffusion_solve_fhedt_workspace;
static sixel_fs_metal_float32_scratch_t g_fs_solve_scratch;
static sixel_metal_float32_diffusion_scratch_t g_atkinson_solve_scratch;
static sixel_metal_float32_diffusion_scratch_t g_jajuni_solve_scratch;
static sixel_metal_float32_diffusion_scratch_t g_stucki_solve_scratch;
static sixel_metal_float32_diffusion_scratch_t g_burkes_solve_scratch;
static sixel_metal_float32_diffusion_scratch_t g_sierra1_solve_scratch;
static sixel_metal_float32_diffusion_scratch_t g_sierra2_solve_scratch;
static sixel_metal_float32_diffusion_scratch_t g_sierra3_solve_scratch;
static sixel_metal_float32_diffusion_scratch_t g_lso2_solve_scratch;

static SIXELSTATUS
sixel_metal_retained_describe_fhedt(sixel_dither_t *, float const *, int,
    sixel_fhedt_feedback_program_t *, sixel_gpu_lookup_rgbf32_program_view_t *);

static SIXELSTATUS
sixel_metal_retained_describe_workspace_fhedt(sixel_dither_t *dither, int space,
    sixel_gpu_lookup_rgbf32_program_view_t *program)
{
    sixel_lookup_policy_configuration_t configuration;
    SIXELSTATUS status;

    status = sixel_dither_get_lookup_configuration(dither,
        sixel_pixelformat_for_colorspace(space, 1), &configuration);
    if (status != SIXEL_OK) return status;
    if (!sixel_gpu_retained_metal_float32_workspace_fhedt(space,
            &configuration))
        return SIXEL_FEATURE_ERROR;
    sixel_lookup_fhedt_metal_float32_workspace(space, program);
    return SIXEL_OK;
}

/* CPU searches other than NONE and FHEDT divide each axis by its declared
 * range. Only CIELAB and DIN99d have a chroma range other than one. The
 * diffusion kernels still need native registers to compute residuals, so
 * their palette buffer holds both forms: the native registers, then the
 * normalized ones at the same indexes. */
static float
sixel_metal_retained_chroma_range(int space, int lookup)
{
    sixel_color_geometry_t const *geometry;

    if (lookup == SIXEL_LUT_POLICY_NONE || lookup == SIXEL_LUT_POLICY_FHEDT)
        return 1.0f;
    geometry = sixel_color_geometry(space);
    return geometry->maximum[1] - geometry->minimum[1];
}

static size_t
sixel_metal_retained_palette_bytes(float range, int colors)
{
    return (size_t)colors * 3 * sizeof(float) * (range > 1.0f ? 2 : 1);
}

static void
sixel_metal_retained_copy_palette(float *target, float const *entries,
    float range, int colors)
{
    int i;

    memcpy(target, entries, (size_t)colors * 3 * sizeof(float));
    if (range <= 1.0f) return;
    target += 3 * colors;
    for (i = 0; i < colors; ++i) {
        target[3 * i] = entries[3 * i];
        target[3 * i + 1] = entries[3 * i + 1] / range;
        target[3 * i + 2] = entries[3 * i + 2] / range;
    }
}

static SIXELSTATUS
sixel_metal_retained_describe_lookup(sixel_allocator_t *allocator,
    int lookup, int colors, int space,
    sixel_gpu_lookup_rgbf32_program_view_t *program)
{
    sixel_factory_t *factory;
    void *service;
    SIXELSTATUS status;

    status = sixel_components_getservice("services/factory", &service);
    if (status != SIXEL_OK) return status;
    factory = service;
    status = sixel_gpu_palette_describe_rgbf32_lookup(factory, allocator,
        lookup, colors, program);
    factory->vtbl->unref(factory);
    if (status != SIXEL_OK) return status;
    if (space == SIXEL_COLORSPACE_OKLAB)
        program->source_prefix = "#define SIXEL_OKLAB_WORKSPACE 1\n"
            "#define SIXEL_NATIVE_LOOKUP_EXACT 1\n"
            "#define SIXEL_LOOKUP_CHROMA_SPAN 1.0f\n";
    else if (space == SIXEL_COLORSPACE_LAB_D65)
        program->source_prefix = "#define SIXEL_NATIVE_LOOKUP_EXACT 1\n"
            "#define SIXEL_LOOKUP_CHROMA_SPAN 1.0f\n"
            "#define SIXEL_LOOKUP_NORMALIZED_CHROMA 3.0f\n";
    else if (space == SIXEL_COLORSPACE_DIN99D)
        program->source_prefix = "#define SIXEL_NATIVE_LOOKUP_EXACT 1\n"
            "#define SIXEL_LOOKUP_CHROMA_SPAN 1.0f\n"
            "#define SIXEL_LOOKUP_NORMALIZED_CHROMA 2.0f\n";
    else if (space == SIXEL_COLORSPACE_SRGB_LINEAR)
        program->source_prefix = "#define SIXEL_NATIVE_LOOKUP_EXACT 1\n";
    return status;
}

struct sixel_gpu_retained_metal_float32_solution {
    id<MTLBuffer> indexes, queries;
    sixel_allocator_t *allocator;
    float palette[3 * SIXEL_PALETTE_MAX];
    float const *pixels;
    char const *lookup_prefix;
    uint32_t lookup_dist2;
    int width, height, lookup, method, scan, clamp, space;
    int lso2_gain, perturb_seed;
    float perturb;
    double threshold, deadzone;
    uint32_t colors;
};

SIXEL_INTERNAL_API void
sixel_gpu_retained_metal_float32_solution_free(
    sixel_gpu_retained_metal_float32_solution_t *solved)
{
    sixel_allocator_t *allocator;

    if (solved == NULL) return;
    allocator = solved->allocator;
    [solved->indexes release];
    [solved->queries release];
    sixel_allocator_free(allocator, solved);
    sixel_allocator_unref(allocator);
}

static int
sixel_gpu_retained_metal_float32_explicit_lookup(int lookup)
{
    return lookup == SIXEL_LUT_POLICY_ORDERED ||
        lookup == SIXEL_LUT_POLICY_VPTREE ||
        lookup == SIXEL_LUT_POLICY_5BIT ||
        lookup == SIXEL_LUT_POLICY_6BIT ||
        lookup == SIXEL_LUT_POLICY_GRIDLUT ||
        lookup == SIXEL_LUT_POLICY_CERTLUT ||
        lookup == SIXEL_LUT_POLICY_EYTZINGER ||
        lookup == SIXEL_LUT_POLICY_RBC ||
        lookup == SIXEL_LUT_POLICY_MAHALANOBIS ||
        lookup == SIXEL_LUT_POLICY_DELAUNAY ||
        lookup == SIXEL_LUT_POLICY_NONE ||
        lookup == SIXEL_LUT_POLICY_BLOCKCULL ||
        lookup == SIXEL_LUT_POLICY_FHEDT;
}

static int
sixel_gpu_retained_metal_float32_atkinson_supports(int lookup)
{
    return lookup == SIXEL_LUT_POLICY_NONE ||
        lookup == SIXEL_LUT_POLICY_ORDERED ||
        lookup == SIXEL_LUT_POLICY_BLOCKCULL ||
        lookup == SIXEL_LUT_POLICY_VPTREE ||
        lookup == SIXEL_LUT_POLICY_5BIT ||
        lookup == SIXEL_LUT_POLICY_6BIT ||
        lookup == SIXEL_LUT_POLICY_GRIDLUT ||
        lookup == SIXEL_LUT_POLICY_CERTLUT ||
        lookup == SIXEL_LUT_POLICY_EYTZINGER ||
        lookup == SIXEL_LUT_POLICY_RBC ||
        lookup == SIXEL_LUT_POLICY_MAHALANOBIS ||
        lookup == SIXEL_LUT_POLICY_DELAUNAY ||
        lookup == SIXEL_LUT_POLICY_FHEDT;
}

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports_solve(int lookup, int method)
{
    if (method == SIXEL_DIFFUSE_FS || method == SIXEL_DIFFUSE_LSO2 ||
            method == SIXEL_DIFFUSE_SIERRA1 ||
            method == SIXEL_DIFFUSE_SIERRA2 ||
            method == SIXEL_DIFFUSE_SIERRA3)
        return sixel_gpu_retained_metal_float32_explicit_lookup(lookup);
    if (method == SIXEL_DIFFUSE_BURKES)
        return lookup == SIXEL_LUT_POLICY_ORDERED ||
            lookup == SIXEL_LUT_POLICY_VPTREE ||
            lookup == SIXEL_LUT_POLICY_5BIT ||
            lookup == SIXEL_LUT_POLICY_6BIT ||
            lookup == SIXEL_LUT_POLICY_GRIDLUT ||
            lookup == SIXEL_LUT_POLICY_CERTLUT ||
            lookup == SIXEL_LUT_POLICY_EYTZINGER ||
            lookup == SIXEL_LUT_POLICY_RBC ||
            lookup == SIXEL_LUT_POLICY_MAHALANOBIS ||
            lookup == SIXEL_LUT_POLICY_DELAUNAY ||
            lookup == SIXEL_LUT_POLICY_NONE ||
            lookup == SIXEL_LUT_POLICY_BLOCKCULL ||
            lookup == SIXEL_LUT_POLICY_FHEDT;
    if (method == SIXEL_DIFFUSE_STUCKI)
        return lookup == SIXEL_LUT_POLICY_ORDERED ||
            lookup == SIXEL_LUT_POLICY_VPTREE ||
            lookup == SIXEL_LUT_POLICY_5BIT ||
            lookup == SIXEL_LUT_POLICY_6BIT ||
            lookup == SIXEL_LUT_POLICY_GRIDLUT ||
            lookup == SIXEL_LUT_POLICY_CERTLUT ||
            lookup == SIXEL_LUT_POLICY_EYTZINGER ||
            lookup == SIXEL_LUT_POLICY_RBC ||
            lookup == SIXEL_LUT_POLICY_MAHALANOBIS ||
            lookup == SIXEL_LUT_POLICY_DELAUNAY ||
            lookup == SIXEL_LUT_POLICY_NONE ||
            lookup == SIXEL_LUT_POLICY_BLOCKCULL ||
            lookup == SIXEL_LUT_POLICY_FHEDT;
    if (method == SIXEL_DIFFUSE_JAJUNI)
        return lookup == SIXEL_LUT_POLICY_ORDERED ||
            lookup == SIXEL_LUT_POLICY_VPTREE ||
            lookup == SIXEL_LUT_POLICY_5BIT ||
            lookup == SIXEL_LUT_POLICY_6BIT ||
            lookup == SIXEL_LUT_POLICY_GRIDLUT ||
            lookup == SIXEL_LUT_POLICY_CERTLUT ||
            lookup == SIXEL_LUT_POLICY_EYTZINGER ||
            lookup == SIXEL_LUT_POLICY_RBC ||
            lookup == SIXEL_LUT_POLICY_MAHALANOBIS ||
            lookup == SIXEL_LUT_POLICY_DELAUNAY ||
            lookup == SIXEL_LUT_POLICY_NONE ||
            lookup == SIXEL_LUT_POLICY_BLOCKCULL ||
            lookup == SIXEL_LUT_POLICY_FHEDT;
    return method == SIXEL_DIFFUSE_ATKINSON &&
        sixel_gpu_retained_metal_float32_atkinson_supports(lookup);
}

static int
sixel_metal_retained_workspace_lookup(int space, int lookup, int method)
{
    if (lookup != SIXEL_LUT_POLICY_AUTO) return lookup;
    /* AUTO uses the normalized metric on the CPU. NONE matches it only
     * when every axis already has unit range. */
    if (sixel_metal_retained_chroma_range(space, SIXEL_LUT_POLICY_ORDERED)
            > 1.0f) return SIXEL_LUT_POLICY_ORDERED;
    /* This is the queued GPU lookup default after dither resolution. */
    return sixel_gpu_retained_metal_float32_supports_solve(
        SIXEL_LUT_POLICY_ORDERED, method)
        ? SIXEL_LUT_POLICY_ORDERED : SIXEL_LUT_POLICY_NONE;
}

/* The recorder uses half-unit steps for the symmetric chroma bounds.
 * Gamma and linear RGB have no signed chroma. */
static int
sixel_metal_retained_clamp(int policy, int space)
{
    sixel_color_geometry_t const *geometry;
    int chroma;

    geometry = sixel_color_geometry(space);
    chroma = (int)(-2.0f * geometry->minimum[1]);
    return policy | (chroma << 2);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_gpu_retained_metal_float32_solve(sixel_dither_t *dither,
    sixel_frame_interface_t *source,
    sixel_gpu_retained_metal_float32_solution_t **slot)
{
    sixel_gpu_retained_metal_float32_solution_t *solved;
    sixel_frame_pixels_view_t input;
    sixel_palette_float32_entries_view_t palette;
    sixel_gpu_lookup_rgbf32_program_view_t lookup = {0};
    sixel_fhedt_feedback_program_t feedback;
    sixel_fs_metal_float32_resident_options_t fs;
    sixel_metal_float32_diffusion_record_t diffusion;
    char const *label;
    id<MTLDevice> device;
    id<MTLBuffer> pixels, table, failure;
    id<MTLCommandBuffer> command;
    size_t count, bytes, palette_bytes;
    float range;
    double started, submitted;
    int colors, trace_wait, space, workspace_fhedt, policy, clamp;
    SIXELSTATUS status;

    if (dither->palette == NULL ||
            !dither->use_rgb101_palette ||
            (dither->gpu_policy != SIXEL_GPU_POLICY_FORCE &&
             dither->gpu_policy != SIXEL_GPU_POLICY_OFFLOAD) ||
            (dither->keycolor >= 0 && !dither->keycolor_reserved))
        return SIXEL_FALSE;
    status = sixel_frame_get_work_pixels(source, &input);
    if (status != SIXEL_OK) return status;
    space = sixel_pixelformat_get_colorspace(input.pixelformat);
    if (space && !sixel_gpu_retained_metal_float32_supports_workspace(
            space, dither->lut_policy, dither->method_for_diffuse))
        return SIXEL_FALSE;
    policy = space ? sixel_metal_retained_workspace_lookup(space,
        dither->lut_policy, dither->method_for_diffuse) : dither->lut_policy;
    if (!sixel_gpu_retained_metal_float32_supports_solve(
            policy, dither->method_for_diffuse)) return SIXEL_FALSE;
    workspace_fhedt = space && policy == SIXEL_LUT_POLICY_FHEDT;
    clamp = sixel_metal_retained_clamp(dither->clamp_policy, space);
    if (!SIXEL_WORKFORMAT_IS_FLOAT32(input.pixelformat) ||
            input.pixels_float32 == NULL || input.width <= 0 ||
            input.height <= 0 ||
            (uint64_t)input.width * input.height > UINT32_MAX)
        return SIXEL_FALSE;
    count = (size_t)input.width * input.height;
    if (count > SIZE_MAX / (3 * sizeof(float))) return SIXEL_FALSE;
    bytes = count * 3 * sizeof(float);
    pixels = sixel_frame_get_metal_input(source, input.pixels_float32);
    if ([pixels length] < bytes) return SIXEL_FALSE;
    device = [pixels device];
    status = dither->palette->vtbl->get_entries_float32(dither->palette,
        &palette);
    if (status != SIXEL_OK) return status;
    if (palette.entry_count > SIXEL_PALETTE_MAX) return SIXEL_FALSE;
    colors = (int)palette.entry_count - (dither->keycolor_reserved != 0);
    if (colors <= 0 ||
            (dither->keycolor_reserved && dither->keycolor != colors) ||
            palette.entries == NULL ||
            palette.depth != 3 * (int)sizeof(float) ||
            palette.entries_size < palette.entry_count * 3 * sizeof(float))
        return SIXEL_FALSE;
    if (workspace_fhedt) {
        status = sixel_metal_retained_describe_workspace_fhedt(dither, space,
            &lookup);
        if (status != SIXEL_OK) return status;
    } else if (policy == SIXEL_LUT_POLICY_FHEDT) {
        status = sixel_metal_retained_describe_fhedt(dither, palette.entries,
            colors, &feedback, &lookup);
        if (status != SIXEL_OK) return status;
    } else if (policy != SIXEL_LUT_POLICY_NONE) {
        status = sixel_metal_retained_describe_lookup(dither->allocator,
            policy, colors, space, &lookup);
        if (status != SIXEL_OK) return status;
    }
    if (*slot == NULL) {
        *slot = sixel_allocator_calloc(dither->allocator, 1, sizeof(**slot));
        if (*slot == NULL) return SIXEL_BAD_ALLOCATION;
        sixel_allocator_ref(dither->allocator);
        (*slot)->allocator = dither->allocator;
    }
    solved = *slot;
    if (sixel_metal_retained_reserve_on(device, &solved->indexes,
            count) == nil ||
            sixel_metal_retained_reserve_on(device, &solved->queries,
                bytes) == nil) return SIXEL_BAD_ALLOCATION;

    palette_bytes = (size_t)colors * 3 * sizeof(float);
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    started = trace_wait ? sixel_timer_monotonic() : 0.0;
    status = SIXEL_RUNTIME_ERROR;
    (void)pthread_mutex_lock(&g_diffusion_solve_lock);
    @autoreleasepool {
        if (g_diffusion_solve_queue == nil) g_diffusion_solve_queue =
            [device newCommandQueue];
        if ([g_diffusion_solve_queue device] != device) goto done;
        range = sixel_metal_retained_chroma_range(space, policy);
        table = space && range <= 1.0f
            ? sixel_palette_metal_float32(dither->palette, palette.entries)
            : nil;
        if ([table device] != device || [table length] < palette_bytes) {
            table = sixel_metal_retained_reserve_on(device,
                &g_diffusion_solve_palette,
                sixel_metal_retained_palette_bytes(range, colors));
            if (table != nil)
                sixel_metal_retained_copy_palette([table contents],
                    palette.entries, range, colors);
        }
        failure = sixel_metal_retained_reserve_on(device,
            &g_diffusion_solve_status, sizeof(uint32_t));
        if (table == nil || failure == nil) goto done;
        *(uint32_t *)[failure contents] = 0;
        command = [g_diffusion_solve_queue commandBuffer];
        if (command == nil) goto done;
        if (dither->method_for_diffuse == SIXEL_DIFFUSE_FS) {
            label = "fs";
            fs = (sixel_fs_metal_float32_resident_options_t){
                dither->method_for_scan, clamp,
                lookup.tile_edge == 0, (unsigned int)colors,
                lookup.logical_name != NULL ? &lookup : NULL,
                dither->clamp_threshold, dither->diffusion_deadzone,
                dither->diffusion_perturb,
                (uint32_t)dither->diffusion_perturb_seed
            };
            status = sixel_fs_metal_float32_record(command, pixels, table,
                nil, 0, solved->indexes, failure, 0, solved->queries,
                input.width, input.height, 0, &fs, &g_fs_solve_scratch);
        } else {
            if (workspace_fhedt) {
                status = sixel_lookup_fhedt_metal_float32_record_workspace(
                    command, table, (uint32_t)colors, failure,
                    &g_diffusion_solve_fhedt_workspace, space);
                if (status != SIXEL_OK) goto done;
                lookup.build_entry = NULL;
            }
            diffusion = (sixel_metal_float32_diffusion_record_t){
                .command = command, .pixels = pixels, .palette = table,
                .indexes = solved->indexes, .failure = failure,
                .queries = solved->queries, .width = (unsigned int)input.width,
                .height = (unsigned int)input.height,
                .colors = (unsigned int)colors, .scan = dither->method_for_scan,
                .lookup = lookup.logical_name != NULL ? &lookup : NULL,
                .lookup_workspace =
                    workspace_fhedt ? g_diffusion_solve_fhedt_workspace : nil
            };
            sixel_dither_policy_capture_options(dither, &diffusion.options);
            diffusion.options.clamp_policy = clamp;
            if (dither->method_for_diffuse == SIXEL_DIFFUSE_ATKINSON) {
                label = "atkinson";
                status = sixel_atkinson_metal_float32_record_retained(
                    &diffusion, &g_atkinson_solve_scratch);
            } else if (dither->method_for_diffuse == SIXEL_DIFFUSE_JAJUNI) {
                label = "jajuni";
                status = sixel_jajuni_metal_float32_record_retained(
                    &diffusion, &g_jajuni_solve_scratch);
            } else if (dither->method_for_diffuse == SIXEL_DIFFUSE_BURKES) {
                label = "burkes";
                status = sixel_burkes_metal_float32_record_retained(
                    &diffusion, &g_burkes_solve_scratch);
            } else if (dither->method_for_diffuse == SIXEL_DIFFUSE_SIERRA1) {
                label = "sierra1";
                status = sixel_sierra1_metal_float32_record_retained(
                    &diffusion, &g_sierra1_solve_scratch);
            } else if (dither->method_for_diffuse == SIXEL_DIFFUSE_SIERRA2) {
                label = "sierra2";
                status = sixel_sierra2_metal_float32_record_retained(
                    &diffusion, &g_sierra2_solve_scratch);
            } else if (dither->method_for_diffuse == SIXEL_DIFFUSE_SIERRA3) {
                label = "sierra3";
                status = sixel_sierra3_metal_float32_record_retained(
                    &diffusion, &g_sierra3_solve_scratch);
            } else if (dither->method_for_diffuse == SIXEL_DIFFUSE_LSO2) {
                label = "lso2";
                status = sixel_lso2_metal_float32_record_retained(
                    &diffusion, &g_lso2_solve_scratch);
            } else {
                label = "stucki";
                status = sixel_stucki_metal_float32_record_retained(
                    &diffusion, &g_stucki_solve_scratch);
            }
        }
        if (status != SIXEL_OK) goto done;
        submitted = trace_wait ? sixel_timer_monotonic() : 0.0;
        [command commit];
        sixel_thread_work_end();
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        sixel_thread_work_begin();
        if ([command status] != MTLCommandBufferStatusCompleted) {
            status = SIXEL_RUNTIME_ERROR;
            goto done;
        }
        if (*(uint32_t *)[failure contents] != 0) {
            status = SIXEL_BAD_INPUT;
            goto done;
        }
        memcpy(solved->palette, palette.entries, palette_bytes);
        solved->pixels = input.pixels_float32;
        solved->width = input.width;
        solved->height = input.height;
        solved->lookup = policy;
        solved->space = space;
        /* FHEDT's prefix identifies the resolution and refinement. The
         * distance mode is a runtime constant in its shader configuration. */
        solved->lookup_prefix = lookup.source_prefix;
        solved->lookup_dist2 = !space &&
            policy == SIXEL_LUT_POLICY_FHEDT
            ? feedback.configuration.dist2 : 0;
        solved->method = dither->method_for_diffuse;
        solved->scan = dither->method_for_scan;
        solved->clamp = dither->clamp_policy;
        solved->lso2_gain = dither->lso2_gain;
        solved->threshold = dither->clamp_threshold;
        solved->deadzone = dither->diffusion_deadzone;
        solved->perturb = dither->diffusion_perturb;
        solved->perturb_seed = dither->diffusion_perturb_seed;
        solved->colors = (uint32_t)colors;
        if (trace_wait)
            sixel_trace_topic_message("gpu_wait",
                "fp32 %s ahead lookup=%s started=%.6f submitted=%.6f"
                " completed=%.6f execution_ms=%.3f gpu_start=%.6f"
                " gpu_end=%.6f",
                label,
                lookup.logical_name != NULL ? lookup.logical_name : "none",
                started, submitted,
                sixel_timer_monotonic(),
                (command.GPUEndTime - command.GPUStartTime) * 1000.0,
                command.GPUStartTime, command.GPUEndTime);
    done:
        (void)pthread_mutex_unlock(&g_diffusion_solve_lock);
    }
    return status;
}

/* Resolve overlapping distance bounds in double, using the first register
 * on a tie. This is internal to the Metal dispatch and uses its RGB layout. */
static int
sixel_metal_retained_exact_index(float const *pixel, float const *palette,
    int ncolors)
{
    double minimum, distance, difference;
    int i, channel, index;

    index = -1;
    minimum = DBL_MAX;
    for (i = 0; i < ncolors; ++i) {
#pragma clang fp contract(off)
        distance = 0.0;
        for (channel = 0; channel < 3; ++channel) {
            difference = (double)pixel[channel] -
                         (double)palette[3 * i + channel];
            distance += difference * difference;
        }
        if (distance < minimum) {
            minimum = distance;
            index = i;
        }
    }
    return index;
}

static int
sixel_metal_retained_prepare_pipeline(
    sixel_gpu_retained_metal_float32_query_t const *component,
    sixel_gpu_lookup_rgbf32_program_view_t const *program, int preindexed,
    int space)
{
    NSMutableString *source;
    NSString *chunk;
    size_t i;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    id<MTLComputePipelineState> *pipeline;
    int workspace_fhedt;

    workspace_fhedt = space && program != NULL &&
        program->build_entry != NULL &&
        strcmp(program->build_entry, "fhedt_oklab_build") == 0;
    pipeline = program != NULL ? &g_retained_lookup_delta_pipeline :
        &g_retained_delta_pipeline;
    if (*pipeline != nil && (program == NULL
            ? g_retained_exhaustive_component == component->source &&
              preindexed == g_retained_preindexed &&
              space == g_retained_exhaustive_space
            : g_retained_component == component->source &&
              program->chunks == g_retained_lookup_chunks &&
              space == g_retained_lookup_space &&
              preindexed == g_retained_lookup_preindexed)) {
        return 1;
    }
    source = [NSMutableString string];
    if (program != NULL) {
        [source appendString:@"#define RGBF32_DELTA_LOOKUP 1\n"];
        if (program->source_prefix != NULL)
            [source appendString:
                [NSString stringWithUTF8String:program->source_prefix]];
        for (i = 0; i < program->chunk_count; ++i) {
            chunk = [NSString stringWithUTF8String:program->chunks[i]];
            if (chunk == nil) return 0;
            [source appendString:chunk];
        }
    }
    if (space == SIXEL_COLORSPACE_OKLAB && program == NULL)
        [source appendString:@"#define SIXEL_OKLAB_WORKSPACE 1\n"];
    if (space && space != SIXEL_COLORSPACE_OKLAB) {
        [source appendString:@"#define SIXEL_NATIVE_WORKSPACE 1\n"
                              "#define LIBSIXEL_NAMED_WORKSPACE_ONLY 1\n"];
        sixel_filter_colors_metal_float32_append_shader(
            (__bridge void *)source);
    }
    if (preindexed)
        [source appendString:@"#define RGBF32_DELTA_PREINDEXED 1\n"];
    if (component->exact != NULL)
        [source appendString:@"#define SIXEL_RGBF32_RETAINED_POSITIONAL 1\n"];
    for (i = 0; component->source[i] != NULL; ++i) {
        chunk = [NSString stringWithUTF8String:component->source[i]];
        if (chunk == nil) return 0;
        [source appendString:chunk];
    }
    for (i = 0; gpu_rgbf32_retained_source[i] != NULL; ++i) {
        chunk = [NSString stringWithUTF8String:gpu_rgbf32_retained_source[i]];
        if (chunk == nil) return 0;
        [source appendString:chunk];
    }
    /* The query's error bound and nonfinite checks require safe math. */
    options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    /* This option is also available on Metal SDKs before mathMode. */
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [g_retained_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    [*pipeline release];
    *pipeline = nil;
    if (program != NULL) {
        [g_retained_lookup_builder release];
        g_retained_lookup_builder = nil;
        [g_retained_fhedt_seeds release];
        g_retained_fhedt_seeds = nil;
        g_retained_lookup_count = 0;
        if (!preindexed && program->tile_edge == 0) {
            function = [library newFunctionWithName:
                [NSString stringWithUTF8String:program->build_entry]];
            if (function != nil) {
                g_retained_lookup_builder = [g_retained_device
                    newComputePipelineStateWithFunction:function error:&error];
            }
            [function release];
        }
    }
    if (workspace_fhedt && !preindexed) {
        function = [library newFunctionWithName:@"fhedt_oklab_seeds"];
        if (function != nil)
            g_retained_fhedt_seeds = [g_retained_device
                newComputePipelineStateWithFunction:function error:&error];
        [function release];
    }
    function = [library newFunctionWithName:preindexed
        ? @"sixel_gpu_palette_rgbf32_fhedt_delta" : program != NULL
        ? @"sixel_gpu_palette_rgbf32_lookup_delta"
        : @"sixel_gpu_palette_rgbf32_none_delta"];
    if (function != nil) {
        *pipeline = [g_retained_device
            newComputePipelineStateWithFunction:function error:&error];
    }
    [function release];
    [library release];
    if (*pipeline == nil || (!preindexed &&
            ((workspace_fhedt && g_retained_fhedt_seeds == nil) ||
             (program != NULL && program->tile_edge == 0 &&
              g_retained_lookup_builder == nil)))) {
        [*pipeline release];
        *pipeline = nil;
        if (program != NULL) {
            [g_retained_lookup_builder release];
            g_retained_lookup_builder = nil;
        }
        sixel_metal_retained_set_message(
            "gpu palette apply: Metal FP32 pipeline unavailable", error);
        return 0;
    }
    if (program != NULL) {
        g_retained_component = component->source;
        g_retained_lookup_chunks = program->chunks;
        g_retained_lookup_space = space;
        g_retained_lookup_preindexed = preindexed;
    } else {
        g_retained_exhaustive_component = component->source;
        g_retained_preindexed = preindexed;
        g_retained_exhaustive_space = space;
    }
    return 1;
}

/* Match the scalar RGB101 keep rule at overlapping FP32 error bounds.
 * The palette levels are rounded to float before the distance comparison. */
static unsigned char
sixel_metal_retained_exact_keep(float const *query,
    unsigned char const *history, unsigned char const *wire,
    float const *levels, double threshold)
{
    double a, b, keep, paint;
    int c, within;

    keep = paint = 0.0;
    within = 1;
    for (c = 0; c < 3; ++c) {
        a = (double)query[c] - levels[history[c]];
        b = (double)query[c] - levels[wire[c]];
        within = within && fabs(a) <= threshold;
        keep += a * a;
        paint += b * b;
    }
    if (!within && keep > paint) return SIXEL_INDEXED_PAINT;
    return within && threshold > 0.0 && keep > 0.0
        ? SIXEL_INDEXED_KEEP_APPROXIMATE : SIXEL_INDEXED_KEEP;
}

typedef struct sixel_metal_retained_delta_params {
    uint32_t pixels, colors, width, stride, origin, enabled;
    uint32_t threshold, tiled, height, compare_query, allow_omission;
    uint32_t separate_indexes, space;
} sixel_metal_retained_delta_params_t;

SIXEL_INTERNAL_API void
sixel_gpu_retained_metal_float32_prepare(
    sixel_gpu_retained_metal_float32_query_t const *component)
{
    static dispatch_once_t submitted;

    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                sixel_gpu_device_interface_t *device;
                id<MTLDevice> native;
                double start;

                @autoreleasepool {
                    if (sixel_gpu_device_acquire(&device) != SIXEL_OK) return;
                    native = sixel_gpu_metal_device(device);
                    if (native != nil) {
                        start = sixel_trace_topic_is_enabled("metal_startup")
                            ? sixel_timer_monotonic() : 0;
                        (void)pthread_mutex_lock(&g_retained_lock);
                        if (sixel_metal_retained_prepare_device(native))
                            (void)sixel_metal_retained_prepare_pipeline(
                                    component, NULL, 0, 0);
                        (void)pthread_mutex_unlock(&g_retained_lock);
                        if (start != 0)
                            sixel_trace_topic_message("metal_startup",
                                "float32_delta_preparation ms=%.3f",
                                1000.0 * (sixel_timer_monotonic() - start));
                    }
                    device->vtbl->unref(device);
                }
            });
    });
}

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports_diffusion(int lookup, int method)
{
    return sixel_gpu_retained_metal_float32_supports_solve(lookup, method);
}

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_workspace_fhedt(int space,
    sixel_lookup_policy_configuration_t const *config)
{
    double weight;

    weight = space == SIXEL_COLORSPACE_SRGB_LINEAR ? 1.0 :
        space == SIXEL_COLORSPACE_DIN99D ? 2.0 : 3.0;
    return config->fhedt_resolution == 64 && config->fhedt_refine == 1 &&
        !config->fhedt_use_cache && !config->fhedt_use_dist2 &&
        config->fhedt_weights[0] == weight && config->fhedt_weights[1] == 1.0 &&
        config->fhedt_weights[2] == 1.0;
}

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports_workspace(int space, int lookup,
    int method)
{
    if (space != SIXEL_COLORSPACE_OKLAB) {
        if (space != SIXEL_COLORSPACE_SRGB_LINEAR &&
                space != SIXEL_COLORSPACE_LAB_D65 &&
                space != SIXEL_COLORSPACE_DIN99D) return 0;
    }
    /* The palette setter resolves AUTO to FS or Atkinson. Both support
     * the same lookup set. Exact palettes can skip diffusion entirely. */
    if (method == SIXEL_DIFFUSE_AUTO) method = SIXEL_DIFFUSE_FS;
    lookup = sixel_metal_retained_workspace_lookup(space, lookup, method);
    return sixel_gpu_retained_metal_float32_supports(lookup, method);
}

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports_workspace_solve(int space, int lookup,
    int method)
{
    if (!sixel_gpu_retained_metal_float32_supports_workspace(space, lookup,
            method)) return 0;
    /* The planner sees AUTO before the frame's palette size is known. */
    if (method == SIXEL_DIFFUSE_AUTO) method = SIXEL_DIFFUSE_FS;
    return sixel_gpu_retained_metal_float32_supports_solve(
        sixel_metal_retained_workspace_lookup(space, lookup, method), method);
}

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports(int lookup, int method)
{
    if (sixel_gpu_retained_metal_float32_supports_diffusion(lookup, method))
        return 1;
    switch (lookup) {
    case SIXEL_LUT_POLICY_NONE:
    case SIXEL_LUT_POLICY_ORDERED:
    case SIXEL_LUT_POLICY_VPTREE:
    case SIXEL_LUT_POLICY_5BIT:
    case SIXEL_LUT_POLICY_6BIT:
    case SIXEL_LUT_POLICY_GRIDLUT:
    case SIXEL_LUT_POLICY_CERTLUT:
    case SIXEL_LUT_POLICY_EYTZINGER:
    case SIXEL_LUT_POLICY_RBC:
    case SIXEL_LUT_POLICY_MAHALANOBIS:
    case SIXEL_LUT_POLICY_DELAUNAY:
    case SIXEL_LUT_POLICY_BLOCKCULL:
    case SIXEL_LUT_POLICY_FHEDT:
        return method == SIXEL_DIFFUSE_NONE ||
            method == SIXEL_DIFFUSE_A_DITHER ||
            method == SIXEL_DIFFUSE_X_DITHER ||
            method == SIXEL_DIFFUSE_BLUENOISE_DITHER;
    default:
        return 0;
    }
}

/* FHEDT cell and corner ties are resolved by its own provider before
 * retained comparison. The provider writes into the frame's shared index
 * plane; the comparison pass reads those indexes in place. */
static SIXELSTATUS
sixel_metal_retained_map_fhedt(sixel_dither_t *dither,
    sixel_palette_apply_run_request_t const *run,
    sixel_frame_pixels_view_t const *input,
    sixel_palette_float32_entries_view_t const *colors, unsigned int count)
{
    sixel_gpu_palette_request_t request;
    sixel_lookup_policy_configuration_t configuration;
    sixel_dither_policy_options_t options;
    SIXELSTATUS status;

    status = sixel_dither_get_lookup_configuration(dither,
        SIXEL_PIXELFORMAT_RGBFLOAT32, &configuration);
    if (status != SIXEL_OK) return status;
    sixel_dither_policy_capture_options(dither, &options);
    memset(&request, 0, sizeof(request));
    request.policy = SIXEL_GPU_POLICY_FORCE;
    request.dest = run->result->indexes;
    request.dest_scratch = 1;
    request.pixels = (unsigned char const *)input->pixels_float32;
    request.metal_input = sixel_frame_get_metal_input(run->source,
        input->pixels_float32);
    request.pixel_count = run->result->pixels;
    request.width = input->width;
    request.height = input->height;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.ncolors = (int)count;
    request.palette_float = colors->entries;
    request.palette_float_size = colors->entries_size;
    request.palette_float_depth = colors->depth;
    request.lut_policy = SIXEL_LUT_POLICY_FHEDT;
    request.method_for_diffuse = dither->method_for_diffuse;
    request.allocator = run->result->allocator;
    request.positional_strength_override = 1;
    request.positional_strength = dither->method_for_diffuse ==
        SIXEL_DIFFUSE_A_DITHER ? options.a_dither_strength
                              : options.x_dither_strength;
    request.bluenoise_fp32_options = &options;
    request.bluenoise_gradient_map = dither->bluenoise_gradient_map;
    request.bluenoise_gradient_map_size = dither->bluenoise_gradient_map_size;
    request.bluenoise_gradient_width = dither->bluenoise_gradient_width;
    request.bluenoise_gradient_height = dither->bluenoise_gradient_height;
    sixel_gpu_palette_set_lookup_configuration(&request, &configuration);
    return sixel_gpu_palette_apply(&request);
}

/* Diffusion needs FHEDT inside the phase solver, with the same
 * configuration checks as ordinary FP32 palette application. */
static SIXELSTATUS
sixel_metal_retained_describe_fhedt(sixel_dither_t *dither,
    float const *palette, int colors, sixel_fhedt_feedback_program_t *feedback,
    sixel_gpu_lookup_rgbf32_program_view_t *program)
{
    sixel_lookup_policy_configuration_t configuration;
    sixel_gpu_palette_request_t request = {0};
    SIXELSTATUS status;

    status = sixel_dither_get_lookup_configuration(dither,
        SIXEL_PIXELFORMAT_RGBFLOAT32, &configuration);
    if (status != SIXEL_OK) return status;
    sixel_gpu_palette_set_lookup_configuration(&request, &configuration);
    if (!sixel_gpu_palette_fhedt_is_supported(&request)) {
        sixel_helper_set_additional_message(
            "Metal FP32 FHEDT requires uniform weights and cache=0.");
        return SIXEL_FEATURE_ERROR;
    }
    return sixel_lookup_fhedt_metal_float32_feedback(palette, colors,
        request.fhedt_resolution, request.fhedt_refine,
        request.fhedt_use_dist2, feedback, program);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_gpu_retained_metal_float32_run(sixel_dither_t *dither,
    sixel_palette_apply_run_request_t const *run, int lookup,
    sixel_gpu_retained_metal_float32_query_t const *component)
{
    sixel_indexed_frame_t *frame;
    sixel_indexed_frame_description_t const *desc;
    sixel_frame_pixels_view_t input;
    sixel_palette_float32_entries_view_t colors;
    sixel_wire_palette_view_t wire;
    sixel_retained_gpu_read_view_t gpu_history;
    sixel_retained_read_view_t history;
    sixel_metal_retained_delta_params_t params;
    sixel_gpu_lookup_rgbf32_program_view_t lookup_program = {0};
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    sixel_fhedt_feedback_program_t fhedt_feedback;
    unsigned char rgb[SIXEL_PALETTE_MAX * 3];
    float levels[256], levels_low[256];
    float linear[256 * 2];
    double decoded;
    id<MTLBuffer> pixels, table, indexes, skip, old, valid, uncertain;
    id<MTLBuffer> workspace, noise, gradient, queries, failure;
    sixel_fs_metal_float32_resident_options_t fs_options;
    sixel_metal_float32_diffusion_record_t diffusion;
    sixel_dither_cost_metal_float32_record_t cost;
    sixel_dither_policy_options_t dither_options;
    sixel_gpu_retained_metal_float32_solution_t const *solved;
    id<MTLComputePipelineState> pipeline;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    uint32_t const *flags;
    uint32_t thresholds[1024], counts[2], no_activity;
    sixel_delta_mask_t spatial;
    double recheck_query[3];
    uint32_t word, code, cell, x, y;
    float const *query, *comparison, *corrected;
    float adjusted[3];
    int repair_order[SIXEL_PALETTE_MAX];
    size_t bytes, palette_bytes, flag_bytes, i, offset, total, rechecks;
    float range;
    NSUInteger lanes, tiles_x, groups, rows, tile_rows;
    int index, native, build, repair_ready, recheck_index;
    double threshold, setup_start, setup_end, submitted, completed;
    int trace_wait, preindexed, diffuse, space, native_palette, fused;
    int body_ready, workspace_fhedt, weighted, automatic;
    SIXELSTATUS status;

    fused = 0;
    body_ready = 0;
    frame = run->result;
    desc = &frame->description;
    if (run->cancel != NULL && run->cancel(run->cancel_context))
        return SIXEL_INTERRUPTED;
    status = sixel_frame_get_work_pixels(run->source, &input);
    if (status != SIXEL_OK) return status;
    status = dither->palette->vtbl->get_entries_float32(dither->palette,
        &colors);
    if (status != SIXEL_OK) return status;
    status = sixel_wire_palette_get_view(desc->palette, &wire);
    if (status != SIXEL_OK) return status;
    space = sixel_pixelformat_get_colorspace(input.pixelformat);
    if (space && !sixel_gpu_retained_metal_float32_supports_workspace(
            space, lookup, dither->method_for_diffuse))
        return SIXEL_FEATURE_ERROR;
    automatic = lookup == SIXEL_LUT_POLICY_AUTO;
    if (space) lookup = sixel_metal_retained_workspace_lookup(space, lookup,
        dither->method_for_diffuse);
    weighted = run->delta.byte_weight != 0 &&
        sixel_gpu_retained_metal_float32_supports_diffusion(lookup,
            dither->method_for_diffuse);
    /* The byte cost asks for one color at a time, which block culling cannot
     * answer. The ordered search finds the same colors. */
    if (weighted && lookup == SIXEL_LUT_POLICY_BLOCKCULL)
        lookup = SIXEL_LUT_POLICY_ORDERED;
    /* CERTLUT answers single queries faster, by the same exact distance. */
    if (weighted && automatic) lookup = SIXEL_LUT_POLICY_CERTLUT;
    workspace_fhedt = space && lookup == SIXEL_LUT_POLICY_FHEDT;
    if (!SIXEL_WORKFORMAT_IS_FLOAT32(input.pixelformat) ||
            input.pixels_float32 == NULL ||
            input.width != desc->width || input.height != desc->height ||
            colors.entries == NULL ||
            colors.depth != 3 * (int)sizeof(float) ||
            colors.entry_count != wire.count ||
            colors.entries_size < wire.count * 3 * sizeof(float) ||
            (desc->keycolor_reserved &&
             desc->keycolor != (int)wire.count - 1) ||
            frame->pixels > SIZE_MAX / (3 * sizeof(float)) ||
            frame->pixels > UINT32_MAX ||
            (uint64_t)desc->plane_width * desc->plane_height > UINT32_MAX ||
            run->delta.threshold > 255)
        return SIXEL_BAD_ARGUMENT;
    params.pixels = (uint32_t)frame->pixels;
    params.colors = (uint32_t)wire.count - (desc->keycolor_reserved != 0);
    if (params.colors == 0) return SIXEL_BAD_ARGUMENT;
    program = NULL;
    diffuse = sixel_gpu_retained_metal_float32_supports_diffusion(
        lookup, dither->method_for_diffuse);
    preindexed = (!space && lookup == SIXEL_LUT_POLICY_FHEDT) || diffuse;
    if (workspace_fhedt) {
        status = sixel_metal_retained_describe_workspace_fhedt(dither, space,
            &lookup_program);
        if (status != SIXEL_OK) {
            sixel_helper_set_additional_message(
                "Metal workspace FHEDT requires default lookup settings.");
            return SIXEL_FEATURE_ERROR;
        }
        program = &lookup_program;
    } else if (lookup == SIXEL_LUT_POLICY_FHEDT) {
        status = diffuse ? sixel_metal_retained_describe_fhedt(dither,
            colors.entries, (int)params.colors, &fhedt_feedback,
            &lookup_program) : sixel_metal_retained_map_fhedt(dither, run,
                &input, &colors, params.colors);
        if (status != SIXEL_OK) return status;
    } else if (lookup != SIXEL_LUT_POLICY_NONE) {
        status = sixel_metal_retained_describe_lookup(frame->allocator,
            lookup, (int)params.colors, space, &lookup_program);
        if (status != SIXEL_OK) return status;
        /* Diffusion has performed tile search before the linear keep pass. */
        if (!diffuse || (space && lookup_program.tile_edge == 0))
            program = &lookup_program;
    }
    if (diffuse)
        sixel_dither_policy_capture_options(dither, &dither_options);
    params.width = (uint32_t)desc->width;
    params.height = (uint32_t)desc->height;
    params.stride = (uint32_t)desc->plane_width;
    params.origin = (uint32_t)desc->origin_y * params.stride +
        (uint32_t)desc->origin_x;
    params.enabled = run->delta.enabled && run->baseline != NULL;
    params.threshold = run->delta.threshold;
    params.compare_query = run->delta.compare == SIXEL_DELTA_COMPARE_QUERY;
    /* Legacy plain lookup publishes the selected register even on a keep.
     * Newly admitted routes use the skip plane as the omission owner. */
    params.allow_omission = component->exact != NULL ||
        (lookup != SIXEL_LUT_POLICY_NONE &&
         lookup != SIXEL_LUT_POLICY_ORDERED &&
         lookup != SIXEL_LUT_POLICY_VPTREE && !preindexed);
    params.tiled = params.enabled ? run->delta.selection.tiled : 0;
    thresholds[0] = no_activity = 0;
    if (params.enabled && run->delta.selection.columns != 0) {
        if (params.tiled == 0 || params.tiled > 3 ||
                run->delta.selection.columns != 64 ||
                run->delta.selection.rows != 64 ||
                run->delta.selection.width != desc->width ||
                run->delta.selection.height != desc->height ||
                run->delta.selection.words == NULL ||
                run->delta.selection.word_count < 128 ||
                run->delta.selection.selected_threshold > 255 ||
                (run->delta.selection.cell_thresholds != NULL &&
                 run->delta.selection.cell_threshold_count < 4096) ||
                (params.tiled >= 2 &&
                 run->delta.selection.cell_thresholds == NULL))
            return SIXEL_BAD_ARGUMENT;
        /* Fold the selection bits and the adaptive ceiling into one byte
         * per local tile cell. The shader and the CPU recheck use it alike. */
        memset(thresholds, 0, sizeof(thresholds));
        if (params.tiled >= 2) {
            /* Spatial tiles keep their delay flags and a separate activity
             * map. The local threshold is resolved against each query. */
            spatial.tiled = params.tiled;
            spatial.columns = spatial.rows = 64;
            spatial.width = desc->width;
            spatial.height = desc->height;
            spatial.variable = 1;
            memcpy(spatial.levels, run->delta.selection.cell_thresholds,
                sizeof(spatial.levels));
            memcpy(spatial.cells, run->delta.selection.words,
                sizeof(spatial.cells));
            sixel_delta_pack_levels(thresholds, spatial.levels, 4096);
        }
        for (cell = 0; params.tiled == 1 && cell < 4096; ++cell) {
            code = params.threshold;
            word = run->delta.selection.words[cell / 32];
            if ((word >> (cell % 32)) & 1u) {
                code = run->delta.selection.cell_thresholds != NULL
                    ? run->delta.selection.cell_thresholds[cell]
                    : run->delta.selection.selected_threshold;
                if (code > params.threshold) code = params.threshold;
            }
            thresholds[cell / 4] |= code << ((cell % 4) * 8);
        }
    } else {
        params.tiled = 0;
    }
    memset(&history, 0, sizeof(history));
    memset(&gpu_history, 0, sizeof(gpu_history));
    if (params.enabled) {
        status = sixel_retained_read_get_view(run->baseline, &history);
        if (status != SIXEL_OK) return status;
        /* A new or fully invalidated plane has no retained samples. */
        if (diffuse && history.sequence == 0) {
            params.enabled = 0;
        } else {
            status = sixel_retained_read_get_gpu_view(run->baseline,
                frame->gpu_device, &gpu_history);
            if (status != SIXEL_OK) return status;
        }
    }
    for (i = 0; i < wire.count; ++i)
        memcpy(rgb + 3 * i, wire.colors[i].emitted_rgb, 3);
    for (i = 0; i < 256; ++i) {
        levels[i] = (float)(i / 255.0);
        levels_low[i] = (float)(i / 255.0 - (double)levels[i]);
        if (space || weighted) {
            decoded = sixel_color_decode_srgb(levels[i]);
            linear[2 * i] = (float)decoded;
            linear[2 * i + 1] = (float)(decoded - linear[2 * i]);
        }
    }
    bytes = frame->pixels * 3 * sizeof(float);
    palette_bytes = params.colors * 3 * sizeof(float);
    /* Every weighted choice reads the retained plane. */
    solved = weighted ? NULL : component->solved_diffusion;
    /* The ordered pass may bind a different palette or working frame.
     * Reuse only the inputs that produced these exact carried residuals. */
    if (solved != NULL && (solved->pixels != input.pixels_float32 ||
            solved->width != input.width || solved->height != input.height ||
            solved->lookup != lookup || solved->colors != params.colors ||
            solved->space != space ||
            solved->method != dither->method_for_diffuse ||
            solved->lookup_prefix != lookup_program.source_prefix ||
            (!space && lookup == SIXEL_LUT_POLICY_FHEDT &&
             solved->lookup_dist2 != fhedt_feedback.configuration.dist2) ||
            solved->scan != dither->method_for_scan ||
            solved->clamp != dither_options.clamp_policy ||
            (solved->method == SIXEL_DIFFUSE_LSO2 &&
             solved->lso2_gain != (int)dither_options.lso2_gain) ||
            solved->threshold != dither_options.clamp_threshold ||
            solved->deadzone != dither_options.diffusion_deadzone ||
            (solved->method == SIXEL_DIFFUSE_FS &&
             (solved->perturb != dither_options.diffusion_perturb ||
              solved->perturb_seed != dither_options.diffusion_perturb_seed)) ||
            [solved->indexes device] !=
                sixel_gpu_metal_device(frame->gpu_device) ||
            memcmp(solved->palette, colors.entries, palette_bytes) != 0))
        solved = NULL;
    params.separate_indexes = solved != NULL;
    params.space = (uint32_t)space;
    flag_bytes = space ? 0 :
        ((frame->pixels - 1) / 32 + 1) * sizeof(*flags);
    rechecks = 0;
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    status = SIXEL_RUNTIME_ERROR;
    (void)pthread_mutex_lock(&g_retained_lock);
    @autoreleasepool {
        setup_start = trace_wait ? sixel_timer_monotonic() : 0.0;
        if (!sixel_metal_retained_prepare_device(
                sixel_gpu_metal_device(frame->gpu_device)) ||
                (!weighted && !sixel_metal_retained_prepare_pipeline(
                    component, program, preindexed, space)))
            goto end;
        setup_end = trace_wait ? sixel_timer_monotonic() : 0.0;
        indexes = sixel_gpu_metal_buffer(frame->gpu_device,
            frame->gpu_indexes);
        skip = sixel_gpu_metal_buffer(frame->gpu_device, frame->gpu_skip);
        old = sixel_gpu_metal_buffer(frame->gpu_device, gpu_history.rgb);
        valid = sixel_gpu_metal_buffer(frame->gpu_device, gpu_history.valid);
        pixels = sixel_frame_get_metal_input(run->source,
            input.pixels_float32);
        native = pixels != nil && [pixels device] == [indexes device] &&
            [pixels length] >= bytes;
        if (!native)
            pixels = sixel_metal_retained_reserve(&g_retained_pixels, bytes);
        range = sixel_metal_retained_chroma_range(space, lookup);
        table = space && range <= 1.0f
            ? sixel_palette_metal_float32(dither->palette, colors.entries)
            : nil;
        native_palette = table != nil && [table device] == [indexes device] &&
            [table length] >= palette_bytes;
        if (!native_palette)
            table = sixel_metal_retained_reserve(&g_retained_palette,
                sixel_metal_retained_palette_bytes(range,
                    (int)params.colors));
        uncertain = sixel_metal_retained_reserve(&g_retained_uncertain,
            flag_bytes != 0 ? flag_bytes : sizeof(*flags));
        if (indexes == nil || skip == nil || pixels == nil || table == nil ||
                uncertain == nil ||
                (params.enabled && (old == nil || valid == nil))) goto end;

        if (!native) memcpy([pixels contents], input.pixels_float32, bytes);
        if (!native_palette)
            sixel_metal_retained_copy_palette([table contents],
                colors.entries, range, (int)params.colors);
        memset([uncertain contents], 0, space ? sizeof(*flags) : flag_bytes);
        command = [g_retained_queue commandBuffer];
        pipeline = g_retained_delta_pipeline;
        workspace = nil;
        queries = nil;
        failure = nil;
        build = 0;
        if (solved != NULL) {
            queries = solved->queries;
        } else if (diffuse) {
            /* Error diffusion compares its corrected sample, including
             * compare=target in this gamma RGB route. */
            if (params.enabled && !weighted) {
                queries = sixel_metal_retained_reserve(
                    &g_retained_diffusion_query, bytes);
                if (queries == nil) goto end;
            }
            failure = sixel_metal_retained_reserve(
                &g_retained_diffusion_status, sizeof(uint32_t));
            if (failure == nil) goto end;
            *(uint32_t *)[failure contents] = 0;
            /* End the phase encoder before the gate reads final indexes.
             * Both passes publish through the same command completion. */
            if (dither->method_for_diffuse == SIXEL_DIFFUSE_FS && !weighted) {
                fs_options.scan = dither->method_for_scan;
                fs_options.clamp = sixel_metal_retained_clamp(
                    dither_options.clamp_policy, space);
                /* Packed carries and precomputed sender phases also apply
                 * when lookup builds its table from the current palette. */
                fs_options.cell = lookup_program.tile_edge == 0;
                fs_options.color_limit = params.colors;
                fs_options.lookup = lookup_program.logical_name != NULL
                    ? &lookup_program : NULL;
                fs_options.threshold = dither_options.clamp_threshold;
                fs_options.deadzone = dither_options.diffusion_deadzone;
                fs_options.perturb = dither_options.diffusion_perturb;
                fs_options.perturb_seed =
                    (uint32_t)dither_options.diffusion_perturb_seed;
                status = sixel_fs_metal_float32_record(command, pixels, table,
                    nil, 0, indexes, failure, 0, queries, params.width,
                    params.height, 0, &fs_options, &g_retained_fs_scratch);
            } else {
                if (workspace_fhedt) {
                    status = sixel_lookup_fhedt_metal_float32_record_workspace(
                        command, table, params.colors, failure,
                        &g_retained_fhedt_workspace, space);
                    if (status != SIXEL_OK) goto end;
                    lookup_program.build_entry = NULL;
                }
                diffusion = (sixel_metal_float32_diffusion_record_t){
                    command, pixels, table, indexes, failure, queries,
                    params.width, params.height, params.colors,
                    dither->method_for_scan, dither_options,
                    lookup_program.logical_name != NULL ? &lookup_program
                                                        : NULL,
                    workspace_fhedt ? g_retained_fhedt_workspace : nil
                };
                diffusion.options.clamp_policy =
                    sixel_metal_retained_clamp(dither_options.clamp_policy,
                        space);
                if (weighted) {
                    cost = (sixel_dither_cost_metal_float32_record_t){
                        .diffusion = diffusion,
                        .method = dither->method_for_diffuse,
                        .space = space,
                        .byte_weight = run->delta.byte_weight,
                        .diffuse_kept = run->delta.error_mode ==
                            SIXEL_6DELTA_ERROR_DIFFUSE,
                        .skip = skip, .history = old, .valid = valid,
                        .retained_source = gpu_rgbf32_retained_source,
                        .delta = &params, .delta_size = sizeof(params),
                        .wire = rgb, .levels = levels, .linear = linear,
                        .thresholds = thresholds,
                        .thresholds_size = params.tiled
                            ? sizeof(thresholds) : sizeof(uint32_t),
                        .activity = params.tiled >= 2
                            ? spatial.cells : &no_activity,
                        .activity_size = params.tiled >= 2
                            ? sizeof(spatial.cells) : sizeof(no_activity)
                    };
                    status = sixel_dither_cost_metal_float32_encode(&cost,
                        &g_retained_cost_scratch);
                } else switch (dither->method_for_diffuse) {
                case SIXEL_DIFFUSE_ATKINSON:
                    status = sixel_atkinson_metal_float32_record_retained(
                        &diffusion, &g_retained_atkinson_scratch);
                    break;
                case SIXEL_DIFFUSE_JAJUNI:
                    status = sixel_jajuni_metal_float32_record_retained(
                        &diffusion, &g_retained_jajuni_scratch);
                    break;
                case SIXEL_DIFFUSE_STUCKI:
                    status = sixel_stucki_metal_float32_record_retained(
                        &diffusion, &g_retained_stucki_scratch);
                    break;
                case SIXEL_DIFFUSE_BURKES:
                    status = sixel_burkes_metal_float32_record_retained(
                        &diffusion, &g_retained_burkes_scratch);
                    break;
                case SIXEL_DIFFUSE_SIERRA1:
                    status = sixel_sierra1_metal_float32_record_retained(
                        &diffusion, &g_retained_sierra1_scratch);
                    break;
                case SIXEL_DIFFUSE_SIERRA2:
                    status = sixel_sierra2_metal_float32_record_retained(
                        &diffusion, &g_retained_sierra2_scratch);
                    break;
                case SIXEL_DIFFUSE_SIERRA3:
                    status = sixel_sierra3_metal_float32_record_retained(
                        &diffusion, &g_retained_sierra3_scratch);
                    break;
                case SIXEL_DIFFUSE_LSO2:
                    status = sixel_lso2_metal_float32_record_retained(
                        &diffusion, &g_retained_lso2_scratch);
                    break;
                default:
                    status = SIXEL_BAD_ARGUMENT;
                    break;
                }
            }
            if (status != SIXEL_OK) {
                if (status == SIXEL_FALSE) status = SIXEL_FEATURE_ERROR;
                goto end;
            }
            status = SIXEL_RUNTIME_ERROR;
        }
        /* The weighted dither has compared the retained plane already. */
        if (weighted) goto recorded;
        if (program != NULL)
            pipeline = g_retained_lookup_delta_pipeline;
        if (program != NULL && !preindexed && program->tile_edge == 0) {
            if (program->build_threads >
                    g_retained_lookup_builder.maxTotalThreadsPerThreadgroup) {
                status = SIXEL_FEATURE_ERROR;
                goto end;
            }
            if ([g_retained_lookup_workspace length] <
                    program->workspace_size) {
                [g_retained_lookup_workspace release];
                g_retained_lookup_workspace = [g_retained_device
                    newBufferWithLength:program->workspace_size
                    options:MTLResourceStorageModePrivate];
                g_retained_lookup_count = 0;
            }
            workspace = g_retained_lookup_workspace;
            if (workspace == nil) goto end;
            build = g_retained_lookup_count != params.colors ||
                memcmp(g_retained_lookup_colors, colors.entries,
                    palette_bytes) != 0;
            if (build) {
                /* Publish the table only after successful execution. */
                g_retained_lookup_count = 0;
                counts[0] = params.pixels;
                counts[1] = params.colors;
                compute = [command computeCommandEncoder];
                if (compute == nil) goto end;
                [compute setBuffer:table offset:0 atIndex:0];
                [compute setBytes:counts length:sizeof(counts) atIndex:1];
                [compute setBuffer:workspace offset:0 atIndex:2];
                if (workspace_fhedt) {
                    [compute setBuffer:workspace offset:program->workspace_size
                        - SIXEL_PALETTE_MAX * sizeof(uint32_t) atIndex:3];
                    [compute setBuffer:uncertain offset:0 atIndex:9];
                    [compute setComputePipelineState:g_retained_fhedt_seeds];
                    [compute dispatchThreads:MTLSizeMake(params.colors, 1, 1)
                        threadsPerThreadgroup:MTLSizeMake(
                            g_retained_fhedt_seeds.threadExecutionWidth, 1, 1)];
                    [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
                }
                [compute setComputePipelineState:g_retained_lookup_builder];
                [compute dispatchThreadgroups:
                    MTLSizeMake(program->build_groups, 1, 1)
                    threadsPerThreadgroup:
                    MTLSizeMake(program->build_threads, 1, 1)];
                [compute endEncoding];
            }
        }
        if (component->exact != NULL) {
            noise = table;
            gradient = table;
            if (component->noise_size != 0) {
                noise = sixel_metal_retained_reserve(&g_retained_noise,
                    component->noise_size);
                if (noise == nil) goto end;
                memcpy([noise contents], component->noise,
                    component->noise_size);
            }
            if (component->gradient_size != 0) {
                gradient = sixel_metal_retained_reserve(&g_retained_gradient,
                    component->gradient_size);
                if (gradient == nil) goto end;
                memcpy([gradient contents], component->gradient,
                    component->gradient_size);
            }
        }
        lanes = pipeline.threadExecutionWidth;
        rows = 1;
        if (program != NULL && program->tile_edge != 0 &&
                !sixel_gpu_metal_blockcull_width(lanes)) {
            sixel_helper_set_additional_message(
                "gpu retain: unsupported Metal FP32 blockcull SIMD width.");
            status = SIXEL_NOT_IMPLEMENTED;
            goto end;
        }
        if (program != NULL && program->tile_edge != 0 && params.colors > 32) {
            lanes = 32u;
            if (lanes * 4u > pipeline.maxTotalThreadsPerThreadgroup) {
                sixel_helper_set_additional_message(
                    "gpu retain: Metal FP32 blockcull dispatch unavailable.");
                status = SIXEL_NOT_IMPLEMENTED;
                goto end;
            }
            tiles_x = (params.width - 1) / program->tile_edge + 1;
            tile_rows = 2u * lanes / program->tile_edge;
            rows = (params.height - 1) / tile_rows + 1;
            lanes *= 4u;
            groups = (tiles_x - 1) / 4u + 1;
        } else {
            if (diffuse &&
                    (dither->method_for_diffuse == SIXEL_DIFFUSE_FS ||
                     dither->method_for_diffuse == SIXEL_DIFFUSE_ATKINSON ||
                     dither->method_for_diffuse == SIXEL_DIFFUSE_JAJUNI ||
                     dither->method_for_diffuse == SIXEL_DIFFUSE_STUCKI ||
                     dither->method_for_diffuse == SIXEL_DIFFUSE_BURKES ||
                     dither->method_for_diffuse == SIXEL_DIFFUSE_SIERRA1 ||
                     dither->method_for_diffuse == SIXEL_DIFFUSE_SIERRA2 ||
                     dither->method_for_diffuse == SIXEL_DIFFUSE_SIERRA3) &&
                    lanes * 4u <= pipeline.maxTotalThreadsPerThreadgroup)
                lanes *= 4u;
            groups = (frame->pixels - 1) / lanes + 1;
        }
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        [compute setComputePipelineState:pipeline];
        [compute setBuffer:queries != nil ? queries : pixels
                      offset:0 atIndex:0];
        [compute setBuffer:table offset:0 atIndex:1];
        [compute setBuffer:indexes offset:0 atIndex:2];
        [compute setBytes:&params length:sizeof(params) atIndex:3];
        [compute setBuffer:skip offset:0 atIndex:4];
        [compute setBuffer:old != nil ? old : table offset:0 atIndex:5];
        [compute setBuffer:valid != nil ? valid : table offset:0 atIndex:6];
        [compute setBytes:rgb length:wire.count * 3 atIndex:7];
        [compute setBytes:levels length:sizeof(levels) atIndex:8];
        [compute setBytes:levels_low length:sizeof(levels_low) atIndex:17];
        if (space)
            [compute setBytes:linear length:sizeof(linear) atIndex:19];
        [compute setBuffer:uncertain offset:0 atIndex:9];
        [compute setBytes:thresholds
                   length:params.tiled ? sizeof(thresholds) : sizeof(uint32_t)
                  atIndex:10];
        if (workspace != nil)
            [compute setBuffer:workspace offset:0 atIndex:11];
        if (preindexed)
            [compute setBuffer:solved != NULL ? solved->indexes : indexes
                          offset:0 atIndex:18];
        [compute setBytes:params.tiled >= 2 ? spatial.cells : &no_activity
                   length:params.tiled >= 2
                       ? sizeof(spatial.cells) : sizeof(no_activity)
                  atIndex:12];
        if (component->exact != NULL) {
            [compute setBytes:component->parameters
                       length:component->parameters_size atIndex:13];
            [compute setBuffer:noise offset:0 atIndex:14];
            [compute setBuffer:gradient offset:0 atIndex:15];
            [compute setBytes:component->weights length:component->weights_size
                      atIndex:16];
        }
        [compute dispatchThreadgroups:MTLSizeMake(groups, rows, 1)
                 threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
        [compute endEncoding];
    recorded:
        if (space && component->retained_update != NULL) {
            status = sixel_retained_update_metal_encode(
                component->retained_update, frame, (__bridge void *)command,
                (__bridge void *)indexes, (__bridge void *)skip);
            if (status != SIXEL_OK && status != SIXEL_FALSE) goto end;
            fused = status == SIXEL_OK;
            status = SIXEL_RUNTIME_ERROR;
        }
        if (fused && component->body != NULL &&
                (g_retained_body != NULL ||
                 sixel_body_metal_resident_new(&g_retained_body) == SIXEL_OK)) {
            body_ready = sixel_body_metal_record_delta(g_retained_body,
                command, indexes, skip, uncertain, &wire, params.width,
                params.height, params.colors, component->body_limited,
                component->body_independent_bands) == SIXEL_OK;
        }
        submitted = trace_wait ? sixel_timer_monotonic() : 0.0;
        [command commit];
        sixel_thread_work_end();
        [command waitUntilCompleted];
        completed = trace_wait ? sixel_timer_monotonic() : 0.0;
        sixel_gpu_statistics_record_metal(command);
        sixel_thread_work_begin();
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_metal_retained_set_message("gpu FP32 delta failed",
                [command error]);
            goto end;
        }

        if (failure != nil && *(uint32_t *)[failure contents] != 0) {
            status = SIXEL_BAD_INPUT;
            sixel_helper_set_additional_message("Diffusion: nonfinite sample.");
            goto end;
        }
        if (space && *(uint32_t const *)[uncertain contents] != 0u) {
            status = SIXEL_FEATURE_ERROR;
            sixel_helper_set_additional_message(
                "Metal FP32 palette application: invalid palette or query.");
            goto end;
        }
        if (body_ready && sixel_body_metal_copy(g_retained_body,
                &component->body->bytes, &component->body->size) == SIXEL_OK)
            sixel_trace_topic_message("gpu_contract",
                "LSXGPU2|consumer=body|backend=metal|retain_fused=1|bytes=%d",
                component->body->size);
        if (build) {
            memcpy(g_retained_lookup_colors, colors.entries, palette_bytes);
            g_retained_lookup_count = params.colors;
        }
        /* Shared index/skip planes are already ready for retain. Repair
         * only flagged pixels and never copy the planes back to the CPU. */
        flags = space ? NULL : [uncertain contents];
        corrected = [queries contents];
        repair_ready = 0;
        for (i = 0; i < flag_bytes / sizeof(*flags); ++i) {
            for (word = flags[i]; word != 0; word &= word - 1) {
                total = i * 32 +
                    (unsigned int)sixel_bit_scan_forward64(word);
                y = (uint32_t)total / params.width;
                x = (uint32_t)total - y * params.width;
                query = input.pixels_float32 + total * 3;
                comparison = corrected != NULL ? corrected + total * 3
                                               : query;
                recheck_index = frame->skip[total] == 254;
                if (component->exact != NULL &&
                        (recheck_index || params.compare_query)) {
                    component->exact(component->context, query, x, y,
                        adjusted);
                    if (params.compare_query) comparison = adjusted;
                }
                index = frame->indexes[total];
                if (recheck_index) {
                    if (preindexed) {
                        status = SIXEL_LOGIC_ERROR;
                        goto end;
                    }
                    if (program != NULL && program->prepare_repair != NULL) {
                        if (!repair_ready) {
                            program->prepare_repair(colors.entries,
                                repair_order, (int)params.colors);
                            repair_ready = 1;
                        }
                        index = program->repair_index(component->exact != NULL
                            ? adjusted : query, colors.entries, repair_order,
                            (int)params.colors);
                    } else {
                        index = sixel_metal_retained_exact_index(
                            component->exact != NULL ? adjusted : query,
                            colors.entries, (int)params.colors);
                    }
                    if (index < 0) goto end;
                    frame->indexes[total] = (sixel_index_t)index;
                }
                offset = params.origin + y * params.stride + x;
                code = params.threshold;
                if (params.tiled >= 2 && history.valid[offset]) {
                    recheck_query[0] = comparison[0];
                    recheck_query[1] = comparison[1];
                    recheck_query[2] = comparison[2];
                    code = sixel_delta_mask_threshold_float32(&spatial,
                        (int)x, (int)y, params.threshold,
                        recheck_query, history.rgb + offset * 3);
                } else if (params.tiled == 1) {
                    cell = (y & 63u) * 64u + (x & 63u);
                    code = (thresholds[cell / 4] >> ((cell % 4) * 8)) & 255u;
                }
                threshold = code / 255.0;
                frame->skip[total] = !params.enabled || !history.valid[offset]
                    ? SIXEL_INDEXED_PAINT : sixel_metal_retained_exact_keep(
                        comparison, history.rgb + offset * 3, rgb + 3 * index,
                        levels, threshold);
                ++rechecks;
            }
        }
        sixel_trace_topic_message("gpu_contract",
            "LSXGPU2|consumer=palette-apply|"
            "kernel=sixel_gpu_palette_rgbf32_%s_delta|pixels=%"
            SIXEL_PRI_SIZE "|cpu_rechecks=%" SIXEL_PRI_SIZE "|lookup=%s"
            "|dither=%s|native=%d|ahead=%d|native_palette=%d%s%s"
            "|retain_fused=%d|mask=%u",
            diffuse ? component->label : preindexed ? "fhedt" :
                program != NULL ? "lookup" : "none",
            SIXEL_PRINTF_SIZE(frame->pixels), SIXEL_PRINTF_SIZE(rechecks),
            lookup_program.logical_name != NULL ? lookup_program.logical_name
                : preindexed && !diffuse ? "fhedt" : "none",
            component->label != NULL ? component->label : "none", native,
            solved != NULL, native_palette, space ? "|workspace=" : "",
            space ? sixel_color_geometry(space)->name : "",
            fused, params.tiled);
        if (trace_wait)
            sixel_trace_topic_message("gpu_wait",
                "fp32 retained wait_ms=%.3f execution_ms=%.3f repair_ms=%.3f"
                " pipeline_ms=%.3f build=%d native=%d ahead=%d"
                " submitted=%.6f completed=%.6f gpu_start=%.6f gpu_end=%.6f",
                (completed - submitted) * 1000.0,
                (command.GPUEndTime - command.GPUStartTime) * 1000.0,
                (sixel_timer_monotonic() - completed) * 1000.0,
                (setup_end - setup_start) * 1000.0, build, native,
                solved != NULL, submitted, completed,
                command.GPUStartTime, command.GPUEndTime);
        status = SIXEL_OK;
    end:
        if (fused)
            sixel_retained_update_metal_finish(component->retained_update,
                status == SIXEL_OK);
        (void)pthread_mutex_unlock(&g_retained_lock);
    }
    if (status == SIXEL_OK && run->cancel != NULL &&
            run->cancel(run->cancel_context)) status = SIXEL_INTERRUPTED;
    if (status == SIXEL_OK) status = sixel_indexed_frame_publish_gpu(frame);
    if (status == SIXEL_OK) status = sixel_indexed_frame_complete(frame);
    if (status != SIXEL_OK) sixel_indexed_frame_fail(frame);
    return status;
}

/* The dither supplies final indexes through its phase recorder. The retained
 * pass consumes them using the same thresholds as other FP32 delta routes. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_gpu_retained_metal_float32_run_diffusion(sixel_dither_t *dither,
    sixel_palette_apply_run_request_t const *run,
    sixel_gpu_retained_metal_float32_solution_t const *solved,
    sixel_retained_update_t *update, sixel_palette_resident_body_t *body,
    int limited, int independent_bands)
{
    static char const *const source[] = {
        "#include <metal_stdlib>\nusing namespace metal;\n", NULL
    };
    sixel_gpu_retained_metal_float32_query_t component = {0};

    component.source = source;
    component.solved_diffusion = solved;
    component.retained_update = update;
    component.body = body;
    component.body_limited = limited;
    component.body_independent_bands = independent_bands;
    switch (dither->method_for_diffuse) {
    case SIXEL_DIFFUSE_FS:
        component.label = "fs";
        break;
    case SIXEL_DIFFUSE_ATKINSON:
        component.label = "atkinson";
        break;
    case SIXEL_DIFFUSE_JAJUNI:
        component.label = "jajuni";
        break;
    case SIXEL_DIFFUSE_STUCKI:
        component.label = "stucki";
        break;
    case SIXEL_DIFFUSE_BURKES:
        component.label = "burkes";
        break;
    case SIXEL_DIFFUSE_SIERRA1:
        component.label = "sierra1";
        break;
    case SIXEL_DIFFUSE_SIERRA2:
        component.label = "sierra2";
        break;
    case SIXEL_DIFFUSE_SIERRA3:
        component.label = "sierra3";
        break;
    case SIXEL_DIFFUSE_LSO2:
        component.label = "lso2";
        break;
    default:
        return SIXEL_BAD_ARGUMENT;
    }

    return sixel_gpu_retained_metal_float32_run(dither, run, dither->lut_policy,
        &component);
}

#endif /* HAVE_METAL */
