/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <float.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bit-scan.h"
#include "compat_stub.h"
#include "dither-policy-a-dither-metal-float32.h"
#include "dither-common-pipeline.h"
#include "gpu-runtime-metal.h"
#include "gpu-retained-metal-float32.h"
#include "dither-policy-private.h"
#include "loader-common.h"
#include "options.h"

/* One count word followed by the slots reserved in the shader. */
enum { sixel_a_rgbf32_recheck_limit = 1024 };

typedef struct sixel_a_rgbf32_params {
    uint32_t count, colors, width, height;
    float strength;
    uint32_t row_grid, sparse_rechecks;
} sixel_a_rgbf32_params_t;

/* Serialize staging and readback within the FP32 Metal context. */
static pthread_mutex_t g_a_rgbf32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> g_a_rgbf32_device = nil;
static id<MTLCommandQueue> g_a_rgbf32_queue = nil;
static id<MTLComputePipelineState> g_a_rgbf32_pipeline = nil;
static id<MTLComputePipelineState> g_a_rgbf32_lookup_pipeline;
static id<MTLComputePipelineState> g_a_rgbf32_lookup_builder;
static id<MTLComputePipelineState> g_a_rgbf32_tile_pipeline;
static char const *const *g_a_rgbf32_tile_chunks;
static id<MTLBuffer> g_a_rgbf32_workspace;
static uint32_t g_a_rgbf32_build_counts[2];
static size_t g_a_rgbf32_build_shape[3];
static float g_a_rgbf32_build_palette[SIXEL_PALETTE_MAX * 3];
static int g_a_rgbf32_workspace_valid;
static char const *const *g_a_rgbf32_lookup_chunks;
static char const *g_a_rgbf32_lookup_entry;
static id<MTLBuffer> g_a_rgbf32_pixels = nil;
static id<MTLBuffer> g_a_rgbf32_palette = nil;
static id<MTLBuffer> g_a_rgbf32_indexes = nil;
static id<MTLBuffer> g_a_rgbf32_recheck_state;
static char const *const a_rgbf32_source[] = {
#include <generated-metal/dither-policy-a-dither-metal-float32-shader.inc.h>
    NULL
};

static void
sixel_a_rgbf32_set_message(char const *prefix, NSError *error)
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
sixel_a_rgbf32_prepare_device(void)
{
    if (g_a_rgbf32_queue != nil) {
        return 1;
    }
    g_a_rgbf32_device = MTLCreateSystemDefaultDevice();
    if (g_a_rgbf32_device == nil) {
        return 0;
    }
    g_a_rgbf32_queue = [g_a_rgbf32_device newCommandQueue];
    if (g_a_rgbf32_queue == nil) {
        [g_a_rgbf32_device release];
        g_a_rgbf32_device = nil;
        return 0;
    }
    return 1;
}

static id<MTLBuffer>
sixel_a_rgbf32_reserve(id<MTLBuffer> *buffer, NSUInteger size)
{
    id<MTLBuffer> replacement;

    if ([*buffer length] >= size) {
        return *buffer;
    }
    replacement = [g_a_rgbf32_device newBufferWithLength:size
        options:MTLResourceStorageModeShared];
    if (replacement != nil) {
        [*buffer release];
        *buffer = replacement;
    }
    return replacement;
}

static void
sixel_a_rgbf32_exact_query(void const *context, float const *pixel,
    unsigned int x, unsigned int y, float *query)
{
    unsigned int phase;
    int channel;
    float noise, strength;

    strength = *(float const *)context;
    x &= 255u;
    y &= 255u;
    for (channel = 0; channel < 3; ++channel) {
        phase = (x + (unsigned int)channel * 67u + y * 236u) * 119u;
        noise = ((float)(phase & 255u) / 128.0f - 1.0f) * strength;
        query[channel] = pixel[channel] + noise * (32.0f / 255.0f);
    }
}

/* Recreate the CPU positional expression before resolving overlapping
 * distance bounds in double with the lookup component's tie order. */
static int
sixel_a_rgbf32_exact_index(float const *pixel, float const *palette,
    sixel_a_rgbf32_params_t const *params, size_t position,
    sixel_gpu_rgbf32_repair_index_t repair, int const *order)
{
    double minimum, distance, difference;
    float query[3];
    unsigned int i;
    int channel, index;

    sixel_a_rgbf32_exact_query(&params->strength, pixel,
        (unsigned int)(position % params->width),
        (unsigned int)(position / params->width), query);
    if (repair != NULL)
        return repair(query, palette, order, (int)params->colors);
    index = -1;
    minimum = DBL_MAX;
    for (i = 0; i < params->colors; ++i) {
#pragma clang fp contract(off)
        distance = 0.0;
        for (channel = 0; channel < 3; ++channel) {
            difference = (double)query[channel] -
                         (double)palette[3u * i + (unsigned int)channel];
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
sixel_a_rgbf32_prepare_pipeline(
    sixel_gpu_lookup_rgbf32_program_view_t const *program)
{
    NSMutableString *source;
    NSString *chunk;
    size_t i;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    id<MTLComputePipelineState> pipeline, builder;
    NSError *error;

    if (program == NULL && g_a_rgbf32_pipeline != nil) {
        return 1;
    }
    /* The lock keeps the cached pipelines stable through command completion. */
    if (program != NULL && program->tile_edge != 0 &&
            program->chunks == g_a_rgbf32_tile_chunks) {
        return 1;
    }
    if (program != NULL && program->chunks == g_a_rgbf32_lookup_chunks &&
            program->build_entry == g_a_rgbf32_lookup_entry) {
        return 1;
    }
    source = [NSMutableString string];
    if (program != NULL) {
        [source appendString:@"#define A_FP32_LOOKUP_PROGRAM 1\n"];
        for (i = 0; i < program->chunk_count; ++i) {
            if (program->chunks[i] == NULL) return 0;
            chunk = [NSString stringWithUTF8String:program->chunks[i]];
            if (chunk == nil) return 0;
            [source appendString:chunk];
        }
    }
    for (i = 0; a_rgbf32_source[i] != NULL; ++i) {
        chunk = [NSString stringWithUTF8String:a_rgbf32_source[i]];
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
    library = [g_a_rgbf32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    function = [library
        newFunctionWithName:@"sixel_gpu_palette_rgbf32_a_dither"];
    pipeline = function == nil ? nil : [g_a_rgbf32_device
        newComputePipelineStateWithFunction:function error:&error];
    [function release];
    builder = nil;
    if (pipeline != nil && program != NULL && program->build_entry != NULL) {
        function = [library newFunctionWithName:
            [NSString stringWithUTF8String:program->build_entry]];
        if (function != nil) {
            builder = [g_a_rgbf32_device
                newComputePipelineStateWithFunction:function error:&error];
        }
        [function release];
    }
    [library release];
    if (pipeline == nil || (program != NULL &&
            program->build_entry != NULL && builder == nil)) {
        [pipeline release];
        sixel_a_rgbf32_set_message(
            "gpu palette apply: Metal FP32 pipeline unavailable", error);
        return 0;
    }
    if (program == NULL) {
        g_a_rgbf32_pipeline = pipeline;
    } else if (program->tile_edge != 0) {
        [g_a_rgbf32_tile_pipeline release];
        g_a_rgbf32_tile_pipeline = pipeline;
        g_a_rgbf32_tile_chunks = program->chunks;
    } else {
        [g_a_rgbf32_lookup_pipeline release];
        [g_a_rgbf32_lookup_builder release];
        g_a_rgbf32_lookup_pipeline = pipeline;
        g_a_rgbf32_lookup_builder = builder;
        g_a_rgbf32_lookup_chunks = program->chunks;
        g_a_rgbf32_lookup_entry = program->build_entry;
        g_a_rgbf32_workspace_valid = 0;
    }
    return 1;
}

static SIXELSTATUS
sixel_a_rgbf32_apply_to(
    sixel_gpu_positional_dither_rgbf32_interface_t *self,
    float const *samples, int width, int height, float const *colors,
    int ncolors, float strength, int strength_override,
    sixel_gpu_lookup_rgbf32_program_view_t const *program, int scratch,
    void *metal_input, sixel_index_t *dest)
{
    SIXELSTATUS status;
    id<MTLBuffer> pixels, palette, result;
    id<MTLComputePipelineState> pipeline;
    id<MTLBuffer> workspace, state, borrowed, upload;
    id<MTLBuffer> direct_indexes, staged_indexes;
    uint32_t tail_start, index_tail_start;
    size_t borrowed_bytes, upload_bytes, direct_bytes, index_copy_bytes;
    uint32_t counts[2];
    size_t shape[3];
    uint64_t submitted;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger group, groups, group_rows, build_threads;
    sixel_a_rgbf32_params_t params;
    float shifts[256u * 3u], noise;
    unsigned int phase, channel;
    uint16_t *indexes;
    sixel_index_t *packed_indexes, *packed_tail, *entry;
    uint32_t const *flags;
    uint32_t *counter;
    sixel_gpu_rgbf32_repair_index_t repair;
    int repair_order[SIXEL_PALETTE_MAX];
    uint32_t mask;
    NSUInteger tile, tiles, words, tile_edge, tile_columns;
    NSUInteger simd_width, tile_rows;
    size_t slot;
    size_t i, rechecks, count, pixel_bytes, palette_bytes;
    int index, sparse_rechecks, rebuild, trace_wait, native_source;

    (void)self;
    if (samples == NULL || colors == NULL || dest == NULL ||
            width <= 0 || height <= 0 ||
            (size_t)width > SIZE_MAX / (3u * sizeof(float)) / (size_t)height ||
            (size_t)width > UINT32_MAX / (size_t)height ||
            ncolors < 1 || ncolors > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (program != NULL) {
        if (program->logical_name == NULL || program->chunks == NULL ||
                program->chunk_count == 0 ||
                (program->tile_edge == 0 &&
                 (program->build_entry == NULL ||
                  program->workspace_size == 0 || program->build_groups == 0 ||
                  program->build_threads == 0)) ||
                (program->tile_edge != 0 &&
                 (program->tile_edge != 8u || program->build_entry != NULL))) {
            return SIXEL_BAD_ARGUMENT;
        }
        for (i = 0; i < (size_t)ncolors * 3u; ++i) {
            if (!isfinite(colors[i])) return SIXEL_BAD_INPUT;
        }
    }
    if (!strength_override) {
        strength = sixel_dither_positional_auto_strength(
            SIXEL_DIFFUSE_A_DITHER, ncolors);
        (void)sixel_option_resolve_registered_float_binding(
            SIXEL_OPTION_SCHEMA_DIFFUSION, "a_dither",
            SIXEL_SUBOPTION_BINDING_ID_2(
                a_dither_strength, a_dither_strength_override), &strength);
    }
    if (!isfinite(strength)) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = SIXEL_RUNTIME_ERROR;
    count = (size_t)width * (size_t)height;
    pixel_bytes = count * 3u * sizeof(float);
    params.count = (uint32_t)count;
    params.colors = (uint32_t)ncolors;
    params.width = (uint32_t)width;
    params.height = (uint32_t)height;
    params.strength = strength;
    /* Preserve the two CPU multiply roundings before the shader adds the
     * offset. All three channels share the same 256-position phase. */
    for (phase = 0; phase < 256u; ++phase) {
        for (channel = 0; channel < 3u; ++channel) {
            noise = (float)((phase + 37u * channel) & 255u) / 128.0f - 1.0f;
            noise *= strength;
            shifts[3u * phase + channel] = noise * (32.0f / 255.0f);
        }
    }
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    rechecks = 0;
    borrowed = nil;
    borrowed_bytes = 0;
    direct_indexes = nil;
    direct_bytes = 0;
    native_source = 0;
    (void)pthread_mutex_lock(&g_a_rgbf32_lock);
    @autoreleasepool {
        if (!sixel_a_rgbf32_prepare_device()) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal is unavailable.");
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }
        if (pixel_bytes > [g_a_rgbf32_device maxBufferLength]) {
            sixel_helper_set_additional_message(
                "gpu palette apply: FP32 frame exceeds Metal buffer limits.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        if (!sixel_a_rgbf32_prepare_pipeline(program)) {
            goto end;
        }
        palette_bytes = (size_t)ncolors * 3u * sizeof(float);
        if (program != NULL) {
            borrowed = (id<MTLBuffer>)metal_input;
            if (borrowed != nil && [borrowed device] == g_a_rgbf32_device &&
                    [borrowed contents] == samples &&
                    [borrowed length] >= pixel_bytes) {
                [borrowed retain];
                borrowed_bytes = pixel_bytes;
                native_source = 1;
            } else {
                borrowed = sixel_gpu_metal_borrow_pages(g_a_rgbf32_device,
                    samples, pixel_bytes, 3u * sizeof(float), &borrowed_bytes);
            }
        }
        upload_bytes = pixel_bytes - borrowed_bytes;
        upload = upload_bytes == 0u ? nil :
            sixel_a_rgbf32_reserve(&g_a_rgbf32_pixels, upload_bytes);
        pixels = borrowed == nil ? upload : borrowed;
        tail_start = (uint32_t)(borrowed_bytes / (3u * sizeof(float)));
        if (borrowed == nil || upload == nil) tail_start = params.count;
        palette = sixel_a_rgbf32_reserve(&g_a_rgbf32_palette, palette_bytes);
        if (program != NULL && scratch) {
            direct_indexes = sixel_gpu_metal_borrow_pages(g_a_rgbf32_device,
                dest, count, sizeof(*dest), &direct_bytes);
        }
        index_copy_bytes = count - direct_bytes;
        staged_indexes = index_copy_bytes == 0u ? nil :
            sixel_a_rgbf32_reserve(&g_a_rgbf32_indexes,
                index_copy_bytes *
                (program == NULL ? sizeof(*indexes) : sizeof(*dest)));
        result = direct_indexes == nil ? staged_indexes : direct_indexes;
        index_tail_start = direct_indexes == nil ? params.count :
            (uint32_t)direct_bytes;
        if (pixels == nil || (upload_bytes != 0u && upload == nil) ||
                palette == nil || result == nil ||
                (index_copy_bytes != 0u && staged_indexes == nil)) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 buffer allocation failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        if (upload_bytes != 0u) {
            memcpy([upload contents],
                (unsigned char const *)samples + borrowed_bytes, upload_bytes);
        }
        memcpy([palette contents], colors, palette_bytes);
        command = [g_a_rgbf32_queue commandBuffer];
        pipeline = g_a_rgbf32_pipeline;
        workspace = nil;
        rebuild = 0;
        tile_edge = program == NULL ? 0 : program->tile_edge;
        /* Native cell mapping normally repairs only a handful of indexes.
         * The overflow path also checks valid register 255; resolving it
         * again is idempotent. Keep the bitmap for other 256-color plans. */
        sparse_rechecks = params.colors < 256u || tile_edge != 0 ||
            native_source;
        params.sparse_rechecks = (uint32_t)sparse_rechecks;
        if (tile_edge != 0) {
            pipeline = g_a_rgbf32_tile_pipeline;
        } else if (program != NULL) {
            /* Build and query the private table in one command buffer. */
            build_threads =
                [g_a_rgbf32_lookup_builder maxTotalThreadsPerThreadgroup];
            if (program->build_threads > build_threads ||
                    program->workspace_size >
                        [g_a_rgbf32_device maxBufferLength]) {
                goto end;
            }
            if ([g_a_rgbf32_workspace length] < program->workspace_size) {
                workspace = [g_a_rgbf32_device
                    newBufferWithLength:program->workspace_size
                    options:MTLResourceStorageModePrivate];
                if (workspace == nil) {
                    status = SIXEL_BAD_ALLOCATION;
                    goto end;
                }
                [g_a_rgbf32_workspace release];
                g_a_rgbf32_workspace = workspace;
                g_a_rgbf32_workspace_valid = 0;
            }
            workspace = g_a_rgbf32_workspace;
            counts[0] = params.count;
            counts[1] = params.colors;
            shape[0] = program->workspace_size;
            shape[1] = program->build_groups;
            shape[2] = program->build_threads;
            rebuild = !g_a_rgbf32_workspace_valid ||
                memcmp(g_a_rgbf32_build_shape, shape, sizeof(shape)) != 0 ||
                memcmp(g_a_rgbf32_build_counts, counts, sizeof(counts)) != 0 ||
                memcmp(g_a_rgbf32_build_palette, colors, palette_bytes) != 0;
            if (rebuild) {
                /* A failed dispatch cannot publish its table for reuse. */
                g_a_rgbf32_workspace_valid = 0;
                compute = [command computeCommandEncoder];
                if (compute == nil) goto end;
                [compute setComputePipelineState:g_a_rgbf32_lookup_builder];
                [compute setBuffer:palette offset:0 atIndex:0];
                [compute setBytes:counts length:sizeof(counts) atIndex:1];
                [compute setBuffer:workspace offset:0 atIndex:2];
                [compute dispatchThreadgroups:
                    MTLSizeMake(program->build_groups, 1, 1)
                    threadsPerThreadgroup:
                    MTLSizeMake(program->build_threads, 1, 1)];
                [compute endEncoding];
            }
            pipeline = g_a_rgbf32_lookup_pipeline;
        }
        simd_width = [pipeline threadExecutionWidth];
        if (tile_edge != 0 && params.colors > 32u) simd_width = 32u;
        group = simd_width;
        state = nil;
        tiles = 0u;
        if (program != NULL) {
            if (tile_edge != 0 &&
                    (!sixel_gpu_metal_blockcull_width(simd_width) ||
                     [pipeline maxTotalThreadsPerThreadgroup] < group * 4u)) {
                status = SIXEL_FEATURE_ERROR;
                goto end;
            }
            if (tile_edge != 0 && params.colors > 32u &&
                    group * 8u <= [pipeline maxTotalThreadsPerThreadgroup]) {
                group *= 8u;
            } else if (group * 4u <= [pipeline maxTotalThreadsPerThreadgroup]) {
                group *= 4u;
            }
            tiles = (count - 1u) / 32u + 1u;
            words = sparse_rechecks
                ? sixel_a_rgbf32_recheck_limit + 1u : tiles;
            state = sixel_a_rgbf32_reserve(&g_a_rgbf32_recheck_state,
                words * sizeof(*flags));
            if (state == nil) {
                status = SIXEL_BAD_ALLOCATION;
                goto end;
            }
            counter = [state contents];
            if (sparse_rechecks) {
                *counter = 0;
            } else {
                memset(counter, 0, words * sizeof(*flags));
            }
        }
        params.row_grid = tile_edge == 0 && params.width >= 64u &&
            params.height <= 16384u;
        if (params.row_grid != 0u) {
            /* One grid row per source row avoids division in each query. */
            groups = (params.width - 1u) / group + 1u;
            group_rows = params.height;
        } else if (tile_edge == 0 || params.colors <= 32u) {
            groups = (count - 1u) / group + 1u;
            group_rows = 1u;
        } else {
            /* Submit rows of adjacent tiles so the shader needs no
             * division to find a tile's origin. */
            tile_columns = (params.width - 1u) / tile_edge + 1u;
            groups = (tile_columns - 1u) / (group / simd_width) + 1u;
            tile_rows = 2u * simd_width / tile_edge;
            group_rows = (params.height - 1u) / tile_rows + 1u;
        }
        compute = [command computeCommandEncoder];
        if (compute == nil) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 command encoder failed.");
            goto end;
        }
        [compute setComputePipelineState:pipeline];
        [compute setBuffer:pixels offset:0 atIndex:0];
        [compute setBuffer:palette offset:0 atIndex:1];
        [compute setBuffer:result offset:0 atIndex:2];
        [compute setBytes:&params length:sizeof(params) atIndex:3];
        [compute setBytes:shifts length:sizeof(shifts) atIndex:4];
        if (workspace != nil)
            [compute setBuffer:workspace offset:0 atIndex:7];
        if (program != NULL) {
            [compute setBuffer:state offset:0 atIndex:8];
            [compute setBuffer:upload == nil ? pixels : upload
                        offset:0 atIndex:9];
            [compute setBytes:&tail_start length:sizeof(tail_start) atIndex:10];
            [compute setBuffer:staged_indexes == nil ? result : staged_indexes
                        offset:0 atIndex:11];
            [compute setBytes:&index_tail_start
                length:sizeof(index_tail_start) atIndex:12];
        }
        [compute dispatchThreadgroups:MTLSizeMake(groups, group_rows, 1)
                 threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
        [compute endEncoding];
        submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0u;
        [command commit];
        [command waitUntilCompleted];
        if (trace_wait) {
            sixel_gpu_metal_trace_wait(command,
                program == NULL ? "a_dither" : program->logical_name,
                submitted, sixel_gpu_metal_host_tick());
        }
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_a_rgbf32_set_message(
                "gpu palette apply: Metal FP32 command failed",
                [command error]);
            goto end;
        }

        if (rebuild) {
            memcpy(g_a_rgbf32_build_counts, counts, sizeof(counts));
            memcpy(g_a_rgbf32_build_shape, shape, sizeof(shape));
            memcpy(g_a_rgbf32_build_palette, colors, palette_bytes);
            g_a_rgbf32_workspace_valid = 1;
        }
        repair = program == NULL ? NULL : program->repair_index;
        if (repair != NULL)
            program->prepare_repair(colors, repair_order, (int)params.colors);
        /* Complete exact repairs before publishing any rows to the caller. */
        if (state != nil) {
            packed_indexes = [result contents];
            packed_tail = [staged_indexes contents];
            flags = [state contents];
            if (sparse_rechecks &&
                    flags[0] <= sixel_a_rgbf32_recheck_limit) {
                for (slot = 1u; slot <= flags[0]; ++slot) {
                    i = flags[slot];
                    entry = i < index_tail_start ? packed_indexes + i :
                        packed_tail + (i - index_tail_start);
                    index = sixel_a_rgbf32_exact_index(samples + 3u * i,
                        colors, &params, i, repair, repair_order);
                    if (index < 0) goto invalid;
                    *entry = (sixel_index_t)index;
                }
                rechecks = flags[0];
            } else if (sparse_rechecks) {
                /* An overflowing list leaves complete sentinel coverage
                 * in the output, including the prefix written in place. */
                for (i = 0; i < count; ++i) {
                    entry = i < index_tail_start ? packed_indexes + i :
                        packed_tail + (i - index_tail_start);
                    if (*entry != 255u) continue;
                    index = sixel_a_rgbf32_exact_index(samples + 3u * i,
                        colors, &params, i, repair, repair_order);
                    if (index < 0) goto invalid;
                    *entry = (sixel_index_t)index;
                    ++rechecks;
                }
            } else {
                for (tile = 0; tile < tiles; ++tile) {
                    mask = flags[tile];
                    while (mask != 0) {
                        i = tile * 32u + sixel_bit_scan_forward64(mask);
                        mask &= mask - 1u;
                        entry = i < index_tail_start ? packed_indexes + i :
                            packed_tail + (i - index_tail_start);
                        index = sixel_a_rgbf32_exact_index(samples + 3u * i,
                            colors, &params, i, repair, repair_order);
                        if (index < 0) goto invalid;
                        *entry = (sixel_index_t)index;
                        ++rechecks;
                    }
                }
            }
            if (index_copy_bytes != 0u)
                memcpy(dest + direct_bytes, packed_tail, index_copy_bytes);
        } else {
            indexes = [result contents];
            for (i = 0; i < count; ++i) {
                if (indexes[i] < params.colors) {
                    continue;
                }
                index = sixel_a_rgbf32_exact_index(samples + 3u * i,
                    colors, &params, i, repair, repair_order);
                if (index < 0) goto invalid;
                indexes[i] = (uint16_t)index;
                ++rechecks;
            }
            for (i = 0; i < count; ++i) {
                dest[i] = (sixel_index_t)indexes[i];
            }
        }
        if (sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr,
                "LSXGPU2|consumer=palette-apply|"
                "kernel=sixel_gpu_palette_rgbf32_a_dither|pixels=%"
                SIXEL_PRI_SIZE "|cpu_rechecks=%" SIXEL_PRI_SIZE
                "|lookup=%s|upload_bytes=%" SIXEL_PRI_SIZE
                "|index_copy_bytes=%" SIXEL_PRI_SIZE "|rebuild=%d\n",
                SIXEL_PRINTF_SIZE(count), SIXEL_PRINTF_SIZE(rechecks),
                program == NULL ? "none" : program->logical_name,
                SIXEL_PRINTF_SIZE(upload_bytes),
                SIXEL_PRINTF_SIZE(index_copy_bytes), rebuild);
        }
        status = SIXEL_OK;
        goto end;

    invalid:
        sixel_helper_set_additional_message(
            "gpu palette apply: FP32 query has no finite distance.");
    end:
        [direct_indexes release];
        [borrowed release];
        (void)pthread_mutex_unlock(&g_a_rgbf32_lock);
    }
    return status;
}

static SIXELSTATUS
sixel_a_rgbf32_apply_with_lookup(
    sixel_gpu_positional_dither_rgbf32_interface_t *self,
    float const *samples, int width, int height, float const *colors,
    int ncolors, float strength, int strength_override,
    sixel_gpu_lookup_rgbf32_program_view_t const *program, sixel_index_t *dest)
{
    return sixel_a_rgbf32_apply_to(self, samples, width, height, colors,
        ncolors, strength, strength_override, program, 0, NULL, dest);
}

static SIXELSTATUS
sixel_a_rgbf32_apply_in_scratch(
    sixel_gpu_positional_dither_rgbf32_interface_t *self,
    float const *samples, int width, int height, float const *colors,
    int ncolors, float strength, int strength_override,
    sixel_gpu_lookup_rgbf32_program_view_t const *program, sixel_index_t *dest)
{
    return sixel_a_rgbf32_apply_to(self, samples, width, height, colors,
        ncolors, strength, strength_override, program, 1, NULL, dest);
}

static SIXELSTATUS
sixel_a_rgbf32_apply_in_native_scratch(
    sixel_gpu_positional_dither_rgbf32_interface_t *self,
    float const *samples, int width, int height, float const *colors,
    int ncolors, float strength, int strength_override,
    sixel_gpu_lookup_rgbf32_program_view_t const *program, void *metal_input,
    sixel_index_t *dest)
{
    return sixel_a_rgbf32_apply_to(self, samples, width, height, colors,
        ncolors, strength, strength_override, program, 1, metal_input, dest);
}

static SIXELSTATUS
sixel_a_rgbf32_apply(sixel_gpu_positional_dither_rgbf32_interface_t *self,
    float const *samples, int width, int height, float const *colors,
    int ncolors, float strength, int strength_override, sixel_index_t *dest)
{
    return sixel_a_rgbf32_apply_with_lookup(self, samples, width, height,
        colors, ncolors, strength, strength_override, NULL, dest);
}

/* The Metal FP32 A-dither interface borrows each call's buffers and keeps
 * a process-lifetime device context. Reference operations are no-ops. */
static void
sixel_a_rgbf32_ref(sixel_gpu_positional_dither_rgbf32_interface_t *self)
{
    (void)self;
}

static void
sixel_a_rgbf32_prepare_lookup(
    sixel_gpu_positional_dither_rgbf32_interface_t *self,
    sixel_gpu_lookup_rgbf32_program_view_t const *program)
{
    (void)self;
    if (program == NULL || program->chunks == NULL ||
            (program->tile_edge == 0 && program->build_entry == NULL))
        return;
    (void)pthread_mutex_lock(&g_a_rgbf32_lock);
    @autoreleasepool {
        if (sixel_a_rgbf32_prepare_device())
            (void)sixel_a_rgbf32_prepare_pipeline(program);
    }
    (void)pthread_mutex_unlock(&g_a_rgbf32_lock);
}

static sixel_gpu_positional_dither_rgbf32_vtbl_t const sixel_a_rgbf32_vtbl = {
    sixel_a_rgbf32_ref,
    sixel_a_rgbf32_ref,
    sixel_a_rgbf32_apply,
    sixel_a_rgbf32_apply_with_lookup,
    sixel_a_rgbf32_prepare_lookup,
    sixel_a_rgbf32_apply_in_scratch,
    sixel_a_rgbf32_apply_in_native_scratch
};

static sixel_gpu_positional_dither_rgbf32_interface_t
    sixel_a_rgbf32_singleton = { &sixel_a_rgbf32_vtbl };

SIXELSTATUS
sixel_dither_policy_a_dither_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = &sixel_a_rgbf32_singleton;
    return SIXEL_OK;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_a_dither_metal_float32_run(sixel_dither_t *dither,
    sixel_palette_apply_run_request_t const *run, int lookup,
    sixel_retained_update_t *retained_update,
    sixel_palette_resident_body_t *body, int limited, int independent_bands)
{
    sixel_gpu_retained_metal_float32_query_t component;
    sixel_dither_policy_options_t options;
    sixel_a_rgbf32_params_t params;
    float unit;
    float shifts[3 * 256], value;
    unsigned int phase, channel;

    memset(&component, 0, sizeof(component));
    memset(&params, 0, sizeof(params));
    sixel_dither_policy_capture_options(dither, &options);
    params.strength = options.a_dither_strength;
    unit = 1.0f;
    component.source = a_rgbf32_source;
    component.retained_update = retained_update;
    component.body = body;
    component.body_limited = limited;
    component.body_independent_bands = independent_bands;
    component.label = "a_dither";
    component.exact = sixel_a_rgbf32_exact_query;
    component.context = &params.strength;
    component.parameters = &params;
    component.parameters_size = sizeof(params);
    component.weights = &unit;
    component.weights_size = sizeof(unit);
    for (phase = 0; phase < 256u; ++phase) {
        for (channel = 0; channel < 3u; ++channel) {
            value = (float)((phase + 37u * channel) & 255u) / 128.0f - 1.0f;
            value *= options.a_dither_strength;
            shifts[phase * 3 + channel] =
                dither->pixelformat == SIXEL_PIXELFORMAT_OKLABFLOAT32
                    ? value : value * (32.0f / 255.0f);
        }
    }
    component.noise = shifts;
    component.noise_size = sizeof(shifts);
    return sixel_gpu_retained_metal_float32_run(dither, run,
        lookup, &component);
}

#endif /* HAVE_METAL */
