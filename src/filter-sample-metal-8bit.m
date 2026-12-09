/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <mach/mach.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include "filter-sample.h"
#include "gpu-palette.h"
#include "gpu-program.h"
#include "gpu-runtime-metal.h"

static char const *const sample_solid_source[] = {
#include "generated-metal/filter-sample-metal-8bit-shader.inc.h"
};

typedef struct sample_solid_params {
    int32_t width, height, clip_x, clip_y;
    uint32_t points, rows, tolerance;
    uint32_t grid_step, grid_columns;
} sample_solid_params_t;

typedef struct sample_grid_params {
    uint32_t width, origin, stride, columns, count;
} sample_grid_params_t;

/* One process-wide scanner; a caller that finds it busy scans on the CPU. */
static pthread_mutex_t g_sample_solid_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_sample_solid_state;
static id<MTLLibrary> g_sample_solid_library;
static id<MTLComputePipelineState> g_sample_solid_pipeline;
static id<MTLComputePipelineState> g_sample_grid_pipeline;
static id<MTLCommandQueue> g_sample_solid_queue;
static id<MTLBuffer> g_sample_solid_pixels;
static id<MTLBuffer> g_sample_solid_cells;
static id<MTLBuffer> g_sample_grid_bytes;

static int
sample_solid_prepare(void)
{
    sixel_gpu_device_interface_t *device;
    id<MTLDevice> native;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSMutableString *source;
    size_t chunk;

    if (g_sample_solid_state != 0)
        return g_sample_solid_state > 0;
    g_sample_solid_state = -1;
    if (sixel_gpu_device_acquire(&device) != SIXEL_OK)
        return 0;
    native = sixel_gpu_metal_device(device);
    if (native == nil)
        return 0;
    @autoreleasepool {
        source = [NSMutableString string];
        for (chunk = 0; chunk < sizeof(sample_solid_source) /
                sizeof(sample_solid_source[0]); ++chunk) {
            [source appendString:[NSString stringWithUTF8String:
                sample_solid_source[chunk]]];
        }
        library = [native newLibraryWithSource:source options:nil error:NULL];
        function = [library newFunctionWithName:@"sample_solid"];
        if (function != nil) {
            g_sample_solid_pipeline =
                [native newComputePipelineStateWithFunction:function
                    error:NULL];
        }
        [function release];
        g_sample_solid_library = library;
    }
    g_sample_solid_queue = [native newCommandQueue];
    g_sample_solid_cells = [native newBufferWithLength:
        (NSUInteger)SIXEL_SAMPLE_SOLID_CELLS * 5u * sizeof(uint32_t)
        options:MTLResourceStorageModeShared];
    if (g_sample_solid_pipeline == nil || g_sample_solid_queue == nil ||
            g_sample_solid_cells == nil ||
            [g_sample_solid_pipeline threadExecutionWidth] < 4)
        return 0;
    g_sample_solid_state = 1;
    return 1;
}

static int
sample_grid_prepare(id<MTLDevice> device, size_t bytes, int standalone)
{
    id<MTLFunction> function;

    if (standalone && g_sample_grid_pipeline == nil) {
        function = [g_sample_solid_library
            newFunctionWithName:@"sample_rgb888_grid"];
        if (function == nil) return 0;
        g_sample_grid_pipeline =
            [device newComputePipelineStateWithFunction:function error:NULL];
        [function release];
    }
    if (standalone && g_sample_grid_pipeline == nil) return 0;
    if ([g_sample_grid_bytes length] < bytes) {
        [g_sample_grid_bytes release];
        g_sample_grid_bytes = [device newBufferWithLength:bytes
            options:MTLResourceStorageModeShared];
    }
    return g_sample_grid_bytes != nil;
}

static SIXELSTATUS
sample_rgb888_metal(unsigned char const *pixels, int width, int height,
    int clip_x, int clip_y, int clip_width, int clip_height,
    sixel_frame_t *share_owner, unsigned int *cells,
    sixel_filter_sample_grid_t const *grid, unsigned char *samples)
{
    sample_solid_params_t params;
    sample_grid_params_t grid_params;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    id<MTLBuffer> input, borrowed;
    id<MTLDevice> native;
    NSUInteger length;
    NSUInteger simd;
    NSUInteger lanes;
    size_t mapped, grid_bytes;
    SIXELSTATUS status;
    int fused_grid;

    if (pixels == NULL || (cells == NULL && grid == NULL)
            || width <= 0 || height <= 0
            || clip_width <= 0 || clip_height <= 0
            || (size_t)width > UINT32_MAX / 3u / (size_t)height)
        return SIXEL_BAD_ARGUMENT;
    if (grid != NULL && (samples == NULL || grid->count == 0u ||
            grid->count > (size_t)width * height || grid->stride == 0u ||
            grid->width != (unsigned int)clip_width ||
            grid->height != (unsigned int)clip_height ||
            grid->columns != 1u + (grid->width - 1u) / grid->stride ||
            grid->rows != 1u + (grid->height - 1u) / grid->stride ||
            grid->count != (size_t)grid->columns * grid->rows ||
            clip_x < 0 || clip_y < 0 || clip_x > width - clip_width ||
            clip_y > height - clip_height))
        return SIXEL_BAD_ARGUMENT;
    if (pthread_mutex_trylock(&g_sample_solid_lock) != 0)
        return SIXEL_FEATURE_ERROR;
    status = SIXEL_FEATURE_ERROR;
    borrowed = nil;
    if (!sample_solid_prepare())
        goto end;
    length = (NSUInteger)width * (NSUInteger)height * 3u;
    grid_bytes = grid != NULL ? grid->count * 3u : 0u;
    fused_grid = grid != NULL && cells != NULL &&
        grid->stride % SIXEL_SAMPLE_SOLID_STRIDE == 0u;
    @autoreleasepool {
        native = [g_sample_solid_queue device];
        if (grid != NULL &&
                !sample_grid_prepare(native, grid_bytes, !fused_grid))
            goto end;
        input = sixel_frame_get_metal_input(
            sixel_frame_as_interface(share_owner), pixels);
        if (([input device] != native || [input length] < length) &&
                length % vm_page_size == 0u) {
            borrowed = sixel_gpu_metal_borrow_pages(native, pixels, length,
                1u, &mapped);
            if (borrowed != nil && mapped == length)
                input = borrowed;
        }
        if ([input device] != native || [input length] < length) {
            if ([g_sample_solid_pixels length] < length) {
                [g_sample_solid_pixels release];
                g_sample_solid_pixels = [native newBufferWithLength:length
                    options:MTLResourceStorageModeShared];
            }
            input = g_sample_solid_pixels;
            if (input == nil)
                goto end;
            memcpy([input contents], pixels, length);
        }
        if (cells != NULL)
            memset([g_sample_solid_cells contents], 0,
                   (size_t)SIXEL_SAMPLE_SOLID_CELLS * 5u * sizeof(uint32_t));
        params.width = width;
        params.height = height;
        params.clip_x = clip_x;
        params.clip_y = clip_y;
        params.points = (uint32_t)(1 + (clip_width - 1)
            / SIXEL_SAMPLE_SOLID_STRIDE);
        params.rows = (uint32_t)(1 + (clip_height - 1)
            / SIXEL_SAMPLE_SOLID_STRIDE);
        params.tolerance = SIXEL_SAMPLE_SOLID_TOL;
        params.grid_step = fused_grid
            ? grid->stride / SIXEL_SAMPLE_SOLID_STRIDE : 0u;
        params.grid_columns = fused_grid ? grid->columns : 0u;
        command = [g_sample_solid_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil)
            goto end;
        if (cells != NULL) {
            simd = [g_sample_solid_pipeline threadExecutionWidth];
            lanes = [g_sample_solid_pipeline maxTotalThreadsPerThreadgroup];
            if (lanes > simd * 8u)
                lanes = simd * 8u;
            [compute setComputePipelineState:g_sample_solid_pipeline];
            [compute setBuffer:input offset:0 atIndex:0];
            [compute setBuffer:g_sample_solid_cells offset:0 atIndex:1];
            [compute setBytes:&params length:sizeof(params) atIndex:2];
            [compute setBuffer:fused_grid ? g_sample_grid_bytes
                                        : g_sample_solid_cells
                        offset:0 atIndex:3];
            [compute dispatchThreads:MTLSizeMake(params.points, params.rows, 1)
                threadsPerThreadgroup:MTLSizeMake(simd, lanes / simd, 1)];
        }
        if (grid != NULL && !fused_grid) {
            grid_params.width = (uint32_t)width;
            grid_params.origin = (uint32_t)clip_y * width + clip_x;
            grid_params.stride = grid->stride;
            grid_params.columns = grid->columns;
            grid_params.count = (uint32_t)grid->count;
            lanes = [g_sample_grid_pipeline threadExecutionWidth] * 4u;
            [compute setComputePipelineState:g_sample_grid_pipeline];
            [compute setBuffer:input offset:0 atIndex:0];
            [compute setBuffer:g_sample_grid_bytes offset:0 atIndex:1];
            [compute setBytes:&grid_params length:sizeof(grid_params)
                      atIndex:2];
            [compute dispatchThreads:MTLSizeMake(grid->count, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
        }
        [compute endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted)
            goto end;
        if (cells != NULL)
            memcpy(cells, [g_sample_solid_cells contents],
                   (size_t)SIXEL_SAMPLE_SOLID_CELLS * 5u * sizeof(uint32_t));
        if (grid != NULL)
            memcpy(samples, [g_sample_grid_bytes contents], grid_bytes);
        status = SIXEL_OK;
    }
end:
    [borrowed release];
    pthread_mutex_unlock(&g_sample_solid_lock);
    return status;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_sample_solid_gpu(unsigned char const *pixels,
    int width, int height, int clip_x, int clip_y, int clip_width,
    int clip_height, sixel_frame_t *share_owner, unsigned int *cells)
{
    return sample_rgb888_metal(pixels, width, height, clip_x, clip_y,
        clip_width, clip_height, share_owner, cells, NULL, NULL);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_sample_grid_and_solid_metal_8bit(unsigned char const *pixels,
    int width, int height, int clip_x, int clip_y, int clip_width,
    int clip_height, sixel_filter_sample_grid_t const *grid,
    unsigned char *samples, unsigned int *cells)
{
    return sample_rgb888_metal(pixels, width, height, clip_x, clip_y,
        clip_width, clip_height, NULL, cells, grid, samples);
}
#endif
