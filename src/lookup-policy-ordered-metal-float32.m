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
#include "lookup-policy-ordered-metal-float32.h"
#include "gpu-palette.h"
#include "loader-common.h"

/* Serialize staging and readback within the FP32 Metal context. */
static pthread_mutex_t g_ordered_fp32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> g_ordered_fp32_device = nil;
static id<MTLCommandQueue> g_ordered_fp32_queue = nil;
enum {
    ordered_fp32_workspace_size =
        256 * 256 * (sizeof(uint32_t) + 3 * sizeof(float)) + 32768
};
static id<MTLComputePipelineState> g_ordered_fp32_pipeline[2];
static id<MTLBuffer> g_ordered_fp32_workspace;
static float g_ordered_fp32_key[SIXEL_PALETTE_MAX * 3];
static int g_ordered_fp32_colors;
static id<MTLBuffer> g_ordered_fp32_pixels = nil;
static id<MTLBuffer> g_ordered_fp32_palette = nil;
static id<MTLBuffer> g_ordered_fp32_indexes = nil;
static char const *const ordered_fp32_source[] = {
#include <generated-metal/lookup-policy-ordered-metal-float32-shader.inc.h>
    NULL
};

static void
ordered_fp32_set_message(char const *prefix, NSError *error)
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
ordered_fp32_prepare_device(void)
{
    if (g_ordered_fp32_queue != nil) {
        return 1;
    }
    g_ordered_fp32_device = MTLCreateSystemDefaultDevice();
    if (g_ordered_fp32_device == nil) {
        return 0;
    }
    g_ordered_fp32_queue = [g_ordered_fp32_device newCommandQueue];
    if (g_ordered_fp32_queue == nil) {
        [g_ordered_fp32_device release];
        g_ordered_fp32_device = nil;
        return 0;
    }
    return 1;
}

static id<MTLBuffer>
ordered_fp32_reserve(id<MTLBuffer> *buffer, NSUInteger size)
{
    id<MTLBuffer> replacement;

    if ([*buffer length] >= size) {
        return *buffer;
    }
    replacement = [g_ordered_fp32_device newBufferWithLength:size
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
ordered_fp32_exact_index(float const *pixel, float const *palette,
    int ncolors)
{
    double minimum, distance, difference;
    int i, channel, index;

    index = 0;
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
ordered_fp32_prepare_pipeline(void)
{
    NSMutableString *source;
    NSString *chunk;
    size_t i;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;

    static NSString *const entries[] = {
        @"ordered_fp32_build",
        @"sixel_gpu_palette_rgbf32_ordered"
    };
    NSUInteger pass;

    if (g_ordered_fp32_pipeline[1] != nil) {
        return 1;
    }
    source = [NSMutableString string];
    for (i = 0; ordered_fp32_source[i] != NULL; ++i) {
        chunk = [NSString stringWithUTF8String:ordered_fp32_source[i]];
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
    library = [g_ordered_fp32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    for (pass = 0; pass < 2; ++pass) {
        function = [library newFunctionWithName:entries[pass]];
        if (function == nil) break;
        g_ordered_fp32_pipeline[pass] = [g_ordered_fp32_device
            newComputePipelineStateWithFunction:function error:&error];
        [function release];
        if (g_ordered_fp32_pipeline[pass] == nil) break;
    }
    [library release];
    if (pass != 2 ||
            [g_ordered_fp32_pipeline[0] maxTotalThreadsPerThreadgroup] < 256) {
        for (pass = 0; pass < 2; ++pass) {
            [g_ordered_fp32_pipeline[pass] release];
            g_ordered_fp32_pipeline[pass] = nil;
        }
        ordered_fp32_set_message(
            "gpu palette apply: Metal FP32 ordered pipeline unavailable",
            error);
        return 0;
    }
    return 1;
}

static SIXELSTATUS
ordered_fp32_apply(sixel_gpu_lookup_rgbf32_interface_t *self,
    float const *samples, size_t count, float const *colors, int ncolors,
    sixel_index_t *dest)
{
    SIXELSTATUS status;
    id<MTLBuffer> pixels, palette, result;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger group, groups, pass;
    int rebuild;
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
    for (i = 0; i < (size_t)ncolors * 3U; ++i) {
        if (!isfinite(colors[i])) return SIXEL_BAD_INPUT;
    }
    status = SIXEL_RUNTIME_ERROR;
    pixel_bytes = count * 3U * sizeof(float);
    counts[0] = (uint32_t)count;
    counts[1] = (uint32_t)ncolors;
    rechecks = 0;
    (void)pthread_mutex_lock(&g_ordered_fp32_lock);
    @autoreleasepool {
        if (!ordered_fp32_prepare_device()) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal is unavailable.");
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }
        if (pixel_bytes > [g_ordered_fp32_device maxBufferLength]) {
            sixel_helper_set_additional_message(
                "gpu palette apply: FP32 frame exceeds Metal buffer limits.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        if (!ordered_fp32_prepare_pipeline()) {
            goto end;
        }
        palette_bytes = (size_t)ncolors * 3U * sizeof(float);
        pixels = ordered_fp32_reserve(&g_ordered_fp32_pixels, pixel_bytes);
        palette = ordered_fp32_reserve(&g_ordered_fp32_palette, palette_bytes);
        result = ordered_fp32_reserve(&g_ordered_fp32_indexes,
            count * sizeof(*indexes));
        if (g_ordered_fp32_workspace == nil) {
            g_ordered_fp32_workspace =
                [g_ordered_fp32_device newBufferWithLength:
                    ordered_fp32_workspace_size
                    options:MTLResourceStorageModePrivate];
        }
        if (pixels == nil || palette == nil || result == nil ||
                g_ordered_fp32_workspace == nil) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 ordered allocation failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        rebuild = g_ordered_fp32_colors != ncolors ||
            memcmp(g_ordered_fp32_key, colors, palette_bytes) != 0;
        memcpy([pixels contents], samples, pixel_bytes);
        memcpy([palette contents], colors, palette_bytes);
        command = [g_ordered_fp32_queue commandBuffer];
        if (rebuild) {
            /* A failed or incomplete build cannot be reused by a later call. */
            g_ordered_fp32_colors = 0;
        }
        for (pass = rebuild ? 0U : 1U; pass < 2U; ++pass) {
            compute = [command computeCommandEncoder];
            if (compute == nil) {
                sixel_helper_set_additional_message(
                    "gpu palette apply: Metal FP32 ordered encoder failed.");
                goto end;
            }
            [compute setComputePipelineState:g_ordered_fp32_pipeline[pass]];
            [compute setBuffer:palette offset:0 atIndex:0];
            [compute setBytes:counts length:sizeof(counts) atIndex:1];
            [compute setBuffer:g_ordered_fp32_workspace offset:0 atIndex:2];
            [compute setBuffer:pixels offset:0 atIndex:5];
            [compute setBuffer:result offset:0 atIndex:6];
            if (pass == 0) {
                group = 256U;
                groups = (NSUInteger)ncolors + 128U;
            } else {
                group = [g_ordered_fp32_pipeline[pass] threadExecutionWidth];
                groups = (count - 1U) / group + 1U;
            }
            [compute dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                     threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
            [compute endEncoding];
        }
        [command commit];
        [command waitUntilCompleted];
        if ([command status] != MTLCommandBufferStatusCompleted) {
            ordered_fp32_set_message(
                "gpu palette apply: Metal FP32 command failed",
                [command error]);
            goto end;
        }

        if (rebuild) {
            memcpy(g_ordered_fp32_key, colors, palette_bytes);
            g_ordered_fp32_colors = ncolors;
        }

        /* Complete exact repairs before publishing any rows to the caller. */
        indexes = [result contents];
        for (i = 0; i < count; ++i) {
            if (indexes[i] < counts[1]) {
                continue;
            }
            index = ordered_fp32_exact_index(samples + 3U * i,
                colors, ncolors);
            indexes[i] = (uint16_t)index;
            ++rechecks;
        }
        for (i = 0; i < count; ++i) {
            dest[i] = (sixel_index_t)indexes[i];
        }
        if (sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr,
                "LSXGPU2|consumer=palette-apply|"
                "kernel=sixel_gpu_palette_rgbf32_ordered|pixels=%"
                SIXEL_PRI_SIZE "|cpu_rechecks=%" SIXEL_PRI_SIZE "|rebuild=%d\n",
                SIXEL_PRINTF_SIZE(count), SIXEL_PRINTF_SIZE(rechecks), rebuild);
        }
        status = SIXEL_OK;

    end:
        (void)pthread_mutex_unlock(&g_ordered_fp32_lock);
    }
    return status;
}

/* The single Metal FP32 interface borrows each call's buffers and keeps
 * a process-lifetime device context. Reference operations are no-ops. */
static void
sixel_gpu_lookup_rgbf32_ref(sixel_gpu_lookup_rgbf32_interface_t *self)
{
    (void)self;
}

static SIXELSTATUS
ordered_fp32_describe(sixel_gpu_lookup_rgbf32_interface_t const *self,
                     int ncolors, sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    (void)self;
    if (view == NULL || ncolors < 1 || ncolors > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    memset(view, 0, sizeof(*view));
    view->logical_name = "ordered";
    view->chunks = ordered_fp32_source;
    view->chunk_count = sizeof(ordered_fp32_source) /
        sizeof(*ordered_fp32_source) - 1U;
    view->workspace_size = ordered_fp32_workspace_size;
    view->build_entry = "ordered_fp32_build";
    view->build_groups = (unsigned int)ncolors + 128U;
    view->build_threads = 256U;
    view->tile_edge = 0;
    return SIXEL_OK;
}

static sixel_gpu_lookup_rgbf32_vtbl_t const sixel_gpu_lookup_rgbf32_vtbl = {
    sixel_gpu_lookup_rgbf32_ref,
    sixel_gpu_lookup_rgbf32_ref,
    ordered_fp32_apply,
    ordered_fp32_describe
};

static sixel_gpu_lookup_rgbf32_interface_t sixel_gpu_lookup_rgbf32_singleton = {
    &sixel_gpu_lookup_rgbf32_vtbl
};

SIXELSTATUS
sixel_lookup_policy_ordered_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = &sixel_gpu_lookup_rgbf32_singleton;
    return SIXEL_OK;
}

#endif /* HAVE_METAL */
