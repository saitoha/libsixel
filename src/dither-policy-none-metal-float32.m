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

#include "compat_stub.h"
#include "gpu-retained-metal-float32.h"
#include "dither-policy-none-metal-float32.h"
#include "gpu-palette.h"
#include "threading.h"
#include "loader-common.h"

/* Serialize staging and readback within the FP32 Metal context. */
static pthread_mutex_t g_rgbf32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> g_rgbf32_device = nil;
static id<MTLCommandQueue> g_rgbf32_queue = nil;
static id<MTLComputePipelineState> g_rgbf32_pipeline = nil;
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
sixel_gpu_rgbf32_prepare_pipeline(void)
{
    NSMutableString *source;
    NSString *chunk;
    size_t i;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;

    if (g_rgbf32_pipeline != nil) return 1;
    source = [NSMutableString string];
    for (i = 0; gpu_rgbf32_source[i] != NULL; ++i) {
        chunk = [NSString stringWithUTF8String:gpu_rgbf32_source[i]];
        if (chunk == nil) return 0;
        [source appendString:chunk];
    }
    options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [g_rgbf32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    function = [library newFunctionWithName:@"sixel_gpu_palette_rgbf32_none"];
    if (function != nil) {
        g_rgbf32_pipeline = [g_rgbf32_device
            newComputePipelineStateWithFunction:function error:&error];
    }
    [function release];
    [library release];
    if (g_rgbf32_pipeline == nil) {
        sixel_gpu_rgbf32_set_message(
            "gpu palette apply: Metal FP32 pipeline unavailable", error);
        return 0;
    }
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
        if (!sixel_gpu_rgbf32_prepare_pipeline()) {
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

static sixel_gpu_retained_metal_float32_query_t const rgbf32_none_query = {
    .source = gpu_rgbf32_source
};

SIXEL_INTERNAL_API void
sixel_dither_none_metal_float32_prepare_delta_async(void)
{
    sixel_gpu_retained_metal_float32_prepare(&rgbf32_none_query);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_none_metal_float32_run(sixel_dither_t *dither,
    sixel_palette_apply_run_request_t const *run, int lookup,
    sixel_retained_update_t *retained_update)
{
    sixel_gpu_retained_metal_float32_query_t component;

    component = rgbf32_none_query;
    component.retained_update = retained_update;
    return sixel_gpu_retained_metal_float32_run(dither, run, lookup,
        &component);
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
