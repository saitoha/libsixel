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

#include "compat_stub.h"
#include "gpu-palette.h"
#include "gpu-runtime-metal.h"
#include "lookup-policy-5bit-metal-float32.h"
#include "loader-common.h"

enum {
    dense5_fp32_parent_bytes = 512U * 260U,
    dense5_fp32_repair_limit = 4096U
};

typedef struct dense5_fp32_params {
    uint32_t count, colors, input_tail, bounded_palette;
    uint32_t output_tail, grid_side;
} dense5_fp32_params_t;

/* The queue, palette cache and staging buffers belong to this component. */
static pthread_mutex_t dense5_fp32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> dense5_fp32_device;
static id<MTLCommandQueue> dense5_fp32_queue;
static id<MTLComputePipelineState> dense5_fp32_pipeline[3];
static id<MTLBuffer> dense5_fp32_parents, dense5_fp32_table;
static id<MTLBuffer> dense5_fp32_upload, dense5_fp32_indexes;
static id<MTLBuffer> dense5_fp32_counter, dense5_fp32_repairs;
static float dense5_fp32_key[3 * SIXEL_PALETTE_MAX];
static int dense5_fp32_key_count;

static char const *const dense5_fp32_source[] = {
    "#define SIXEL_RGBF32_POSITIONAL_LOOKUP 1\n",
#include <generated-metal/lookup-policy-5bit-metal-float32-shader.inc.h>
    NULL
};

static int
dense5_fp32_prepare(int report)
{
    static NSString *const entries[] = {
        @"dense5_fp32_parents",
        @"dense5_fp32_cells",
        @"sixel_gpu_palette_rgbf32_5bit"
    };
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    size_t i;

    error = nil;
    if (dense5_fp32_pipeline[2] != nil) return 1;
    if (dense5_fp32_device == nil)
        dense5_fp32_device = MTLCreateSystemDefaultDevice();
    if (dense5_fp32_queue == nil)
        dense5_fp32_queue = [dense5_fp32_device newCommandQueue];
    if (dense5_fp32_queue == nil) goto fail;

    source = [NSMutableString string];
    /* Plain mapping compiles only its own entry points. */
    for (i = 1; dense5_fp32_source[i] != NULL; ++i)
        [source appendString:@(dense5_fp32_source[i])];
    options = [MTLCompileOptions new];
    /* Retain distance rounding and reject nonfinite input in the shader. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    library = [dense5_fp32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    for (i = 0; i < 3U; ++i) {
        function = [library newFunctionWithName:entries[i]];
        if (function != nil) {
            dense5_fp32_pipeline[i] = [dense5_fp32_device
                newComputePipelineStateWithFunction:function error:&error];
        }
        [function release];
        if (dense5_fp32_pipeline[i] == nil) break;
    }
    [library release];
    if (i == 3U) return 1;

fail:
    for (i = 0; i < 3U; ++i) {
        [dense5_fp32_pipeline[i] release];
        dense5_fp32_pipeline[i] = nil;
    }
    if (report) {
        sixel_helper_set_additional_message(error == nil
            ? "GPU palette apply: Metal FP32 5bit unavailable."
            : [[error localizedDescription] UTF8String]);
    }
    return 0;
}

void
sixel_lookup_policy_5bit_metal_float32_prepare_async(void)
{
    static dispatch_once_t submitted;

    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    (void)pthread_mutex_lock(&dense5_fp32_lock);
                    (void)dense5_fp32_prepare(0);
                    (void)pthread_mutex_unlock(&dense5_fp32_lock);
                }
            });
    });
}

static int
dense5_fp32_reserve(id<MTLBuffer> *slot, size_t length,
    MTLResourceOptions options)
{
    id<MTLBuffer> replacement;

    if ([*slot length] >= length) return 1;
    replacement = [dense5_fp32_device newBufferWithLength:length
        options:options];
    if (replacement == nil) return 0;
    [*slot release];
    *slot = replacement;
    return 1;
}

/* Match the CPU FP32 policy's ordered FP64 squared RGB distances. */
static sixel_index_t
dense5_fp32_exact(float const *sample, float const *palette, int colors)
{
    double best, distance, r, g, b;
    int c, index;

    best = DBL_MAX;
    index = 0;
    for (c = 0; c < colors; ++c) {
        r = (double)sample[0] - palette[3 * c];
        g = (double)sample[1] - palette[3 * c + 1];
        b = (double)sample[2] - palette[3 * c + 2];
        r *= r;
        g *= g;
        b *= b;
        distance = (r + g) + b;
        if (distance < best) {
            best = distance;
            index = c;
        }
    }
    return (sixel_index_t)index;
}

static SIXELSTATUS
dense5_fp32_map_native(sixel_gpu_cell_lookup_rgbf32_interface_t *self,
    float const *pixels, size_t count, float const *palette, int colors,
    sixel_index_t *dest, int scratch, void *metal_input)
{
    dense5_fp32_params_t params;
    SIXELSTATUS status;
    id<MTLBuffer> prefix, input, tail;
    id<MTLBuffer> direct, output, output_tail;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    id<MTLComputePipelineState> pipeline;
    NSUInteger group;
    uint64_t submitted;
    int trace_wait;
    int rebuild, native_input;
    size_t bytes, borrowed, upload, palette_bytes, i, pass, lanes;
    size_t direct_count, cells;
    uint32_t *counter;
    uint32_t const *repairs;
    uint32_t repairs_count;
    sixel_index_t *indexes, repaired;

    (void)self;
    if (pixels == NULL || palette == NULL || dest == NULL || count == 0U ||
        count > UINT32_MAX || count > SIZE_MAX / (3U * sizeof(float)) ||
        colors < 1 || colors > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }

    params.count = (uint32_t)count;
    params.colors = (uint32_t)colors;
    params.input_tail = params.count;
    params.bounded_palette = 1U;
    /* Small palettes need fewer cells to certify a single winner. */
    params.grid_side = colors <= 32 ? 16U : 32U;
    cells = (size_t)params.grid_side * params.grid_side * params.grid_side;
    params.output_tail = params.count;
    for (i = 0; i < (size_t)colors * 3U; ++i) {
        if (!isfinite(palette[i])) return SIXEL_BAD_INPUT;
        if (fabsf(palette[i]) > 0x1p40f) params.bounded_palette = 0U;
    }
    bytes = count * 3U * sizeof(float);
    palette_bytes = (size_t)colors * 3U * sizeof(float);
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    prefix = nil;
    direct = nil;
    direct_count = 0;
    status = SIXEL_RUNTIME_ERROR;
    (void)pthread_mutex_lock(&dense5_fp32_lock);
    @autoreleasepool {
        if (!dense5_fp32_prepare(1)) {
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }
        if (bytes > [dense5_fp32_device maxBufferLength]) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        prefix = (id<MTLBuffer>)metal_input;
        native_input = prefix != nil && [prefix device] == dense5_fp32_device &&
            [prefix contents] == pixels && [prefix length] >= bytes;
        if (native_input) {
            [prefix retain];
            borrowed = bytes;
        } else {
            prefix = sixel_gpu_metal_borrow_pages(dense5_fp32_device, pixels,
                bytes, 3U * sizeof(float), &borrowed);
        }
        upload = bytes - borrowed;
        if (scratch) {
            direct = sixel_gpu_metal_borrow_pages(dense5_fp32_device, dest,
                count, sizeof(*dest), &direct_count);
        }
        if (!dense5_fp32_reserve(&dense5_fp32_upload, upload,
                             MTLResourceStorageModeShared) ||
            !dense5_fp32_reserve(&dense5_fp32_indexes, count - direct_count,
                             MTLResourceStorageModeShared) ||
            !dense5_fp32_reserve(&dense5_fp32_counter, sizeof(*counter),
                             MTLResourceStorageModeShared) ||
            !dense5_fp32_reserve(&dense5_fp32_repairs,
                dense5_fp32_repair_limit * sizeof(*repairs),
                MTLResourceStorageModeShared) ||
            !dense5_fp32_reserve(&dense5_fp32_parents, dense5_fp32_parent_bytes,
                             MTLResourceStorageModePrivate) ||
            !dense5_fp32_reserve(&dense5_fp32_table,
                cells * 8U * sizeof(uint32_t),
                MTLResourceStorageModePrivate)) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        input = prefix == nil ? dense5_fp32_upload : prefix;
        tail = input;
        if (upload != 0U) {
            memcpy([dense5_fp32_upload contents],
                   (unsigned char const *)pixels + borrowed, upload);
            if (prefix != nil) {
                params.input_tail = (uint32_t)(borrowed / (3 * sizeof(float)));
                tail = dense5_fp32_upload;
            }
        }

        output = direct == nil ? dense5_fp32_indexes : direct;
        output_tail = count == direct_count ? output : dense5_fp32_indexes;
        if (direct != nil) params.output_tail = (uint32_t)direct_count;
        counter = [dense5_fp32_counter contents];
        *counter = 0;
        rebuild = params.bounded_palette &&
            (dense5_fp32_key_count != colors ||
             memcmp(dense5_fp32_key, palette, palette_bytes) != 0);
        if (rebuild) dense5_fp32_key_count = 0;
        /* A serial encoder orders each table write before its consumer. */
        command = [dense5_fp32_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        [compute setBytes:palette length:palette_bytes atIndex:0];
        [compute setBuffer:dense5_fp32_parents offset:0 atIndex:1];
        [compute setBuffer:dense5_fp32_table offset:0 atIndex:2];
        for (pass = rebuild ? 0U : 2U; pass < 3U; ++pass) {
            pipeline = dense5_fp32_pipeline[pass];
            [compute setComputePipelineState:pipeline];
            if (pass == 0U) {
                [compute setBytes:&params.colors length:sizeof(params.colors)
                           atIndex:3];
            } else if (pass == 1U) {
                [compute setBytes:&params.grid_side
                    length:sizeof(params.grid_side) atIndex:3];
            } else {
                [compute setBytes:&params length:sizeof(params) atIndex:3];
                [compute setBuffer:input offset:0 atIndex:4];
                [compute setBuffer:tail offset:0 atIndex:5];
                [compute setBuffer:output offset:0 atIndex:6];
                [compute setBuffer:dense5_fp32_counter offset:0 atIndex:7];
                [compute setBuffer:dense5_fp32_repairs offset:0 atIndex:8];
                [compute setBuffer:output_tail offset:0 atIndex:9];
            }
            lanes = pass == 0U ? 512U : pass == 1U ? cells : count;
            group = [pipeline threadExecutionWidth] * (pass == 2U ? 8U : 4U);
            if (group > [pipeline maxTotalThreadsPerThreadgroup])
                group = [pipeline threadExecutionWidth];
            [compute dispatchThreadgroups:
                MTLSizeMake((lanes - 1U) / group + 1U, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
        }
        [compute endEncoding];
        submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0U;
        [command commit];
        [command waitUntilCompleted];
        if (trace_wait) {
            sixel_gpu_metal_trace_wait(command, "5bit.float32", submitted,
                                      sixel_gpu_metal_host_tick());
        }
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 5bit command failed.");
            goto end;
        }
        if (rebuild) {
            memcpy(dense5_fp32_key, palette, palette_bytes);
            dense5_fp32_key_count = colors;
        }

        /* A bounded sparse repair list avoids scanning the output plane. */
        indexes = [dense5_fp32_indexes contents];
        repairs_count = *counter;
        if (repairs_count > dense5_fp32_repair_limit) {
            for (i = 0; i < count; ++i)
                dest[i] = dense5_fp32_exact(pixels + 3U * i, palette, colors);
        } else {
            repairs = [dense5_fp32_repairs contents];
            for (pass = 0; pass < repairs_count; ++pass) {
                i = repairs[pass];
                repaired = dense5_fp32_exact(pixels + 3U * i, palette,
                                             colors);
                if (i < direct_count)
                    dest[i] = repaired;
                else
                    indexes[i - direct_count] = repaired;
            }
            if (direct_count < count)
                memcpy(dest + direct_count, indexes, count - direct_count);
        }
        if (sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr, "LSXGPU2|consumer=palette-apply|"
                "kernel=sixel_gpu_palette_rgbf32_5bit|pixels=%"
                SIXEL_PRI_SIZE "|cpu_rechecks=%u|rebuild=%d|borrowed=%"
                SIXEL_PRI_SIZE "|direct_indexes=%" SIXEL_PRI_SIZE
                "|native_input=%d|upload_bytes=%" SIXEL_PRI_SIZE "\n",
                SIXEL_PRINTF_SIZE(count), repairs_count, rebuild,
                SIXEL_PRINTF_SIZE(borrowed), SIXEL_PRINTF_SIZE(direct_count),
                native_input, SIXEL_PRINTF_SIZE(upload));
        }
        status = SIXEL_OK;
    end:
        [direct release];
        [prefix release];
        (void)pthread_mutex_unlock(&dense5_fp32_lock);
    }
    return status;
}

static SIXELSTATUS
dense5_fp32_map(sixel_gpu_cell_lookup_rgbf32_interface_t *self,
    float const *pixels, size_t count, float const *palette, int colors,
    sixel_index_t *dest, int scratch)
{
    return dense5_fp32_map_native(self, pixels, count, palette, colors,
        dest, scratch, NULL);
}

/* This point-mapping component owns its device cache for the process. */
static void
dense5_fp32_ref(sixel_gpu_cell_lookup_rgbf32_interface_t *self)
{
    (void)self;
}

static SIXELSTATUS
dense5_fp32_describe(sixel_gpu_cell_lookup_rgbf32_interface_t const *self,
    int ncolors, sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    unsigned int side;

    (void)self;
    if (view == NULL || ncolors < 1 || ncolors > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    side = ncolors <= 32 ? 16U : 64U;
    memset(view, 0, sizeof(*view));
    view->logical_name = "5bit";
    view->chunks = dense5_fp32_source;
    view->chunk_count = sizeof(dense5_fp32_source) /
        sizeof(*dense5_fp32_source) - 1U;
    view->workspace_size = side * side * side * 8U * sizeof(uint32_t) +
        dense5_fp32_parent_bytes;
    view->build_entry = "dense5_fp32_build_positional";
    view->build_groups = side == 16U ? 512U : 2048U;
    view->build_threads = side == 16U ? 8U : 64U;
    view->tile_edge = 0;
    return SIXEL_OK;
}

static sixel_gpu_cell_lookup_rgbf32_vtbl_t const dense5_fp32_vtbl = {
    dense5_fp32_ref,
    dense5_fp32_ref,
    dense5_fp32_map,
    dense5_fp32_map_native,
    dense5_fp32_describe
};

static sixel_gpu_cell_lookup_rgbf32_interface_t dense5_fp32_instance = {
    &dense5_fp32_vtbl
};

SIXELSTATUS
sixel_lookup_policy_5bit_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = &dense5_fp32_instance;
    return SIXEL_OK;
}
#endif
