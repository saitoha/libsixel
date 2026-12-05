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
#include "delta-residual.h"
#include "dither-policy-none-metal-float32.h"
#include "gpu-palette.h"
#include "gpu-program.h"
#include "gpu-runtime-metal.h"
#include "gpu-statistics.h"
#include "encode-result.h"
#include "frame.h"
#include "threading.h"
#include "timer.h"
#include "loader-common.h"

/* Serialize staging and readback within the FP32 Metal context. */
static pthread_mutex_t g_rgbf32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> g_rgbf32_device = nil;
static id<MTLCommandQueue> g_rgbf32_queue = nil;
static id<MTLComputePipelineState> g_rgbf32_pipeline = nil;
static id<MTLComputePipelineState> g_rgbf32_delta_pipeline = nil;
static id<MTLComputePipelineState> g_rgbf32_lookup_delta_pipeline;
static id<MTLComputePipelineState> g_rgbf32_lookup_builder;
static id<MTLBuffer> g_rgbf32_lookup_workspace;
static float g_rgbf32_lookup_colors[3 * SIXEL_PALETTE_MAX];
static uint32_t g_rgbf32_lookup_count;
static char const *const *g_rgbf32_lookup_chunks;
static id<MTLBuffer> g_rgbf32_uncertain = nil;
static id<MTLBuffer> g_rgbf32_pixels = nil;
static id<MTLBuffer> g_rgbf32_palette = nil;
static id<MTLBuffer> g_rgbf32_indexes = nil;
static char const *const gpu_rgbf32_source[] = {
#include <generated-metal/dither-policy-none-metal-float32-shader.inc.h>
    NULL
};

static void
sixel_gpu_rgbf32_set_message(char const *prefix, NSError *error)
{
    char const *detail;
    char message[512];

    detail = [[error localizedDescription] UTF8String];
    if (detail == NULL) {
        sixel_helper_set_additional_message(prefix);
        return;
    }
    (void)snprintf(message, sizeof(message), "%s: %s", prefix, detail);
    sixel_helper_set_additional_message(message);
}

static int
sixel_gpu_rgbf32_prepare_device(id<MTLDevice> native)
{
    if (g_rgbf32_queue != nil) {
        return 1;
    }
    g_rgbf32_device = native != nil
        ? [native retain] : MTLCreateSystemDefaultDevice();
    if (g_rgbf32_device == nil) {
        return 0;
    }
    g_rgbf32_queue = [g_rgbf32_device newCommandQueue];
    if (g_rgbf32_queue == nil) {
        [g_rgbf32_device release];
        g_rgbf32_device = nil;
        return 0;
    }
    return 1;
}

int
sixel_gpu_palette_metal_rgbf32_is_available(void)
{
    int available;

    (void)pthread_mutex_lock(&g_rgbf32_lock);
    @autoreleasepool {
        available = sixel_gpu_rgbf32_prepare_device(nil);
    }
    (void)pthread_mutex_unlock(&g_rgbf32_lock);
    return available;
}

static id<MTLBuffer>
sixel_gpu_rgbf32_reserve(id<MTLBuffer> *buffer, NSUInteger size)
{
    id<MTLBuffer> replacement;

    if ([*buffer length] >= size) {
        return *buffer;
    }
    replacement = [g_rgbf32_device newBufferWithLength:size
        options:MTLResourceStorageModeShared];
    if (replacement != nil) {
        [*buffer release];
        *buffer = replacement;
    }
    return replacement;
}

/* Resolve overlapping distance bounds in double, using the first register
 * on a tie. This is internal to the Metal dispatch and uses its RGB layout. */
static int
sixel_gpu_rgbf32_exact_index(float const *pixel, float const *palette,
    int ncolors)
{
    double minimum, distance, difference;
    int i, channel, index;

    index = -1;
    minimum = DBL_MAX;
    for (i = 0; i < ncolors; ++i) {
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
sixel_gpu_rgbf32_prepare_pipeline(int delta,
    sixel_gpu_lookup_rgbf32_program_view_t const *program)
{
    NSMutableString *source;
    NSString *chunk;
    size_t i;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    id<MTLComputePipelineState> *pipeline;

    pipeline = program != NULL ? &g_rgbf32_lookup_delta_pipeline :
        (delta ? &g_rgbf32_delta_pipeline : &g_rgbf32_pipeline);
    if (*pipeline != nil &&
            (program == NULL || program->chunks == g_rgbf32_lookup_chunks)) {
        return 1;
    }
    source = [NSMutableString string];
    if (program != NULL) {
        [source appendString:@"#define RGBF32_DELTA_LOOKUP 1\n"];
        for (i = 0; i < program->chunk_count; ++i) {
            chunk = [NSString stringWithUTF8String:program->chunks[i]];
            if (chunk == nil) return 0;
            [source appendString:chunk];
        }
    }
    for (i = 0; gpu_rgbf32_source[i] != NULL; ++i) {
        chunk = [NSString stringWithUTF8String:gpu_rgbf32_source[i]];
        if (chunk == nil) {
            sixel_helper_set_additional_message(
                "gpu palette apply: could not assemble Metal FP32 source.");
            return 0;
        }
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
    library = [g_rgbf32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    if (program != NULL) {
        [*pipeline release];
        *pipeline = nil;
        [g_rgbf32_lookup_builder release];
        g_rgbf32_lookup_builder = nil;
        g_rgbf32_lookup_count = 0;
        function = [library newFunctionWithName:
            [NSString stringWithUTF8String:program->build_entry]];
        if (function != nil) {
            g_rgbf32_lookup_builder = [g_rgbf32_device
                newComputePipelineStateWithFunction:function error:&error];
        }
        [function release];
    }
    function = [library newFunctionWithName:program != NULL
        ? @"sixel_gpu_palette_rgbf32_lookup_delta" : (delta
            ? @"sixel_gpu_palette_rgbf32_none_delta"
            : @"sixel_gpu_palette_rgbf32_none")];
    if (function != nil) {
        *pipeline = [g_rgbf32_device
            newComputePipelineStateWithFunction:function error:&error];
    }
    [function release];
    [library release];
    if (*pipeline == nil ||
            (program != NULL && g_rgbf32_lookup_builder == nil)) {
        [*pipeline release];
        *pipeline = nil;
        if (program != NULL) {
            [g_rgbf32_lookup_builder release];
            g_rgbf32_lookup_builder = nil;
        }
        sixel_gpu_rgbf32_set_message(
            "gpu palette apply: Metal FP32 pipeline unavailable", error);
        return 0;
    }
    if (program != NULL) g_rgbf32_lookup_chunks = program->chunks;
    return 1;
}

static SIXELSTATUS
sixel_gpu_palette_metal_apply_rgbf32(sixel_gpu_dither_rgbf32_interface_t *self,
    float const *samples, size_t count, float const *colors, int ncolors,
    sixel_index_t *dest)
{
    SIXELSTATUS status;
    id<MTLBuffer> pixels, palette, result;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger group, groups;
    uint32_t counts[2];
    uint16_t *indexes;
    size_t i, rechecks, pixel_bytes, palette_bytes;
    int index;

    (void)self;
    if (samples == NULL || colors == NULL || dest == NULL || count == 0U ||
            count > UINT32_MAX || count > SIZE_MAX / (3U * sizeof(float)) ||
            ncolors < 1 || ncolors > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = SIXEL_RUNTIME_ERROR;
    pixel_bytes = count * 3U * sizeof(float);
    counts[0] = (uint32_t)count;
    counts[1] = (uint32_t)ncolors;
    rechecks = 0;
    (void)pthread_mutex_lock(&g_rgbf32_lock);
    @autoreleasepool {
        if (!sixel_gpu_rgbf32_prepare_device(nil)) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal is unavailable.");
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }
        if (pixel_bytes > [g_rgbf32_device maxBufferLength]) {
            sixel_helper_set_additional_message(
                "gpu palette apply: FP32 frame exceeds Metal buffer limits.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        if (!sixel_gpu_rgbf32_prepare_pipeline(0, NULL)) {
            goto end;
        }
        palette_bytes = (size_t)ncolors * 3U * sizeof(float);
        pixels = sixel_gpu_rgbf32_reserve(&g_rgbf32_pixels, pixel_bytes);
        palette = sixel_gpu_rgbf32_reserve(&g_rgbf32_palette, palette_bytes);
        result = sixel_gpu_rgbf32_reserve(&g_rgbf32_indexes,
            count * sizeof(*indexes));
        if (pixels == nil || palette == nil || result == nil) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 buffer allocation failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        memcpy([pixels contents], samples, pixel_bytes);
        memcpy([palette contents], colors, palette_bytes);
        command = [g_rgbf32_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 command encoder failed.");
            goto end;
        }
        [compute setComputePipelineState:g_rgbf32_pipeline];
        [compute setBuffer:pixels offset:0 atIndex:0];
        [compute setBuffer:palette offset:0 atIndex:1];
        [compute setBuffer:result offset:0 atIndex:2];
        [compute setBytes:counts length:sizeof(counts) atIndex:3];
        group = [g_rgbf32_pipeline threadExecutionWidth];
        groups = (count - 1U) / group + 1U;
        [compute dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
        [compute endEncoding];
        [command commit];
        [command waitUntilCompleted];
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_gpu_rgbf32_set_message(
                "gpu palette apply: Metal FP32 command failed",
                [command error]);
            goto end;
        }

        /* Complete exact repairs before publishing any rows to the caller. */
        indexes = [result contents];
        for (i = 0; i < count; ++i) {
            if (indexes[i] < counts[1]) {
                continue;
            }
            index = sixel_gpu_rgbf32_exact_index(samples + 3U * i,
                colors, ncolors);
            if (index < 0) {
                sixel_helper_set_additional_message(
                    "gpu palette apply: FP32 query has no finite distance.");
                goto end;
            }
            indexes[i] = (uint16_t)index;
            ++rechecks;
        }
        for (i = 0; i < count; ++i) {
            dest[i] = (sixel_index_t)indexes[i];
        }
        if (sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr,
                "LSXGPU2|consumer=palette-apply|"
                "kernel=sixel_gpu_palette_rgbf32_none|pixels=%"
                SIXEL_PRI_SIZE "|cpu_rechecks=%" SIXEL_PRI_SIZE "\n",
                SIXEL_PRINTF_SIZE(count), SIXEL_PRINTF_SIZE(rechecks));
        }
        status = SIXEL_OK;

    end:
        (void)pthread_mutex_unlock(&g_rgbf32_lock);
    }
    return status;
}

/* Match the scalar RGB101 keep rule at overlapping FP32 error bounds.
 * The palette levels are rounded to float before the distance comparison. */
static unsigned char
sixel_gpu_rgbf32_exact_keep(float const *query, unsigned char const *history,
    unsigned char const *wire, float const *levels, double threshold)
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

typedef struct sixel_gpu_rgbf32_delta_params {
    uint32_t pixels, colors, width, stride, origin, enabled;
    uint32_t threshold, tiled, height;
} sixel_gpu_rgbf32_delta_params_t;

SIXEL_INTERNAL_API void
sixel_dither_none_metal_float32_prepare_delta_async(void)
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
                        (void)pthread_mutex_lock(&g_rgbf32_lock);
                        if (sixel_gpu_rgbf32_prepare_device(native))
                            (void)sixel_gpu_rgbf32_prepare_pipeline(1, NULL);
                        (void)pthread_mutex_unlock(&g_rgbf32_lock);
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
sixel_dither_none_metal_float32_delta_lookup(int lookup)
{
    return lookup == SIXEL_LUT_POLICY_NONE ||
        lookup == SIXEL_LUT_POLICY_ORDERED || lookup == SIXEL_LUT_POLICY_VPTREE;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_none_metal_float32_run(sixel_palette_t *palette,
    sixel_palette_apply_run_request_t const *run, int lookup)
{
    sixel_indexed_frame_t *frame;
    sixel_indexed_frame_description_t const *desc;
    sixel_frame_pixels_view_t input;
    sixel_palette_float32_entries_view_t colors;
    sixel_wire_palette_view_t wire;
    sixel_retained_gpu_read_view_t gpu_history;
    sixel_retained_read_view_t history;
    sixel_gpu_rgbf32_delta_params_t params;
    sixel_gpu_lookup_rgbf32_program_view_t lookup_program;
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    sixel_factory_t *factory;
    void *service;
    unsigned char rgb[SIXEL_PALETTE_MAX * 3];
    float levels[256];
    id<MTLBuffer> pixels, table, indexes, skip, old, valid, uncertain;
    id<MTLBuffer> workspace;
    id<MTLComputePipelineState> pipeline;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    uint32_t const *flags;
    uint32_t thresholds[1024], counts[2], no_activity;
    sixel_delta_mask_t spatial;
    double recheck_query[3];
    uint32_t word, code, cell;
    float const *query;
    size_t bytes, palette_bytes, flag_bytes, i, offset, total, rechecks;
    NSUInteger lanes;
    int index, native, build;
    double threshold;
    SIXELSTATUS status;

    frame = run->result;
    desc = &frame->description;
    if (run->cancel != NULL && run->cancel(run->cancel_context))
        return SIXEL_INTERRUPTED;
    status = sixel_frame_get_work_pixels(run->source, &input);
    if (status != SIXEL_OK) return status;
    status = palette->vtbl->get_entries_float32(palette, &colors);
    if (status != SIXEL_OK) return status;
    status = sixel_wire_palette_get_view(desc->palette, &wire);
    if (status != SIXEL_OK) return status;
    if (input.pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32 ||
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
    if (lookup != SIXEL_LUT_POLICY_NONE) {
        service = NULL;
        status = sixel_components_getservice("services/factory", &service);
        if (status != SIXEL_OK) return status;
        factory = service;
        memset(&lookup_program, 0, sizeof(lookup_program));
        status = sixel_gpu_palette_describe_rgbf32_lookup(factory,
            frame->allocator, lookup, (int)params.colors, &lookup_program);
        factory->vtbl->unref(factory);
        if (status != SIXEL_OK) return status;
        program = &lookup_program;
    }
    params.width = (uint32_t)desc->width;
    params.height = (uint32_t)desc->height;
    params.stride = (uint32_t)desc->plane_width;
    params.origin = (uint32_t)desc->origin_y * params.stride +
        (uint32_t)desc->origin_x;
    params.enabled = run->delta.enabled && run->baseline != NULL;
    params.threshold = run->delta.threshold;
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
            if ((word >> (cell % 32)) & 1U) {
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
        status = sixel_retained_read_get_gpu_view(run->baseline,
            frame->gpu_device, &gpu_history);
        if (status != SIXEL_OK) return status;
        status = sixel_retained_read_get_view(run->baseline, &history);
        if (status != SIXEL_OK) return status;
    }
    for (i = 0; i < wire.count; ++i)
        memcpy(rgb + 3 * i, wire.colors[i].emitted_rgb, 3);
    for (i = 0; i < 256; ++i) levels[i] = (float)(i / 255.0);
    bytes = frame->pixels * 3 * sizeof(float);
    palette_bytes = params.colors * 3 * sizeof(float);
    flag_bytes = ((frame->pixels - 1) / 32 + 1) * sizeof(*flags);
    rechecks = 0;
    status = SIXEL_RUNTIME_ERROR;
    (void)pthread_mutex_lock(&g_rgbf32_lock);
    @autoreleasepool {
        if (!sixel_gpu_rgbf32_prepare_device(
                sixel_gpu_metal_device(frame->gpu_device)) ||
                !sixel_gpu_rgbf32_prepare_pipeline(1, program)) goto end;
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
            pixels = sixel_gpu_rgbf32_reserve(&g_rgbf32_pixels, bytes);
        table = sixel_gpu_rgbf32_reserve(&g_rgbf32_palette, palette_bytes);
        uncertain = sixel_gpu_rgbf32_reserve(&g_rgbf32_uncertain, flag_bytes);
        if (indexes == nil || skip == nil || pixels == nil || table == nil ||
                uncertain == nil ||
                (params.enabled && (old == nil || valid == nil))) goto end;

        if (!native) memcpy([pixels contents], input.pixels_float32, bytes);
        memcpy([table contents], colors.entries, palette_bytes);
        memset([uncertain contents], 0, flag_bytes);
        command = [g_rgbf32_queue commandBuffer];
        pipeline = g_rgbf32_delta_pipeline;
        workspace = nil;
        build = 0;
        if (program != NULL) {
            pipeline = g_rgbf32_lookup_delta_pipeline;
            if (program->build_threads >
                    g_rgbf32_lookup_builder.maxTotalThreadsPerThreadgroup) {
                status = SIXEL_FEATURE_ERROR;
                goto end;
            }
            if ([g_rgbf32_lookup_workspace length] < program->workspace_size) {
                [g_rgbf32_lookup_workspace release];
                g_rgbf32_lookup_workspace = [g_rgbf32_device
                    newBufferWithLength:program->workspace_size
                    options:MTLResourceStorageModePrivate];
                g_rgbf32_lookup_count = 0;
            }
            workspace = g_rgbf32_lookup_workspace;
            if (workspace == nil) goto end;
            build = g_rgbf32_lookup_count != params.colors ||
                memcmp(g_rgbf32_lookup_colors, colors.entries,
                    palette_bytes) != 0;
            if (build) {
                /* Publish the table only after successful execution. */
                g_rgbf32_lookup_count = 0;
                counts[0] = params.pixels;
                counts[1] = params.colors;
                compute = [command computeCommandEncoder];
                if (compute == nil) goto end;
                [compute setComputePipelineState:g_rgbf32_lookup_builder];
                [compute setBuffer:table offset:0 atIndex:0];
                [compute setBytes:counts length:sizeof(counts) atIndex:1];
                [compute setBuffer:workspace offset:0 atIndex:2];
                [compute dispatchThreadgroups:
                    MTLSizeMake(program->build_groups, 1, 1)
                    threadsPerThreadgroup:
                    MTLSizeMake(program->build_threads, 1, 1)];
                [compute endEncoding];
            }
        }
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        [compute setComputePipelineState:pipeline];
        [compute setBuffer:pixels offset:0 atIndex:0];
        [compute setBuffer:table offset:0 atIndex:1];
        [compute setBuffer:indexes offset:0 atIndex:2];
        [compute setBytes:&params length:sizeof(params) atIndex:3];
        [compute setBuffer:skip offset:0 atIndex:4];
        [compute setBuffer:old != nil ? old : table offset:0 atIndex:5];
        [compute setBuffer:valid != nil ? valid : table offset:0 atIndex:6];
        [compute setBytes:rgb length:wire.count * 3 atIndex:7];
        [compute setBytes:levels length:sizeof(levels) atIndex:8];
        [compute setBuffer:uncertain offset:0 atIndex:9];
        [compute setBytes:thresholds
                   length:params.tiled ? sizeof(thresholds) : sizeof(uint32_t)
                  atIndex:10];
        if (workspace != nil)
            [compute setBuffer:workspace offset:0 atIndex:11];
        [compute setBytes:params.tiled >= 2 ? spatial.cells : &no_activity
                   length:params.tiled >= 2
                       ? sizeof(spatial.cells) : sizeof(no_activity)
                  atIndex:12];
        lanes = pipeline.threadExecutionWidth;
        [compute dispatchThreadgroups:MTLSizeMake(
                (frame->pixels - 1) / lanes + 1, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
        [compute endEncoding];
        [command commit];
        sixel_thread_work_end();
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        sixel_thread_work_begin();
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_gpu_rgbf32_set_message("gpu FP32 delta failed",
                [command error]);
            goto end;
        }

        if (build) {
            memcpy(g_rgbf32_lookup_colors, colors.entries, palette_bytes);
            g_rgbf32_lookup_count = params.colors;
        }
        /* Shared index/skip planes are already ready for retain. Repair
         * only flagged pixels and never copy the planes back to the CPU. */
        flags = [uncertain contents];
        for (i = 0; i < flag_bytes / sizeof(*flags); ++i) {
            for (word = flags[i]; word != 0; word &= word - 1) {
                total = i * 32 +
                    (unsigned int)sixel_bit_scan_forward64(word);
                query = input.pixels_float32 + total * 3;
                index = sixel_gpu_rgbf32_exact_index(query, colors.entries,
                    (int)params.colors);
                if (index < 0) goto end;
                frame->indexes[total] = (sixel_index_t)index;
                offset = params.origin + (total / params.width) *
                    params.stride + total % params.width;
                code = params.threshold;
                if (params.tiled >= 2 && history.valid[offset]) {
                    recheck_query[0] = query[0];
                    recheck_query[1] = query[1];
                    recheck_query[2] = query[2];
                    code = sixel_delta_mask_threshold_float32(&spatial,
                        (int)(total % params.width),
                        (int)(total / params.width), params.threshold,
                        recheck_query, history.rgb + offset * 3);
                } else if (params.tiled == 1) {
                    cell = ((total / params.width) & 63U) * 64U +
                        ((total % params.width) & 63U);
                    code = (thresholds[cell / 4] >> ((cell % 4) * 8)) & 255U;
                }
                threshold = code / 255.0;
                frame->skip[total] = !params.enabled || !history.valid[offset]
                    ? SIXEL_INDEXED_PAINT : sixel_gpu_rgbf32_exact_keep(
                        query, history.rgb + offset * 3, rgb + 3 * index,
                        levels, threshold);
                ++rechecks;
            }
        }
        sixel_trace_topic_message("gpu_contract",
            "LSXGPU2|consumer=palette-apply|"
            "kernel=sixel_gpu_palette_rgbf32_%s_delta|pixels=%"
            SIXEL_PRI_SIZE "|cpu_rechecks=%" SIXEL_PRI_SIZE "|lookup=%s",
            program != NULL ? "lookup" : "none",
            SIXEL_PRINTF_SIZE(frame->pixels), SIXEL_PRINTF_SIZE(rechecks),
            program != NULL ? program->logical_name : "none");
        status = SIXEL_OK;
    end:
        (void)pthread_mutex_unlock(&g_rgbf32_lock);
    }
    if (status == SIXEL_OK && run->cancel != NULL &&
            run->cancel(run->cancel_context)) status = SIXEL_INTERRUPTED;
    if (status == SIXEL_OK) status = sixel_indexed_frame_publish_gpu(frame);
    if (status == SIXEL_OK) status = sixel_indexed_frame_complete(frame);
    if (status != SIXEL_OK) sixel_indexed_frame_fail(frame);
    return status;
}

/* The single Metal FP32 interface borrows each call's buffers and keeps
 * a process-lifetime device context. Reference operations are no-ops. */
static void
sixel_gpu_dither_rgbf32_ref(sixel_gpu_dither_rgbf32_interface_t *self)
{
    (void)self;
}

static sixel_gpu_dither_rgbf32_vtbl_t const sixel_gpu_dither_rgbf32_vtbl = {
    sixel_gpu_dither_rgbf32_ref,
    sixel_gpu_dither_rgbf32_ref,
    sixel_gpu_palette_metal_apply_rgbf32
};

static sixel_gpu_dither_rgbf32_interface_t sixel_gpu_dither_rgbf32_singleton = {
    &sixel_gpu_dither_rgbf32_vtbl
};

SIXELSTATUS
sixel_dither_policy_none_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = &sixel_gpu_dither_rgbf32_singleton;
    return SIXEL_OK;
}

#endif /* HAVE_METAL */
