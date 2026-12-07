/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <dispatch/dispatch.h>

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "compat_stub.h"
#include "gpu-palette.h"
#include "gpu-runtime-metal.h"
#include "lookup-policy-delaunay-metal-float32.h"
#include "loader-common.h"

enum { delaunay_f32_repair_limit = 4096 };

typedef struct delaunay_f32_params {
    uint32_t count, colors, input_tail, output_tail;
} delaunay_f32_params_t;

/* Serialize the component's scratch buffers and last completed palette. */
static pthread_mutex_t delaunay_f32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> delaunay_f32_device;
static id<MTLCommandQueue> delaunay_f32_queue;
static id<MTLComputePipelineState> delaunay_f32_pipeline;
static id<MTLComputePipelineState> delaunay_f32_bounds;
static id<MTLComputePipelineState> delaunay_f32_sort;
static id<MTLComputePipelineState> delaunay_f32_seeds;
static id<MTLBuffer> delaunay_f32_workspace;
static id<MTLBuffer> delaunay_f32_upload, delaunay_f32_result;
static id<MTLBuffer> delaunay_f32_counter, delaunay_f32_repairs;
static float delaunay_f32_palette[3 * SIXEL_PALETTE_MAX];
static int delaunay_f32_colors;

static char const *const delaunay_f32_source[] = {
#include <generated-metal/lookup-policy-delaunay-metal-float32-shader.inc.h>
    NULL
};

static char const *const delaunay_f32_dither_source[] = {
#include \
    <generated-metal/lookup-policy-delaunay-metal-float32-dither-shader.inc.h>
};

/* Match DelaunayFloat32Table: boxes, degrees, rows and cell seeds. */
enum { delaunay_f32_workspace_bytes = (256 * 8 + 256 + 256 * 256
    + 4096) * sizeof(uint32_t) };

static id<MTLComputePipelineState>
delaunay_f32_load(id<MTLLibrary> library, NSString *name, NSError **error)
{
    id<MTLComputePipelineState> pipeline;
    id<MTLFunction> function;

    function = [library newFunctionWithName:name];
    pipeline = nil;
    if (function != nil) {
        pipeline = [delaunay_f32_device newComputePipelineStateWithFunction:
            function error:error];
    }
    [function release];
    return pipeline;
}

static int
delaunay_f32_prepare(int report)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    NSError *error;
    size_t i;
    NSUInteger bounds_width, sort_limit, seed_limit;
    char geometry[192];

    if (delaunay_f32_pipeline != nil) return 1;
    if (delaunay_f32_device == nil)
        delaunay_f32_device = MTLCreateSystemDefaultDevice();
    if (delaunay_f32_queue == nil)
        delaunay_f32_queue = [delaunay_f32_device newCommandQueue];
    if (delaunay_f32_queue == nil) {
        if (report)
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 Delaunay queue unavailable.");
        return 0;
    }
    source = [NSMutableString string];
    for (i = 0; delaunay_f32_source[i] != NULL; ++i)
        [source appendString:@(delaunay_f32_source[i])];
    options = [MTLCompileOptions new];
    /* The distance rounding bounds require safe math. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [delaunay_f32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    delaunay_f32_pipeline = delaunay_f32_load(library,
        @"sixel_gpu_palette_rgbf32_delaunay", &error);
    delaunay_f32_bounds = delaunay_f32_load(library,
        @"delaunay_f32_build_bounds", &error);
    delaunay_f32_sort = delaunay_f32_load(library,
        @"delaunay_f32_build_sort", &error);
    delaunay_f32_seeds = delaunay_f32_load(library,
        @"delaunay_f32_build_seeds", &error);
    [library release];
    bounds_width = [delaunay_f32_bounds threadExecutionWidth];
    sort_limit = [delaunay_f32_sort maxTotalThreadsPerThreadgroup];
    seed_limit = [delaunay_f32_seeds maxTotalThreadsPerThreadgroup];
    if (delaunay_f32_pipeline == nil || bounds_width == 0U ||
            bounds_width >
                [delaunay_f32_bounds maxTotalThreadsPerThreadgroup] ||
            sort_limit < 256U || seed_limit < 128U) {
        [delaunay_f32_pipeline release];
        [delaunay_f32_bounds release];
        [delaunay_f32_sort release];
        [delaunay_f32_seeds release];
        delaunay_f32_pipeline = delaunay_f32_bounds = nil;
        delaunay_f32_sort = delaunay_f32_seeds = nil;
        if (report) {
            if (error != nil) {
                sixel_helper_set_additional_message(
                    [[error localizedDescription] UTF8String]);
            } else {
                (void)snprintf(geometry, sizeof(geometry),
                    "Metal FP32 Delaunay pipeline unavailable "
                    "(bounds SIMD: %lu, sort limit: %lu, seed limit: %lu).",
                    (unsigned long)bounds_width, (unsigned long)sort_limit,
                    (unsigned long)seed_limit);
                sixel_helper_set_additional_message(geometry);
            }
        }
    }
    return delaunay_f32_pipeline != nil;
}

void
sixel_lookup_policy_delaunay_metal_float32_prepare_async(void)
{
    static dispatch_once_t submitted;

    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    (void)pthread_mutex_lock(&delaunay_f32_lock);
                    (void)delaunay_f32_prepare(0);
                    (void)pthread_mutex_unlock(&delaunay_f32_lock);
                }
            });
    });
}

static int
delaunay_f32_reserve(id<MTLBuffer> *slot, size_t length)
{
    id<MTLBuffer> replacement;

    if ([*slot length] >= length) return 1;
    replacement = [delaunay_f32_device newBufferWithLength:length
        options:MTLResourceStorageModeShared];
    if (replacement == nil) return 0;
    [*slot release];
    *slot = replacement;
    return 1;
}

static double
delaunay_f32_distance(float const *a, float const *b)
{
    /* Match the CPU policy's separately rounded squares and additions. */
#pragma STDC FP_CONTRACT OFF
    double r, g, blue;

    r = (double)a[0] - b[0];
    g = (double)a[1] - b[1];
    blue = (double)a[2] - b[2];
    return (r * r + g * g) + blue * blue;
}

/* The float CPU policy returns the first register at equal distance. */
static sixel_index_t
delaunay_f32_exact(float const *query, float const *palette, int colors)
{
    double best, distance;
    int i, index;

    best = INFINITY;
    index = 0;
    for (i = 0; i < colors; ++i) {
        distance = delaunay_f32_distance(query, palette + 3 * i);
        if (distance < best) {
            best = distance;
            index = i;
        }
    }
    return (sixel_index_t)index;
}

static SIXELSTATUS
delaunay_f32_map(sixel_gpu_point_lookup_rgbf32_interface_t *self,
    float const *pixels, size_t count, float const *palette, int colors,
    sixel_index_t *dest, int scratch, void *metal_input)
{
    delaunay_f32_params_t p;
    SIXELSTATUS status;
    id<MTLBuffer> prefix, input, tail, direct, output, output_tail;
    id<MTLBuffer> workspace;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger group, sort_width;
    uint64_t submitted;
    size_t bytes, borrowed, upload, direct_count, i, k, palette_bytes;
    uint32_t *counter;
    uint32_t const *repairs;
    uint32_t repair_count;
    sixel_index_t *indexes, repaired;
    int native_input, rebuild, trace_wait;

    (void)self;
    if (pixels == NULL || palette == NULL || dest == NULL || count == 0U ||
        count > UINT32_MAX || count > SIZE_MAX / (3U * sizeof(float)) ||
        colors < 1 || colors > SIXEL_PALETTE_MAX)
        return SIXEL_BAD_ARGUMENT;
    for (i = 0; i < (size_t)colors * 3U; ++i) {
        if (!(palette[i] >= 0.0f && palette[i] <= 1.0f)) {
            sixel_helper_set_additional_message(
                "GPU Delaunay needs palette coordinates within [0, 1].");
            return SIXEL_FEATURE_ERROR;
        }
    }
    p.count = (uint32_t)count;
    p.colors = (uint32_t)colors;
    p.input_tail = p.output_tail = p.count;
    bytes = count * 3U * sizeof(float);
    palette_bytes = (size_t)colors * 3U * sizeof(float);
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    prefix = direct = nil;
    direct_count = 0;
    status = SIXEL_RUNTIME_ERROR;
    (void)pthread_mutex_lock(&delaunay_f32_lock);
    @autoreleasepool {
        if (!delaunay_f32_prepare(1)) {
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }
        if (bytes > [delaunay_f32_device maxBufferLength]) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        prefix = (id<MTLBuffer>)metal_input;
        native_input = prefix != nil &&
            [prefix device] == delaunay_f32_device &&
            [prefix contents] == pixels && [prefix length] >= bytes;
        if (native_input) {
            [prefix retain];
            borrowed = bytes;
        } else {
            prefix = sixel_gpu_metal_borrow_pages(delaunay_f32_device, pixels,
                bytes, 3U * sizeof(float), &borrowed);
        }
        upload = bytes - borrowed;
        /* A caller's borrowed output must be independent of its input. */
        if (scratch && ((uintptr_t)dest >= (uintptr_t)pixels
                ? (uintptr_t)dest - (uintptr_t)pixels >= bytes
                : (uintptr_t)pixels - (uintptr_t)dest >= count)) {
            direct = sixel_gpu_metal_borrow_pages(delaunay_f32_device, dest,
                count, sizeof(*dest), &direct_count);
        }
        if (!delaunay_f32_reserve(&delaunay_f32_upload, upload) ||
            !delaunay_f32_reserve(&delaunay_f32_result,
                count - direct_count) ||
            !delaunay_f32_reserve(&delaunay_f32_counter, sizeof(*counter)) ||
            !delaunay_f32_reserve(&delaunay_f32_repairs,
                delaunay_f32_repair_limit * sizeof(*repairs))) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        input = prefix == nil ? delaunay_f32_upload : prefix;
        tail = input;
        if (upload != 0U) {
            memcpy([delaunay_f32_upload contents],
                   (unsigned char const *)pixels + borrowed, upload);
            if (prefix != nil) {
                p.input_tail = (uint32_t)(borrowed / (3U * sizeof(float)));
                tail = delaunay_f32_upload;
            }
        }
        output = direct == nil ? delaunay_f32_result : direct;
        output_tail = count == direct_count ? output : delaunay_f32_result;
        if (direct != nil) p.output_tail = (uint32_t)direct_count;
        counter = [delaunay_f32_counter contents];
        *counter = 0;
        rebuild = delaunay_f32_colors != colors ||
                  memcmp(delaunay_f32_palette, palette, palette_bytes) != 0;
        if (delaunay_f32_workspace == nil) {
            workspace = [delaunay_f32_device
                newBufferWithLength:delaunay_f32_workspace_bytes
                options:MTLResourceStorageModePrivate];
            if (workspace == nil) {
                status = SIXEL_BAD_ALLOCATION;
                goto end;
            }
            [delaunay_f32_workspace release];
            delaunay_f32_workspace = workspace;
            rebuild = 1;
        }
        command = [delaunay_f32_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        if (rebuild) {
            /* Publish the palette key only after its builder finishes. */
            delaunay_f32_colors = 0;
            sort_width = 32U;
            while (sort_width < (NSUInteger)colors)
                sort_width <<= 1;
            [compute setBytes:palette length:palette_bytes atIndex:0];
            [compute setBytes:&p.colors length:sizeof(p.colors) atIndex:1];
            [compute setBuffer:delaunay_f32_workspace offset:0 atIndex:2];
            [compute setComputePipelineState:delaunay_f32_bounds];
            /* A single native SIMD group reduces all constraints per site. */
            [compute dispatchThreadgroups:MTLSizeMake((NSUInteger)colors,
                1, 1) threadsPerThreadgroup:MTLSizeMake(
                    [delaunay_f32_bounds threadExecutionWidth], 1, 1)];
            [compute setComputePipelineState:delaunay_f32_sort];
            [compute dispatchThreadgroups:MTLSizeMake((NSUInteger)colors,
                1, 1) threadsPerThreadgroup:MTLSizeMake(sort_width, 1, 1)];
            [compute setComputePipelineState:delaunay_f32_seeds];
            [compute dispatchThreadgroups:MTLSizeMake(32,
                1, 1) threadsPerThreadgroup:MTLSizeMake(128, 1, 1)];
        }
        [compute setComputePipelineState:delaunay_f32_pipeline];
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:tail offset:0 atIndex:1];
        [compute setBuffer:output offset:0 atIndex:2];
        [compute setBuffer:output_tail offset:0 atIndex:3];
        [compute setBytes:palette length:palette_bytes atIndex:4];
        [compute setBuffer:delaunay_f32_workspace offset:0 atIndex:5];
        [compute setBytes:&p length:sizeof(p) atIndex:7];
        [compute setBuffer:delaunay_f32_counter offset:0 atIndex:8];
        [compute setBuffer:delaunay_f32_repairs offset:0 atIndex:9];
        group = [delaunay_f32_pipeline threadExecutionWidth] * 8U;
        if (group > [delaunay_f32_pipeline maxTotalThreadsPerThreadgroup])
            group = [delaunay_f32_pipeline threadExecutionWidth];
        [compute dispatchThreadgroups:MTLSizeMake((count - 1U) / group + 1U,
            1, 1) threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
        [compute endEncoding];
        submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0U;
        [command commit];
        [command waitUntilCompleted];
        if (trace_wait)
            sixel_gpu_metal_trace_wait(command, "delaunay.float32",
                submitted, sixel_gpu_metal_host_tick());
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 Delaunay command failed.");
            goto end;
        }
        if (rebuild) {
            memcpy(delaunay_f32_palette, palette, palette_bytes);
            delaunay_f32_colors = colors;
        }
        repair_count = *counter;
        indexes = [delaunay_f32_result contents];
        if (repair_count > delaunay_f32_repair_limit) {
            for (i = 0; i < count; ++i) {
                repaired = delaunay_f32_exact(pixels + 3U * i, palette, colors);
                if (i < direct_count)
                    dest[i] = repaired;
                else
                    indexes[i - direct_count] = repaired;
            }
        } else {
            repairs = [delaunay_f32_repairs contents];
            for (k = 0; k < repair_count; ++k) {
                i = repairs[k];
                repaired = delaunay_f32_exact(pixels + 3U * i, palette, colors);
                if (i < direct_count)
                    dest[i] = repaired;
                else
                    indexes[i - direct_count] = repaired;
            }
        }
        if (direct_count < count)
            memcpy(dest + direct_count, indexes, count - direct_count);
        if (sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr, "LSXGPU2|consumer=palette-apply|"
                "kernel=sixel_gpu_palette_rgbf32_delaunay|pixels=%"
                SIXEL_PRI_SIZE "|cpu_rechecks=%u|rebuild=%d|native_input=%d"
                "|upload_bytes=%" SIXEL_PRI_SIZE
                "|index_copy_bytes=%" SIXEL_PRI_SIZE "\n",
                SIXEL_PRINTF_SIZE(count), repair_count, rebuild, native_input,
                SIXEL_PRINTF_SIZE(upload),
                SIXEL_PRINTF_SIZE(count - direct_count));
        }
        status = SIXEL_OK;
    end:
        [direct release];
        [prefix release];
        (void)pthread_mutex_unlock(&delaunay_f32_lock);
    }
    return status;
}

static void
delaunay_f32_ref(sixel_gpu_point_lookup_rgbf32_interface_t *self)
{
    (void)self;
}

static SIXELSTATUS
delaunay_f32_describe(sixel_gpu_point_lookup_rgbf32_interface_t const *self,
    int colors, sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    (void)self;
    if (view == NULL || colors < 1 || colors > SIXEL_PALETTE_MAX)
        return SIXEL_BAD_ARGUMENT;
    memset(view, 0, sizeof(*view));
    view->logical_name = "delaunay";
    view->chunks = delaunay_f32_dither_source;
    view->chunk_count = sizeof(delaunay_f32_dither_source) /
        sizeof(*delaunay_f32_dither_source);
    view->build_entry = "delaunay_f32_build_voxels";
    view->build_threads = 128U;
    view->build_groups = colors <= 32 ? 32U : 256U;
    /* Reserve the header, the range flag and dense neighbor rows. */
    view->workspace_size =
        ((size_t)view->build_groups * view->build_threads + 1U) *
        10U * sizeof(uint32_t);
    return SIXEL_OK;
}

static sixel_gpu_point_lookup_rgbf32_vtbl_t const delaunay_f32_vtbl = {
    delaunay_f32_ref, delaunay_f32_ref, delaunay_f32_map,
    delaunay_f32_describe
};

static sixel_gpu_point_lookup_rgbf32_interface_t delaunay_f32_instance = {
    &delaunay_f32_vtbl
};

SIXELSTATUS
sixel_lookup_policy_delaunay_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = &delaunay_f32_instance;
    return SIXEL_OK;
}
#endif
