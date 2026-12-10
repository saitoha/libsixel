/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <pthread.h>
#include <stdlib.h>

#include <string.h>
#include "filter-colors-metal-float32.h"
#include "frame.h"
#include "gpu-palette.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "pixelformat.h"
#include "refresh-spatial-metal-float32.h"

typedef struct sixel_spatial_activity_params {
    uint32_t width, height, columns, rows, space;
} sixel_spatial_activity_params_t;

struct sixel_refresh_spatial_metal_float32 {
    id<MTLCommandQueue> queue;
    id<MTLComputePipelineState> luma, coarse, blur, pack;
    id<MTLBuffer> luma_pixels, coarse_pixels, blur_pixels, activity;
};

static char const *const sixel_refresh_spatial_float32_source[] = {
#include <generated-metal/refresh-spatial-metal-float32-shader.inc.h>
    NULL
};
/* A rectangle or history restart invalidates its buffers and masks, while
 * the kernels remain usable on the same device. */
static pthread_mutex_t sixel_spatial_activity_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLCommandQueue> sixel_spatial_activity_queue;
static id<MTLComputePipelineState> sixel_spatial_activity_pipelines[4];

void
sixel_refresh_spatial_metal_float32_free(
    sixel_refresh_spatial_metal_float32_t *state)
{
    if (state == NULL) return;
    [state->queue release];
    [state->luma release];
    [state->coarse release];
    [state->blur release];
    [state->pack release];
    [state->luma_pixels release];
    [state->coarse_pixels release];
    [state->blur_pixels release];
    [state->activity release];
    free(state);
}

static SIXELSTATUS
sixel_spatial_activity_prepare(id<MTLDevice> device)
{
    static NSString *const entries[] = {
        @"spatial_activity_luma", @"spatial_activity_coarse",
        @"spatial_activity_blur", @"spatial_activity_pack"
    };
    id<MTLComputePipelineState> stage;
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    unsigned int i;

    if (sixel_spatial_activity_queue != nil)
        return [sixel_spatial_activity_queue device] == device
            ? SIXEL_OK : SIXEL_FEATURE_ERROR;
    source = [NSMutableString stringWithString:
        @"#define LIBSIXEL_NAMED_WORKSPACE_ONLY 1\n"];
    sixel_filter_colors_metal_float32_append_shader((__bridge void *)source);
    for (i = 0; sixel_refresh_spatial_float32_source[i] != NULL; ++i)
        [source appendString:[NSString stringWithUTF8String:
            sixel_refresh_spatial_float32_source[i]]];
    options = [[MTLCompileOptions alloc] init];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [device newLibraryWithSource:source options:options error:&error];
    [options release];
    for (i = 0; i < 4; ++i) {
        stage = nil;
        function = [library newFunctionWithName:entries[i]];
        if (function != nil)
            stage = [device newComputePipelineStateWithFunction:function
                error:&error];
        [function release];
        if (stage == nil) break;
        sixel_spatial_activity_pipelines[i] = stage;
    }
    [library release];
    if (i == 4) sixel_spatial_activity_queue = [device newCommandQueue];
    if (sixel_spatial_activity_queue != nil) return SIXEL_OK;
    while (i > 0) {
        --i;
        [sixel_spatial_activity_pipelines[i] release];
        sixel_spatial_activity_pipelines[i] = nil;
    }
    if (error != nil)
        sixel_trace_topic_message("delta_refresh", "Metal activity: %s",
            [[error localizedDescription] UTF8String]);
    return SIXEL_FEATURE_ERROR;
}

static SIXELSTATUS
sixel_spatial_activity_metal_new(sixel_refresh_spatial_metal_float32_t **out,
    id<MTLDevice> device)
{
    sixel_refresh_spatial_metal_float32_t *state;
    SIXELSTATUS status;

    (void)pthread_mutex_lock(&sixel_spatial_activity_lock);
    status = sixel_spatial_activity_prepare(device);
    (void)pthread_mutex_unlock(&sixel_spatial_activity_lock);
    if (status != SIXEL_OK) return status;
    state = calloc(1, sizeof(*state));
    if (state == NULL) return SIXEL_BAD_ALLOCATION;
    state->queue = [sixel_spatial_activity_queue retain];
    state->luma = [sixel_spatial_activity_pipelines[0] retain];
    state->coarse = [sixel_spatial_activity_pipelines[1] retain];
    state->blur = [sixel_spatial_activity_pipelines[2] retain];
    state->pack = [sixel_spatial_activity_pipelines[3] retain];
    state->activity = [device newBufferWithLength:128u * sizeof(uint32_t)
        options:MTLResourceStorageModeShared];
    if (state->activity == nil) {
        sixel_refresh_spatial_metal_float32_free(state);
        return SIXEL_BAD_ALLOCATION;
    }
    *out = state;
    return SIXEL_OK;
}

static int
sixel_spatial_activity_metal_reserve(id<MTLDevice> device,
    id<MTLBuffer> *buffer, size_t bytes)
{
    if ([*buffer length] < bytes) {
        [*buffer release];
        *buffer = [device newBufferWithLength:bytes
            options:MTLResourceStorageModePrivate];
    }
    return *buffer != nil;
}

static void
sixel_spatial_activity_dispatch(id<MTLComputeCommandEncoder> compute,
    id<MTLComputePipelineState> pipeline, size_t count)
{
    NSUInteger lanes;

    lanes = pipeline.threadExecutionWidth * 4u;
    lanes = MIN(lanes, pipeline.maxTotalThreadsPerThreadgroup);
    [compute setComputePipelineState:pipeline];
    [compute dispatchThreadgroups:MTLSizeMake((count - 1u) / lanes + 1u, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
}

SIXELSTATUS
sixel_refresh_spatial_metal_float32_build(
    sixel_refresh_spatial_metal_float32_t **slot, sixel_frame_t *frame,
    uint32_t activity[128])
{
    sixel_refresh_spatial_metal_float32_t *state;
    sixel_spatial_activity_params_t p;
    id<MTLDevice> device;
    id<MTLBuffer> input;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    int width, height;
    uint32_t axis;
    size_t pixels, cells;
    SIXELSTATUS status;

    width = sixel_frame_get_width(frame);
    height = sixel_frame_get_height(frame);
    if (!SIXEL_WORKFORMAT_IS_FLOAT32(sixel_frame_format(frame)) ||
            width <= 0 || height <= 0 ||
            (uint64_t)width * height > UINT32_MAX)
        return SIXEL_BAD_ARGUMENT;
    pixels = (size_t)width * height;
    p = (sixel_spatial_activity_params_t){(uint32_t)width, (uint32_t)height,
        ((uint32_t)width + 3u) / 4u, ((uint32_t)height + 3u) / 4u,
        (uint32_t)sixel_frame_get_colorspace(frame)};
    cells = (size_t)p.columns * p.rows;
    input = (__bridge id<MTLBuffer>)sixel_frame_metal_pixels(frame,
        sixel_frame_get_pixels(frame));
    if ([input length] < pixels * 3u * sizeof(float)) return SIXEL_FALSE;
    device = [input device];
    @autoreleasepool {
        if (*slot == NULL) {
            status = sixel_spatial_activity_metal_new(slot, device);
            if (status != SIXEL_OK) return status;
        }
        state = *slot;
        if ([state->queue device] != device ||
                !sixel_spatial_activity_metal_reserve(device,
                    &state->luma_pixels, pixels) ||
                !sixel_spatial_activity_metal_reserve(device,
                    &state->coarse_pixels, cells) ||
                !sixel_spatial_activity_metal_reserve(device,
                    &state->blur_pixels, cells))
            return SIXEL_FALSE;
        command = [state->queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil) return SIXEL_FALSE;
        memset([state->activity contents], 0, 128u * sizeof(uint32_t));
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:state->luma_pixels offset:0 atIndex:1];
        [compute setBuffer:state->coarse_pixels offset:0 atIndex:2];
        [compute setBuffer:state->blur_pixels offset:0 atIndex:3];
        [compute setBytes:&p length:sizeof(p) atIndex:4];
        [compute setBuffer:state->activity offset:0 atIndex:6];
        sixel_spatial_activity_dispatch(compute, state->luma, pixels);
        [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
        sixel_spatial_activity_dispatch(compute, state->coarse, cells);
        [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
        axis = 0;
        [compute setBytes:&axis length:sizeof(axis) atIndex:5];
        sixel_spatial_activity_dispatch(compute, state->blur, cells);
        [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
        axis = 1;
        [compute setBytes:&axis length:sizeof(axis) atIndex:5];
        [compute setBuffer:state->blur_pixels offset:0 atIndex:2];
        [compute setBuffer:state->coarse_pixels offset:0 atIndex:3];
        sixel_spatial_activity_dispatch(compute, state->blur, cells);
        [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
        [compute setBuffer:state->coarse_pixels offset:0 atIndex:2];
        sixel_spatial_activity_dispatch(compute, state->pack, 4096u);
        [compute endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted)
            return SIXEL_FALSE;
        memcpy(activity, [state->activity contents], 128u * sizeof(uint32_t));
        sixel_trace_topic_message("delta_refresh",
            "LSXGRADGPU1|backend=metal|space=%u|map_bytes=512|gpu_ms=%.3f",
            p.space, 1000.0 * ([command GPUEndTime] - [command GPUStartTime]));
    }
    return SIXEL_OK;
}

#endif
