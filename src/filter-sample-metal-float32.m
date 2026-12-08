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
#include "filter-sample-metal-float32.h"
#include "filter-sample.h"
#include "gpu-palette.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "timer.h"

static char const *const sample_grid_float32_source[] = {
#include "generated-metal/filter-sample-metal-float32-shader.inc.h"
};

typedef struct sample_grid_float32_params {
    uint32_t width, first_word, step, columns, count;
} sample_grid_float32_params_t;

typedef struct sample_solid_float32_params {
    uint32_t width, height, x, y, columns, rows;
    float tolerance;
} sample_solid_float32_params_t;

static pthread_mutex_t sample_grid_float32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLLibrary> sample_float32_library;
static id<MTLComputePipelineState> sample_grid_float32_pipeline;
static id<MTLComputePipelineState> sample_solid_float32_pipeline;
static id<MTLCommandQueue> sample_grid_float32_queue;
static id<MTLBuffer> sample_grid_float32_output;
static id<MTLBuffer> sample_solid_float32_input;
static id<MTLBuffer> sample_solid_float32_cells;

static int
sample_float32_prepare(id<MTLDevice> device, int solid)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLComputePipelineState> *pipeline;
    id<MTLFunction> function;
    size_t i;

    if (sample_float32_library == nil) {
        source = [NSMutableString string];
        for (i = 0; i < sizeof(sample_grid_float32_source) /
                sizeof(sample_grid_float32_source[0]); ++i) {
            [source appendString:[NSString stringWithUTF8String:
                sample_grid_float32_source[i]]];
        }
        options = [[MTLCompileOptions alloc] init];
        /* Keep the ordered checks for nonfinite source channels. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        options.fastMathEnabled = NO;
#pragma clang diagnostic pop
        sample_float32_library = [device newLibraryWithSource:source
            options:options error:NULL];
        [options release];
        if (sample_float32_library == nil)
            return 0;
    }
    pipeline = solid ? &sample_solid_float32_pipeline
        : &sample_grid_float32_pipeline;
    if (*pipeline == nil) {
        function = [sample_float32_library newFunctionWithName:solid
            ? @"sample_solid_float32" : @"sample_grid_float32"];
        if (function != nil) {
            *pipeline = [device newComputePipelineStateWithFunction:function
                error:NULL];
        }
        [function release];
    }
    if (sample_grid_float32_queue == nil) {
        sample_grid_float32_queue = [device newCommandQueue];
    }
    return *pipeline != nil && sample_grid_float32_queue != nil;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_sample_metal_float32(sixel_frame_interface_t *frame,
    void const *pixels, unsigned int width, unsigned int height,
    unsigned int x, unsigned int y, unsigned int step, unsigned int columns,
    unsigned int rows, void *output)
{
    sixel_gpu_device_interface_t *runtime;
    id<MTLDevice> device;
    id<MTLBuffer> input;
    id<MTLBuffer> borrowed;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    sample_grid_float32_params_t p;
    size_t extent, length, count, first, last, mapped, prefix, row_step;
    unsigned int first_row, past_row, row, col;
    NSUInteger lanes;
    SIXELSTATUS status;
    int trace;
    double started, bound, prepared, returned;
    uint64_t submitted, completed;

    if (pixels == NULL || output == NULL || !width || !height ||
            !step || !columns || !rows || x >= width || y >= height ||
            (columns - 1u) > (width - 1u - x) / step ||
            (rows - 1u) > (height - 1u - y) / step ||
            (size_t)height > UINT32_MAX / 12u / width) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (pthread_mutex_trylock(&sample_grid_float32_lock) != 0)
        return SIXEL_FALSE;

    extent = (size_t)width * height * 12u;
    first = ((size_t)y * width + x) * 12u;
    last = first + ((size_t)(columns - 1u) * step + 1u) * 12u;
    row_step = (size_t)width * step * 12u;
    first_row = 0u;
    past_row = rows;
    prefix = 0u;
    borrowed = nil;
    status = SIXEL_FALSE;
    trace = sixel_trace_topic_is_enabled("sampling_detail");
    started = trace ? sixel_timer_monotonic() : 0.0;
    @autoreleasepool {
        if (sixel_gpu_device_acquire(&runtime) != SIXEL_OK)
            goto end;
        device = sixel_gpu_metal_device(runtime);
        if (device == nil)
            goto end;
        input = sixel_frame_get_metal_input(frame, pixels);
        if (input == nil || [input device] != device ||
                [input length] < last + (rows - 1u) * row_step) {
            /* The application's allocation need not start on a page. Map
             * only complete pages inside it and gather edge rows on CPU. */
            prefix = (vm_page_size - (uintptr_t)pixels % vm_page_size)
                % vm_page_size;
            if (prefix >= extent || prefix % sizeof(uint32_t) != 0u)
                goto end;
            borrowed = sixel_gpu_metal_borrow_pages(device,
                (unsigned char const *)pixels + prefix, extent - prefix,
                1u, &mapped);
            if (borrowed == nil)
                goto end;
            while (first_row < past_row &&
                    first + first_row * row_step < prefix)
                ++first_row;
            while (past_row > first_row &&
                    last + (past_row - 1u) * row_step > prefix + mapped)
                --past_row;
            if (first_row == past_row)
                goto end;
            input = borrowed;
        }
        bound = trace ? sixel_timer_monotonic() : 0.0;
        if (!sample_float32_prepare(device, 0))
            goto end;
        count = (size_t)columns * (past_row - first_row);
        length = count * 12u;
        if ([sample_grid_float32_output length] < length) {
            [sample_grid_float32_output release];
            sample_grid_float32_output = [device newBufferWithLength:length
                options:MTLResourceStorageModeShared];
            if (sample_grid_float32_output == nil)
                goto end;
        }
        p.width = width;
        p.first_word = (uint32_t)((first + first_row * row_step - prefix)
            / sizeof(uint32_t));
        p.step = step;
        p.columns = columns;
        p.count = (uint32_t)count;
        command = [sample_grid_float32_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil)
            goto end;
        [compute setComputePipelineState:sample_grid_float32_pipeline];
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:sample_grid_float32_output offset:0 atIndex:1];
        [compute setBytes:&p length:sizeof(p) atIndex:2];
        lanes = [sample_grid_float32_pipeline threadExecutionWidth] * 4u;
        [compute dispatchThreads:MTLSizeMake(count, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
        [compute endEncoding];
        prepared = trace ? sixel_timer_monotonic() : 0.0;
        submitted = trace ? sixel_gpu_metal_host_tick() : 0;
        [command commit];
        [command waitUntilCompleted];
        completed = trace ? sixel_gpu_metal_host_tick() : 0;
        returned = trace ? sixel_timer_monotonic() : 0.0;
        sixel_gpu_statistics_record_metal(command);
        if ([command status] == MTLCommandBufferStatusCompleted) {
            memcpy((unsigned char *)output + (size_t)first_row * columns * 12u,
                [sample_grid_float32_output contents], length);
            for (row = 0; row < rows; ++row) {
                if (row >= first_row && row < past_row)
                    continue;
                for (col = 0; col < columns; ++col) {
                    memcpy((unsigned char *)output +
                            ((size_t)row * columns + col) * 12u,
                        (unsigned char const *)pixels + first +
                            row * row_step + (size_t)col * step * 12u, 12u);
                }
            }
            status = SIXEL_OK;
        }
        if (trace && status == SIXEL_OK) {
            sixel_gpu_metal_trace_wait(command, "sample_float32",
                submitted, completed);
            sixel_trace_topic_message("sampling_detail",
                "mapping=%s bind_ms=%.3f prepare_ms=%.3f wait_ms=%.3f "
                "copy_ms=%.3f", borrowed != nil ? "pages" : "resident",
                1000.0 * (bound - started), 1000.0 * (prepared - bound),
                1000.0 * (returned - prepared),
                1000.0 * (sixel_timer_monotonic() - returned));
        }
    end:
        [borrowed release];
    }
    pthread_mutex_unlock(&sample_grid_float32_lock);
    return status;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_sample_solid_metal_float32(sixel_frame_interface_t *frame,
    float const *pixels, unsigned int width, unsigned int height,
    unsigned int x, unsigned int y, unsigned int columns, unsigned int rows,
    uint32_t *cells)
{
    sixel_gpu_device_interface_t *runtime;
    id<MTLDevice> device;
    id<MTLBuffer> input, borrowed;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    sample_solid_float32_params_t p;
    size_t bytes, cell_bytes, mapped;
    NSUInteger simd;
    SIXELSTATUS status;

    if (!pixels || !cells || !columns || !rows || x >= width || y >= height ||
            columns - 1u > (width - 1u - x) / SIXEL_SAMPLE_SOLID_STRIDE ||
            rows - 1u > (height - 1u - y) / SIXEL_SAMPLE_SOLID_STRIDE ||
            (size_t)height > UINT32_MAX / 12u / width)
        return SIXEL_BAD_ARGUMENT;
    if (pthread_mutex_trylock(&sample_grid_float32_lock) != 0)
        return SIXEL_FALSE;

    bytes = (size_t)width * height * 12u;
    cell_bytes = (size_t)SIXEL_SAMPLE_SOLID_CELLS * 7u * sizeof(*cells);
    status = SIXEL_FALSE;
    borrowed = nil;
    @autoreleasepool {
        if (sixel_gpu_device_acquire(&runtime) != SIXEL_OK)
            goto end;
        device = sixel_gpu_metal_device(runtime);
        if (device == nil || !sample_float32_prepare(device, 1))
            goto end;
        input = sixel_frame_get_metal_input(frame, pixels);
        /* The scan needs a two-pixel halo. Borrow only when the entire
         * frame fits in the mapped pages. */
        if (([input device] != device || [input length] < bytes) &&
                bytes % vm_page_size == 0u) {
            borrowed = sixel_gpu_metal_borrow_pages(device, pixels, bytes,
                1u, &mapped);
            if (mapped == bytes)
                input = borrowed;
        }
        if ([input device] != device || [input length] < bytes) {
            if ([sample_solid_float32_input length] < bytes) {
                [sample_solid_float32_input release];
                sample_solid_float32_input = [device newBufferWithLength:bytes
                    options:MTLResourceStorageModeShared];
            }
            input = sample_solid_float32_input;
            if (input == nil)
                goto end;
            memcpy([input contents], pixels, bytes);
        }
        if (sample_solid_float32_cells == nil) {
            sample_solid_float32_cells = [device
                newBufferWithLength:cell_bytes
                options:MTLResourceStorageModeShared];
            if (sample_solid_float32_cells == nil)
                goto end;
        }
        memset([sample_solid_float32_cells contents], 0, cell_bytes);
        p = (sample_solid_float32_params_t){width, height, x, y,
            columns, rows, (float)SIXEL_SAMPLE_SOLID_TOL / 255.0f};
        command = [sample_grid_float32_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil)
            goto end;
        [compute setComputePipelineState:sample_solid_float32_pipeline];
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:sample_solid_float32_cells offset:0 atIndex:1];
        [compute setBytes:&p length:sizeof(p) atIndex:2];
        simd = [sample_solid_float32_pipeline threadExecutionWidth];
        [compute dispatchThreads:MTLSizeMake(columns, rows, 1)
            threadsPerThreadgroup:MTLSizeMake(simd, 4u, 1)];
        [compute endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if ([command status] == MTLCommandBufferStatusCompleted) {
            memcpy(cells, [sample_solid_float32_cells contents], cell_bytes);
            status = SIXEL_OK;
        }
    end:
        [borrowed release];
    }
    pthread_mutex_unlock(&sample_grid_float32_lock);
    return status;
}
#endif
