/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "compat_stub.h"
#include "dither-policy-atkinson-metal-float32.h"
#include "loader-common.h"
#include "bluenoise_64x64.h"

typedef struct sixel_atkinson_rgbf32_params {
    uint32_t width, height, colors, serpentine;
    uint32_t step, tiles_x, clamp_policy;
    float margin, deadzone_squared;
} sixel_atkinson_rgbf32_params_t;

static pthread_mutex_t g_atkinson_rgbf32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> g_atkinson_rgbf32_device;
static id<MTLCommandQueue> g_atkinson_rgbf32_queue;
static id<MTLComputePipelineState> g_atkinson_rgbf32_pipeline;
static id<MTLBuffer> g_atkinson_rgbf32_phase;
static id<MTLBuffer> g_atkinson_rgbf32_positions;
static char const *const atkinson_rgbf32_source[] = {
#include <generated-metal/dither-policy-atkinson-metal-float32-shader.inc.h>
    NULL
};

/* Match the translated rank tile used by the byte solver. Each phase needs
 * exactly one quarter of its positions to cover every pixel once per cycle. */
static int
sixel_atkinson_rgbf32_make_phases(unsigned char *phase, uint32_t *positions)
{
    uint32_t counts[4] = { 0 };
    size_t x, y;
    unsigned int bucket;

    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            bucket = sixel_bn64[((y + 7) & 63U) * 64U +
                                ((x + 43) & 63U)] / 64U;
            if (counts[bucket] >= 1024U) {
                return 0;
            }
            phase[y * 64U + x] = (unsigned char)bucket;
            positions[bucket * 1024U + counts[bucket]++] =
                (uint32_t)(y * 64U + x);
        }
    }
    return 1;
}

static int
sixel_atkinson_rgbf32_prepare(void)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLCommandQueue> queue;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    char const *detail;
    unsigned char phase[4096];
    uint32_t positions[4096];
    size_t i;
    int ready;

    (void)pthread_mutex_lock(&g_atkinson_rgbf32_lock);
    if (g_atkinson_rgbf32_pipeline == nil) {
        error = nil;
        if (g_atkinson_rgbf32_device == nil) {
            g_atkinson_rgbf32_device = MTLCreateSystemDefaultDevice();
        }
        queue = [g_atkinson_rgbf32_device newCommandQueue];
        source = [NSMutableString string];
        for (i = 0; atkinson_rgbf32_source[i] != NULL; ++i) {
            [source appendString:
                [NSString stringWithUTF8String:atkinson_rgbf32_source[i]]];
        }
        options = [[[MTLCompileOptions alloc] init] autorelease];
        /* Keep separate FP32 operations and retain nonfinite checks.
         * The legacy property also works on SDKs before mathMode. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        options.fastMathEnabled = NO;
#pragma clang diagnostic pop
        library = [g_atkinson_rgbf32_device newLibraryWithSource:source
            options:options error:&error];
        function = [library
            newFunctionWithName:@"sixel_gpu_palette_rgbf32_atkinson"];
        if (function != nil && queue != nil) {
            g_atkinson_rgbf32_pipeline = [g_atkinson_rgbf32_device
                newComputePipelineStateWithFunction:function error:&error];
        }
        if (g_atkinson_rgbf32_pipeline != nil &&
                !sixel_atkinson_rgbf32_make_phases(phase, positions)) {
            [g_atkinson_rgbf32_pipeline release];
            g_atkinson_rgbf32_pipeline = nil;
        }
        if (g_atkinson_rgbf32_pipeline != nil) {
            g_atkinson_rgbf32_phase = [g_atkinson_rgbf32_device
                newBufferWithBytes:phase
                length:sizeof(phase) options:MTLResourceStorageModeShared];
            g_atkinson_rgbf32_positions = [g_atkinson_rgbf32_device
                newBufferWithBytes:positions length:sizeof(positions)
                options:MTLResourceStorageModeShared];
            if (g_atkinson_rgbf32_phase == nil ||
                    g_atkinson_rgbf32_positions == nil) {
                [g_atkinson_rgbf32_phase release];
                [g_atkinson_rgbf32_positions release];
                [g_atkinson_rgbf32_pipeline release];
                g_atkinson_rgbf32_pipeline = nil;
            }
        }
        if (g_atkinson_rgbf32_pipeline != nil) {
            g_atkinson_rgbf32_queue = queue;
        } else {
            [queue release];
            detail = [[error localizedDescription] UTF8String];
            sixel_helper_set_additional_message(detail != NULL ? detail :
                "gpu palette apply: Metal FP32 atkinson is unavailable.");
        }
        [function release];
        [library release];
    }
    ready = g_atkinson_rgbf32_pipeline != nil;
    (void)pthread_mutex_unlock(&g_atkinson_rgbf32_lock);
    return ready;
}

static id<MTLBuffer>
sixel_atkinson_rgbf32_lookup(float const *palette, unsigned int colors)
{
    float groups[SIXEL_PALETTE_MAX * 3];
    unsigned int padded, i, channel;

    /* The distance shader loads each channel for four colors together. */
    padded = (colors + 3U) & ~3U;
    for (i = 0; i < padded; ++i) {
        for (channel = 0; channel < 3; ++channel) {
            groups[(i / 4U) * 12U + channel * 4U + i % 4U] =
                i < colors ? palette[i * 3U + channel] : INFINITY;
        }
    }
    return [g_atkinson_rgbf32_device newBufferWithBytes:groups
        length:(size_t)padded * 3U * sizeof(float)
        options:MTLResourceStorageModeShared];
}

/* Encode both cycles in one command buffer. Each encoder boundary orders
 * its phase's writes before the next phase reads the updated generation. */
static SIXELSTATUS
sixel_atkinson_rgbf32_run(sixel_gpu_atkinson_rgbf32_request_t const *r,
    sixel_index_t *dest, sixel_atkinson_rgbf32_params_t *params, size_t count)
{
    id<MTLBuffer> pixels, palette, result, a, b, invalid, lookup;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger pass, lanes, groups, group_width, phase_lanes;
    SIXELSTATUS status;

    if (!sixel_atkinson_rgbf32_prepare()) {
        return SIXEL_FEATURE_ERROR;
    }
    pixels = [g_atkinson_rgbf32_device newBufferWithBytes:r->pixels
        length:count * 3U * sizeof(float) options:MTLResourceStorageModeShared];
    palette = [g_atkinson_rgbf32_device newBufferWithBytes:r->palette
        length:(size_t)r->ncolors * 3U * sizeof(float)
        options:MTLResourceStorageModeShared];
    result = [g_atkinson_rgbf32_device newBufferWithLength:count
        options:MTLResourceStorageModeShared];
    a = [g_atkinson_rgbf32_device newBufferWithLength:count * 3U * sizeof(float)
        options:MTLResourceStorageModePrivate];
    b = [g_atkinson_rgbf32_device newBufferWithLength:count * 3U * sizeof(float)
        options:MTLResourceStorageModePrivate];
    invalid = [g_atkinson_rgbf32_device newBufferWithLength:sizeof(uint32_t)
        options:MTLResourceStorageModeShared];
    lookup = sixel_atkinson_rgbf32_lookup(r->palette, params->colors);
    status = SIXEL_BAD_ALLOCATION;
    if (pixels == nil || palette == nil || result == nil || invalid == nil ||
            lookup == nil || a == nil || b == nil) {
        goto end;
    }
    *(uint32_t *)[invalid contents] = 0;
    status = SIXEL_FEATURE_ERROR;
    command = [g_atkinson_rgbf32_queue commandBuffer];
    phase_lanes = (NSUInteger)params->tiles_x *
        ((params->height + 63U) / 64U) * 1024U;
    group_width = [g_atkinson_rgbf32_pipeline threadExecutionWidth] * 4U;
    for (pass = 0; pass < 9; ++pass) {
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        params->step = pass == 0 ? 8U : (uint32_t)(pass - 1U);
        lanes = pass == 0 ? count : phase_lanes;
        groups = (lanes + group_width - 1U) / group_width;
        [compute setComputePipelineState:g_atkinson_rgbf32_pipeline];
        [compute setBuffer:pixels offset:0 atIndex:0];
        [compute setBuffer:palette offset:0 atIndex:1];
        [compute setBuffer:a offset:0 atIndex:2];
        [compute setBuffer:b offset:0 atIndex:3];
        [compute setBuffer:result offset:0 atIndex:4];
        [compute setBuffer:g_atkinson_rgbf32_phase offset:0 atIndex:5];
        [compute setBuffer:g_atkinson_rgbf32_positions offset:0 atIndex:6];
        [compute setBytes:params length:sizeof(*params) atIndex:7];
        [compute setBuffer:invalid offset:0 atIndex:8];
        [compute setBuffer:lookup offset:0 atIndex:10];
        [compute dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(group_width, 1, 1)];
        [compute endEncoding];
    }
    [command commit];
    [command waitUntilCompleted];
    if ([command status] != MTLCommandBufferStatusCompleted) {
        sixel_helper_set_additional_message(
            "gpu palette apply: Metal FP32 atkinson command failed.");
        goto end;
    }
    if (*(uint32_t *)[invalid contents] != 0) {
        status = SIXEL_BAD_INPUT;
        sixel_helper_set_additional_message("Diffusion: nonfinite sample.");
        goto end;
    }
    memcpy(dest, [result contents], count);
    if (sixel_trace_topic_is_enabled("gpu_contract")) {
        fprintf(stderr, "LSXGPU2|consumer=palette-apply|"
            "kernel=sixel_gpu_palette_rgbf32_atkinson|pixels=%" SIXEL_PRI_SIZE
            "|phases=8|scan=%s\n", SIXEL_PRINTF_SIZE(count),
            params->serpentine ? "serpentine" : "raster");
    }
    status = SIXEL_OK;

end:
    [lookup release];
    [invalid release];
    [b release];
    [a release];
    [result release];
    [palette release];
    [pixels release];
    return status;
}

static SIXELSTATUS
sixel_atkinson_rgbf32_apply(sixel_gpu_atkinson_dither_rgbf32_interface_t *self,
    sixel_gpu_atkinson_rgbf32_request_t const *r, sixel_index_t *dest)
{
    sixel_atkinson_rgbf32_params_t params;
    size_t count, i;
    int clamp;
    float deadzone;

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
    params.tiles_x = (params.width + 63U) / 64U;
    params.clamp_policy = (uint32_t)clamp;
    params.margin = (float)(r->options->clamp_threshold - 1.0);
    deadzone = (float)(r->options->diffusion_deadzone / 255.0);
    params.deadzone_squared = deadzone * deadzone;
    @autoreleasepool {
        return sixel_atkinson_rgbf32_run(r, dest, &params, count);
    }
}

static void
sixel_atkinson_rgbf32_ref(sixel_gpu_atkinson_dither_rgbf32_interface_t *self)
{
    (void)self;
}

/* Only the device objects are retained across frames. */
static sixel_gpu_atkinson_dither_rgbf32_vtbl_t const
sixel_atkinson_rgbf32_vtbl = {
    sixel_atkinson_rgbf32_ref,
    sixel_atkinson_rgbf32_ref,
    sixel_atkinson_rgbf32_apply
};

static sixel_gpu_atkinson_dither_rgbf32_interface_t
sixel_atkinson_rgbf32_singleton = {
    &sixel_atkinson_rgbf32_vtbl
};

SIXELSTATUS
sixel_dither_policy_atkinson_metal_float32_new(sixel_allocator_t *allocator,
                                        void **result)
{
    if (allocator == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = &sixel_atkinson_rgbf32_singleton;
    return SIXEL_OK;
}

#endif /* HAVE_METAL */
