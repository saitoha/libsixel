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
#include <stdio.h>
#include <string.h>

#include "compat_stub.h"
#include "dither-policy-fs-metal-float32.h"
#include "loader-common.h"

typedef struct sixel_fs_rgbf32_params {
    uint32_t width, height, colors, serpentine;
    float inner_low, inner_high;
} sixel_fs_rgbf32_params_t;

typedef struct sixel_fs_rgbf32_cursor {
    uint32_t next, reason, selected;
    float corrected[3];
} sixel_fs_rgbf32_cursor_t;

/* Cursor reasons are part of the shader's shared buffer layout. */
enum {
    SIXEL_FS_RGBF32_RECHECK = 1,
    SIXEL_FS_RGBF32_CPU_CARRY = 2,
    SIXEL_FS_RGBF32_NONFINITE = 3
};

static pthread_mutex_t g_fs_rgbf32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> g_fs_rgbf32_device;
static id<MTLCommandQueue> g_fs_rgbf32_queue;
static id<MTLComputePipelineState> g_fs_rgbf32_pipeline;
static char const *const fs_rgbf32_source[] = {
#include <generated-metal/dither-policy-fs-metal-float32-shader.inc.h>
    NULL
};

static int
sixel_fs_rgbf32_prepare(void)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLCommandQueue> queue;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    char const *detail;
    size_t i;
    int ready;

    (void)pthread_mutex_lock(&g_fs_rgbf32_lock);
    if (g_fs_rgbf32_pipeline == nil) {
        error = nil;
        if (g_fs_rgbf32_device == nil) {
            g_fs_rgbf32_device = MTLCreateSystemDefaultDevice();
        }
        queue = [g_fs_rgbf32_device newCommandQueue];
        source = [NSMutableString string];
        for (i = 0; fs_rgbf32_source[i] != NULL; ++i) {
            [source appendString:
                [NSString stringWithUTF8String:fs_rgbf32_source[i]]];
        }
        options = [[[MTLCompileOptions alloc] init] autorelease];
        /* Keep separate FP32 operations and retain nonfinite checks.
         * The legacy property also works on SDKs before mathMode. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        options.fastMathEnabled = NO;
#pragma clang diagnostic pop
        library = [g_fs_rgbf32_device newLibraryWithSource:source
            options:options error:&error];
        function = [library newFunctionWithName:@"sixel_gpu_palette_rgbf32_fs"];
        if (function != nil && queue != nil) {
            g_fs_rgbf32_pipeline = [g_fs_rgbf32_device
                newComputePipelineStateWithFunction:function error:&error];
        }
        if (g_fs_rgbf32_pipeline != nil) {
            g_fs_rgbf32_queue = queue;
        } else {
            [queue release];
            detail = [[error localizedDescription] UTF8String];
            sixel_helper_set_additional_message(detail != NULL ? detail :
                "gpu palette apply: Metal FP32 FS is unavailable.");
        }
        [function release];
        [library release];
    }
    ready = g_fs_rgbf32_pipeline != nil;
    (void)pthread_mutex_unlock(&g_fs_rgbf32_lock);
    return ready;
}

/* A pause leaves the pending sample available in shared storage. Apply the
 * full double-precision clamp and nearest-color comparison before allowing
 * this sample's error to reach any later pixels. */
static int
sixel_fs_rgbf32_resolve(sixel_gpu_fs_rgbf32_request_t const *r,
    float const *working, size_t pos, sixel_fs_rgbf32_cursor_t *cursor)
{
    float const *sample, *source;
    double delta[3], low, high, margin, ratio, diff, distance, best;
    int i, channel, policy;

    sample = working + pos * 3U;
    source = r->pixels + pos * 3U;
    policy = r->options->clamp_policy;
    margin = policy == SIXEL_DITHER_CLAMP_SOFT ||
        policy == SIXEL_DITHER_CLAMP_AUTO ? r->options->clamp_threshold - 1.0
                                         : 0.0;
    ratio = 1.0;
    for (channel = 0; channel < 3; ++channel) {
        if (!isfinite(sample[channel]) || !isfinite(source[channel])) {
            return 0;
        }
        cursor->corrected[channel] = sample[channel];
        if (policy == SIXEL_DITHER_CLAMP_NONE) {
            continue;
        }
        low = fmin(0.0, source[channel]) - margin;
        high = fmax(1.0, source[channel]) + margin;
        if (policy == SIXEL_DITHER_CLAMP_HARD) {
            cursor->corrected[channel] =
                (float)fmax(low, fmin(high, sample[channel]));
        } else {
            delta[channel] = (double)sample[channel] - source[channel];
            if (sample[channel] > high) {
                ratio = fmin(ratio, (high - source[channel]) / delta[channel]);
            } else if (sample[channel] < low) {
                ratio = fmin(ratio, (low - source[channel]) / delta[channel]);
            }
        }
    }
    if (ratio < 1.0) {
        for (channel = 0; channel < 3; ++channel) {
            cursor->corrected[channel] =
                (float)(source[channel] + ratio * delta[channel]);
        }
    }
    best = DBL_MAX;
    for (i = 0; i < r->ncolors; ++i) {
        distance = 0.0;
        for (channel = 0; channel < 3; ++channel) {
            diff = (double)cursor->corrected[channel] -
                (double)r->palette[i * 3 + channel];
            distance += diff * diff;
        }
        if (distance < best) {
            best = distance;
            cursor->selected = (uint32_t)i;
        }
    }
    return 1;
}

static void
sixel_fs_rgbf32_cpu_tap(float *working, size_t pos, float const *error,
                        float weight)
{
    float delta;
    int channel;

    for (channel = 0; channel < 3; ++channel) {
        delta = error[channel] * weight;
        working[pos * 3U + (size_t)channel] += delta;
    }
}

/* Preserve gradual underflow for this pixel using host FP32 arithmetic.
 * The shader detects the tiny operands before committing any of its taps. */
static int
sixel_fs_rgbf32_cpu_carry(sixel_gpu_fs_rgbf32_request_t const *r,
    sixel_fs_rgbf32_cursor_t const *cursor, float *working,
    size_t pos, size_t y, size_t column, int reverse)
{
    float error[3];
    size_t forward, backward, below, width;
    int channel;

    for (channel = 0; channel < 3; ++channel) {
        error[channel] = cursor->corrected[channel] -
            r->palette[cursor->selected * 3U + (unsigned int)channel];
        if (!isfinite(error[channel])) {
            return 0;
        }
    }
    width = (size_t)r->width;
    forward = reverse ? pos - 1U : pos + 1U;
    backward = reverse ? pos + 1U : pos - 1U;
    below = pos + width;
    if (column + 1U < width) {
        sixel_fs_rgbf32_cpu_tap(working, forward, error, 7.0f / 16.0f);
    }
    if (y + 1U < (size_t)r->height) {
        if (column > 0) {
            sixel_fs_rgbf32_cpu_tap(working, backward + width, error,
                                    3.0f / 16.0f);
        }
        sixel_fs_rgbf32_cpu_tap(working, below, error, 5.0f / 16.0f);
        if (column + 1U < width) {
            sixel_fs_rgbf32_cpu_tap(working, forward + width, error,
                                    1.0f / 16.0f);
        }
    }
    return 1;
}

static SIXELSTATUS
sixel_fs_rgbf32_run(sixel_gpu_fs_rgbf32_request_t const *r, sixel_index_t *dest,
                    sixel_fs_rgbf32_params_t const *params, size_t count)
{
    id<MTLBuffer> pixels, palette, result, progress;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    sixel_fs_rgbf32_cursor_t *cursor;
    unsigned char const *indexes;
    size_t i, pos, y, column, rechecks, cpu_carries;
    int reverse;
    SIXELSTATUS status;

    if (!sixel_fs_rgbf32_prepare()) {
        return SIXEL_FEATURE_ERROR;
    }
    pixels = [g_fs_rgbf32_device newBufferWithBytes:r->pixels
        length:count * 3U * sizeof(float) options:MTLResourceStorageModeShared];
    palette = [g_fs_rgbf32_device newBufferWithBytes:r->palette
        length:(size_t)r->ncolors * 3U * sizeof(float)
        options:MTLResourceStorageModeShared];
    result = [g_fs_rgbf32_device newBufferWithLength:count
        options:MTLResourceStorageModeShared];
    progress = [g_fs_rgbf32_device newBufferWithLength:sizeof(*cursor)
        options:MTLResourceStorageModeShared];
    status = SIXEL_BAD_ALLOCATION;
    if (pixels == nil || palette == nil || result == nil || progress == nil) {
        goto end;
    }
    cursor = [progress contents];
    memset(cursor, 0, sizeof(*cursor));
    rechecks = 0;
    cpu_carries = 0;
    while (cursor->next < count) {
        @autoreleasepool {
            command = [g_fs_rgbf32_queue commandBuffer];
            compute = [command computeCommandEncoder];
            status = SIXEL_FEATURE_ERROR;
            if (compute == nil) {
                sixel_helper_set_additional_message(
                        "Metal FP32 FS command encoder is unavailable.");
                goto end;
            }
            [compute setComputePipelineState:g_fs_rgbf32_pipeline];
            [compute setBuffer:pixels offset:0 atIndex:0];
            [compute setBuffer:palette offset:0 atIndex:1];
            [compute setBuffer:result offset:0 atIndex:2];
            [compute setBuffer:progress offset:0 atIndex:3];
            [compute setBytes:params length:sizeof(*params) atIndex:4];
            [compute dispatchThreadgroups:MTLSizeMake(1, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
            [compute endEncoding];
            [command commit];
            [command waitUntilCompleted];
            if ([command status] != MTLCommandBufferStatusCompleted) {
                sixel_helper_set_additional_message(
                    "gpu palette apply: Metal FP32 FS command failed.");
                goto end;
            }
        }
        if (cursor->reason == SIXEL_FS_RGBF32_NONFINITE) {
            status = SIXEL_BAD_INPUT;
            sixel_helper_set_additional_message("Diffusion: nonfinite error.");
            goto end;
        }
        if (cursor->reason != 0) {
            y = cursor->next / params->width;
            column = cursor->next % params->width;
            reverse = params->serpentine && (y & 1U);
            pos = reverse ? (y + 1U) * params->width - 1U - column
                          : cursor->next;
            if (cursor->reason == SIXEL_FS_RGBF32_CPU_CARRY) {
                if (!sixel_fs_rgbf32_cpu_carry(r, cursor, [pixels contents],
                                              pos, y, column, reverse)) {
                    status = SIXEL_BAD_INPUT;
                    sixel_helper_set_additional_message(
                        "Diffusion: nonfinite error.");
                    goto end;
                }
                ((unsigned char *)[result contents])[pos] =
                    (unsigned char)cursor->selected;
                ++cursor->next;
                cursor->reason = 0;
                ++cpu_carries;
            } else if (cursor->reason == SIXEL_FS_RGBF32_RECHECK) {
                if (!sixel_fs_rgbf32_resolve(r, [pixels contents], pos,
                                             cursor)) {
                    status = SIXEL_BAD_INPUT;
                    sixel_helper_set_additional_message(
                        "Diffusion: nonfinite working sample.");
                    goto end;
                }
                ++rechecks;
            }
        }
    }
    /* Publish only after every pixel and its feedback have completed. */
    indexes = [result contents];
    for (i = 0; i < count; ++i) {
        dest[i] = (sixel_index_t)indexes[i];
    }
    if (sixel_trace_topic_is_enabled("gpu_contract")) {
        fprintf(stderr, "LSXGPU2|consumer=palette-apply|"
            "kernel=sixel_gpu_palette_rgbf32_fs|pixels=%" SIXEL_PRI_SIZE
            "|cpu_rechecks=%" SIXEL_PRI_SIZE "|cpu_carries=%"
            SIXEL_PRI_SIZE "|scan=%s\n", SIXEL_PRINTF_SIZE(count),
            SIXEL_PRINTF_SIZE(rechecks), SIXEL_PRINTF_SIZE(cpu_carries),
            params->serpentine ? "serpentine" : "raster");
    }
    status = SIXEL_OK;

end:
    [progress release];
    [result release];
    [palette release];
    [pixels release];
    return status;
}

static SIXELSTATUS
sixel_fs_rgbf32_apply(sixel_gpu_fs_dither_rgbf32_interface_t *self,
                    sixel_gpu_fs_rgbf32_request_t const *r, sixel_index_t *dest)
{
    sixel_fs_rgbf32_params_t params;
    size_t count, i;
    int clamp;
    double margin;

    (void)self;
    if (r == NULL || dest == NULL || r->pixels == NULL || r->palette == NULL ||
            r->options == NULL || r->width <= 0 || r->height <= 0 ||
            r->ncolors <= 0 || r->ncolors > SIXEL_PALETTE_MAX ||
            (r->scan != SIXEL_SCAN_RASTER &&
                r->scan != SIXEL_SCAN_SERPENTINE) ||
            (size_t)r->width > SIZE_MAX / (3U * sizeof(float)) /
                (size_t)r->height ||
            (uint32_t)r->width > UINT32_MAX / (uint32_t)r->height) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (r->options->diffusion_perturb > 0.0f) {
        sixel_helper_set_additional_message(
            "gpu palette apply: Metal FP32 FS needs fixed diffusion taps.");
        return SIXEL_FEATURE_ERROR;
    }
    clamp = r->options->clamp_policy;
    if (clamp < SIXEL_DITHER_CLAMP_AUTO || clamp > SIXEL_DITHER_CLAMP_NONE ||
            !isfinite(r->options->clamp_threshold) ||
            r->options->clamp_threshold < 1.0 ||
            r->options->clamp_threshold > 16.0) {
        return SIXEL_BAD_ARGUMENT;
    }
    for (i = 0; i < (size_t)r->ncolors * 3U; ++i) {
        if (!isfinite(r->palette[i])) {
            return SIXEL_BAD_INPUT;
        }
    }
    count = (size_t)r->width * (size_t)r->height;
    params.width = (uint32_t)r->width;
    params.height = (uint32_t)r->height;
    params.colors = (uint32_t)r->ncolors;
    params.serpentine = r->scan == SIXEL_SCAN_SERPENTINE;
    margin = clamp == SIXEL_DITHER_CLAMP_SOFT ||
        clamp == SIXEL_DITHER_CLAMP_AUTO ? r->options->clamp_threshold - 1.0
                                        : 0.0;
    /* Use the nominal bounds expanded by the margin, rounded inward so the
     * shader can skip the source-relative clamp only inside those bounds. */
    params.inner_low = clamp == SIXEL_DITHER_CLAMP_NONE ? -FLT_MAX
        : (float)-margin;
    if ((double)params.inner_low < -margin && clamp != SIXEL_DITHER_CLAMP_NONE)
        params.inner_low = nextafterf(params.inner_low, INFINITY);
    params.inner_high = clamp == SIXEL_DITHER_CLAMP_NONE ? FLT_MAX
        : (float)(1.0 + margin);
    if ((double)params.inner_high > 1.0 + margin &&
            clamp != SIXEL_DITHER_CLAMP_NONE)
        params.inner_high = nextafterf(params.inner_high, -INFINITY);
    @autoreleasepool {
        return sixel_fs_rgbf32_run(r, dest, &params, count);
    }
}

static void
sixel_fs_rgbf32_ref(sixel_gpu_fs_dither_rgbf32_interface_t *self)
{
    (void)self;
}

/* Only the device objects are retained across frames. */
static sixel_gpu_fs_dither_rgbf32_vtbl_t const sixel_fs_rgbf32_vtbl = {
    sixel_fs_rgbf32_ref,
    sixel_fs_rgbf32_ref,
    sixel_fs_rgbf32_apply
};

static sixel_gpu_fs_dither_rgbf32_interface_t sixel_fs_rgbf32_singleton = {
    &sixel_fs_rgbf32_vtbl
};

SIXELSTATUS
sixel_dither_policy_fs_metal_float32_new(sixel_allocator_t *allocator,
                                        void **result)
{
    if (allocator == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = &sixel_fs_rgbf32_singleton;
    return SIXEL_OK;
}

#endif /* HAVE_METAL */
