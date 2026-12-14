/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <dispatch/dispatch.h>

#include <float.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bit-scan.h"

#include "compat_stub.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "lookup-policy-blockcull-metal-float32.h"

enum {
    blockcull_fp32_groups_per_threadgroup = 4,
    blockcull_fp32_tile_edge = 8
};

typedef struct blockcull_fp32_params {
    uint32_t count;
    uint32_t colors;
    uint32_t input_tail;
    uint32_t width;
    uint32_t height;
    uint32_t tiles_x;
    uint32_t tiles;
} blockcull_fp32_params_t;

/* The lock covers command completion and readback of the reusable buffers. */
static pthread_mutex_t blockcull_fp32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> blockcull_fp32_device;
static id<MTLCommandQueue> blockcull_fp32_queue;
static id<MTLComputePipelineState> blockcull_fp32_pipeline;
/* Pipeline geometry cannot change for this device. Cache a refusal so
 * unsupported hardware does not recompile the same shader every frame. */
static char blockcull_fp32_geometry_error[192];
static id<MTLBuffer> blockcull_fp32_input;
static id<MTLBuffer> blockcull_fp32_output;
static id<MTLBuffer> blockcull_fp32_masks;
static char const *const blockcull_fp32_query_source[] = {
#include \
    <generated-metal/lookup-policy-blockcull-metal-float32-query-shader.inc.h>
    NULL
};
static char const *const blockcull_fp32_source[] = {
#include <generated-metal/lookup-policy-blockcull-metal-float32-shader.inc.h>
    NULL
};

static void
blockcull_fp32_report(char const *message, NSError *error)
{
    char formatted[512];
    char const *detail;

    detail = [[error localizedDescription] UTF8String];
    if (detail != NULL) {
        (void)snprintf(formatted, sizeof(formatted), "%s: %s", message,
                       detail);
        message = formatted;
    }
    sixel_helper_set_additional_message(message);
}

static SIXELSTATUS
blockcull_fp32_prepare(int report_error)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    size_t i;
    NSUInteger simd_width, max_threads;

    if (blockcull_fp32_pipeline != nil) {
        return SIXEL_OK;
    }
    if (blockcull_fp32_geometry_error[0] != '\0') {
        if (report_error) {
            blockcull_fp32_report(blockcull_fp32_geometry_error, nil);
        }
        return SIXEL_NOT_IMPLEMENTED;
    }
    if (blockcull_fp32_device == nil) {
        blockcull_fp32_device = MTLCreateSystemDefaultDevice();
    }
    if (blockcull_fp32_queue == nil) {
        blockcull_fp32_queue = [blockcull_fp32_device newCommandQueue];
    }
    if (blockcull_fp32_queue == nil) {
        if (report_error) {
            blockcull_fp32_report("gpu palette apply: Metal is unavailable",
                                  nil);
        }
        return SIXEL_FEATURE_ERROR;
    }

    source = [NSMutableString string];
    for (i = 0; blockcull_fp32_query_source[i] != NULL; ++i) {
        [source appendString:
            [NSString stringWithUTF8String:blockcull_fp32_query_source[i]]];
    }
    for (i = 0; blockcull_fp32_source[i] != NULL; ++i) {
        [source appendString:
            [NSString stringWithUTF8String:blockcull_fp32_source[i]]];
    }
    options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    /* Keep nonfinite checks and FP32 rounding valid on older SDKs too. */
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [blockcull_fp32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    function = [library
        newFunctionWithName:@"sixel_gpu_palette_rgbf32_blockcull"];
    if (function != nil) {
        blockcull_fp32_pipeline = [blockcull_fp32_device
            newComputePipelineStateWithFunction:function error:&error];
    }
    [function release];
    [library release];
    if (blockcull_fp32_pipeline == nil) {
        if (report_error) {
            blockcull_fp32_report(
                "gpu palette apply: could not build Metal FP32 blockcull",
                error);
        }
        return SIXEL_FEATURE_ERROR;
    }
    simd_width = [blockcull_fp32_pipeline threadExecutionWidth];
    max_threads = [blockcull_fp32_pipeline maxTotalThreadsPerThreadgroup];
    if (!sixel_gpu_metal_blockcull_width(simd_width) ||
            max_threads < 32u * blockcull_fp32_groups_per_threadgroup) {
        [blockcull_fp32_pipeline release];
        blockcull_fp32_pipeline = nil;
        (void)snprintf(blockcull_fp32_geometry_error,
                       sizeof(blockcull_fp32_geometry_error),
            "gpu palette apply: Metal FP32 blockcull needs four SIMD groups "
            "of 8, 16 or 32 lanes (device: %lu lanes, %lu max threads)",
            (unsigned long)simd_width, (unsigned long)max_threads);
        if (report_error) {
            blockcull_fp32_report(blockcull_fp32_geometry_error, nil);
        }
        return SIXEL_NOT_IMPLEMENTED;
    }
    return SIXEL_OK;
}

void
sixel_lookup_policy_blockcull_metal_float32_prepare_async(void)
{
    static dispatch_once_t submitted;

    /* Let device and pipeline setup overlap image decoding and quantization. */
    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    (void)pthread_mutex_lock(&blockcull_fp32_lock);
                    (void)blockcull_fp32_prepare(0);
                    (void)pthread_mutex_unlock(&blockcull_fp32_lock);
                }
            });
    });
}

static int
blockcull_fp32_reserve(id<MTLBuffer> *buffer, size_t bytes)
{
    id<MTLBuffer> replacement;

    if ([*buffer length] >= bytes) {
        return 1;
    }
    replacement = [blockcull_fp32_device newBufferWithLength:bytes
        options:MTLResourceStorageModeShared];
    if (replacement == nil) {
        return 0;
    }
    [*buffer release];
    *buffer = replacement;
    return 1;
}

/* RGBFLOAT32 has unit channel ranges. Resolve overlaps using the CPU
 * metric in double, with the first minimum winning an exact tie. */
static sixel_index_t
blockcull_fp32_exact(float const *pixel, float const *palette, int colors)
{
#pragma clang fp contract(off)
    double best, distance, difference;
    int c, channel;
    sixel_index_t index;

    index = 0;
    best = DBL_MAX;
    for (c = 0; c < colors; ++c) {
        distance = 0.0;
        for (channel = 0; channel < 3; ++channel) {
            difference = (double)pixel[channel] - palette[3 * c + channel];
            distance += difference * difference;
        }
        if (distance < best) {
            best = distance;
            index = (sixel_index_t)c;
        }
    }
    return index;
}

static SIXELSTATUS
blockcull_fp32_map(sixel_gpu_blockcull_rgbf32_interface_t *self,
    float const *pixels, int width, int height, float const *palette,
    int colors, sixel_index_t *dest)
{
    SIXELSTATUS status;
    blockcull_fp32_params_t params;
    size_t count, bytes, borrowed, upload, masks_count, groups;
    size_t tile, lane, i, x, y, rechecks;
    NSUInteger simd_width, group_width, tile_rows;
    int cull;
    uint32_t const *masks;
    uint32_t mask;
    sixel_index_t *indexes;
    id<MTLBuffer> prefix, input, tail;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;

    (void)self;
    if (pixels == NULL || palette == NULL || dest == NULL ||
            width < 1 || height < 1 ||
            (size_t)width > UINT32_MAX / (size_t)height ||
            (size_t)width > SIZE_MAX / (3u * sizeof(float)) / (size_t)height ||
            colors < 1 || colors > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }

    for (i = 0; i < (size_t)colors * 3u; ++i) {
        if (!isfinite(palette[i])) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 blockcull needs finite colors.");
            return SIXEL_BAD_INPUT;
        }
    }

    count = (size_t)width * (size_t)height;
    bytes = count * (3u * sizeof(float));
    params.count = (uint32_t)count;
    params.colors = (uint32_t)colors;
    params.input_tail = params.count;
    params.width = (uint32_t)width;
    params.height = (uint32_t)height;
    params.tiles_x = ((uint32_t)width - 1u) / blockcull_fp32_tile_edge + 1u;
    cull = colors > 32;
    status = SIXEL_RUNTIME_ERROR;
    prefix = nil;
    (void)pthread_mutex_lock(&blockcull_fp32_lock);
    @autoreleasepool {
        status = blockcull_fp32_prepare(1);
        if (status != SIXEL_OK) {
            goto end;
        }
        /* Each repair word describes 32 logical positions on every GPU. */
        simd_width = 32u;
        group_width = simd_width * blockcull_fp32_groups_per_threadgroup;
        tile_rows = 2u * simd_width / blockcull_fp32_tile_edge;
        params.tiles = (uint32_t)(params.tiles_x *
            (((size_t)height - 1u) / tile_rows + 1u));
        if (cull) {
            /* Two repair masks cover each logical tile. */
            masks_count = (size_t)params.tiles * 2u;
            groups = ((size_t)params.tiles - 1u) /
                blockcull_fp32_groups_per_threadgroup + 1u;
        } else {
            masks_count = (count - 1u) / simd_width + 1u;
            groups = (count - 1u) / group_width + 1u;
        }
        status = SIXEL_RUNTIME_ERROR;
        if (bytes > [blockcull_fp32_device maxBufferLength]) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        prefix = sixel_gpu_metal_borrow_pages(blockcull_fp32_device, pixels,
            bytes, 3u * sizeof(float), &borrowed);
        upload = bytes - borrowed;
        if ((upload != 0 &&
                !blockcull_fp32_reserve(&blockcull_fp32_input, upload)) ||
            !blockcull_fp32_reserve(&blockcull_fp32_output, count) ||
            !blockcull_fp32_reserve(&blockcull_fp32_masks,
                                   masks_count * sizeof(*masks))) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }

        input = prefix == nil ? blockcull_fp32_input : prefix;
        tail = input;
        if (upload != 0) {
            memcpy([blockcull_fp32_input contents],
                   (unsigned char const *)pixels + borrowed, upload);
            if (prefix != nil) {
                params.input_tail = (uint32_t)(borrowed / (3u * sizeof(float)));
                tail = blockcull_fp32_input;
            }
        }

        memset([blockcull_fp32_masks contents], 0,
               masks_count * sizeof(*masks));
        command = [blockcull_fp32_queue commandBuffer];
        compute = [command computeCommandEncoder];
        [compute setComputePipelineState:blockcull_fp32_pipeline];
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:tail offset:0 atIndex:1];
        [compute setBytes:palette length:(size_t)colors * 3u * sizeof(float)
                       atIndex:2];
        [compute setBuffer:blockcull_fp32_output offset:0 atIndex:3];
        [compute setBuffer:blockcull_fp32_masks offset:0 atIndex:4];
        [compute setBytes:&params length:sizeof(params) atIndex:5];
        [compute dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                    threadsPerThreadgroup:
                        MTLSizeMake(group_width, 1, 1)];
        [compute endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted) {
            blockcull_fp32_report("gpu palette apply: Metal FP32 blockcull",
                                  [command error]);
            goto end;
        }
        masks = [blockcull_fp32_masks contents];
        indexes = [blockcull_fp32_output contents];
        rechecks = 0;
        for (tile = 0; tile < masks_count; ++tile) {
            mask = masks[tile];
            while (mask != 0) {
                lane = sixel_bit_scan_forward64(mask);
                mask &= mask - 1u;
                if (cull) {
                    x = (tile / 2u % params.tiles_x) *
                        blockcull_fp32_tile_edge +
                        lane % blockcull_fp32_tile_edge;
                    y = (tile / 2u / params.tiles_x) * tile_rows +
                        ((tile % 2u) * simd_width + lane) /
                            blockcull_fp32_tile_edge;
                    i = y * (size_t)width + x;
                } else {
                    i = tile * simd_width + lane;
                }
                indexes[i] = blockcull_fp32_exact(pixels + 3u * i, palette,
                                                 colors);
                ++rechecks;
            }
        }
        memcpy(dest, indexes, count);
        if (sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr,
                "LSXGPU2|consumer=palette-apply|"
                "kernel=sixel_gpu_palette_rgbf32_blockcull|pixels=%"
                SIXEL_PRI_SIZE "|cpu_rechecks=%" SIXEL_PRI_SIZE "\n",
                SIXEL_PRINTF_SIZE(count), SIXEL_PRINTF_SIZE(rechecks));
        }
        status = SIXEL_OK;

    end:
        [prefix release];
        (void)pthread_mutex_unlock(&blockcull_fp32_lock);
    }
    return status;
}

static void
blockcull_fp32_ref(sixel_gpu_blockcull_rgbf32_interface_t *self)
{
    (void)self;
}

static SIXELSTATUS
blockcull_fp32_describe(sixel_gpu_blockcull_rgbf32_interface_t const *self,
    int colors, sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    SIXELSTATUS status;

    (void)self;
    if (view == NULL || colors < 1 || colors > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    /* Reject unsupported devices before publishing the shader fragment.
     * Fused consumers validate their own pipeline dispatch geometry. */
    (void)pthread_mutex_lock(&blockcull_fp32_lock);
    @autoreleasepool {
        status = blockcull_fp32_prepare(1);
    }
    (void)pthread_mutex_unlock(&blockcull_fp32_lock);
    if (status != SIXEL_OK) {
        return status;
    }
    memset(view, 0, sizeof(*view));
    view->logical_name = "blockcull";
    view->chunks = blockcull_fp32_query_source;
    view->chunk_count = sizeof(blockcull_fp32_query_source) /
        sizeof(*blockcull_fp32_query_source) - 1u;
    view->tile_edge = blockcull_fp32_tile_edge;
    return SIXEL_OK;
}

static sixel_gpu_blockcull_rgbf32_vtbl_t const blockcull_fp32_vtbl = {
    blockcull_fp32_ref,
    blockcull_fp32_ref,
    blockcull_fp32_map,
    blockcull_fp32_describe
};

static sixel_gpu_blockcull_rgbf32_interface_t blockcull_fp32_component = {
    &blockcull_fp32_vtbl
};

SIXELSTATUS
sixel_lookup_policy_blockcull_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = &blockcull_fp32_component;
    return SIXEL_OK;
}

#endif /* HAVE_METAL */
