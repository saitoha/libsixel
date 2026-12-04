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
#include <stdlib.h>
#include <string.h>

#include "compat_stub.h"
#include "gpu-palette.h"
#include "gpu-runtime-metal.h"
#include "lookup-policy-eytzinger-metal-float32.h"
#include "loader-common.h"

enum {
    eytzinger_f32_rank_steps = 3 * 256 + 1,
    eytzinger_f32_repair_limit = 4096,
    eytzinger_f32_workspace_size = 5904
};

typedef struct eytzinger_f32_entry {
    double key;
    int index;
} eytzinger_f32_entry_t;

typedef struct eytzinger_f32_params {
    uint32_t count, colors, input_tail, output_tail;
} eytzinger_f32_params_t;

/* Serialize the component's scratch buffers and last completed palette. */
static pthread_mutex_t eytzinger_f32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> eytzinger_f32_device;
static id<MTLCommandQueue> eytzinger_f32_queue;
static id<MTLComputePipelineState> eytzinger_f32_pipeline;
static id<MTLBuffer> eytzinger_f32_upload, eytzinger_f32_result;
static id<MTLBuffer> eytzinger_f32_counter, eytzinger_f32_repairs;
static float eytzinger_f32_palette[3 * SIXEL_PALETTE_MAX];
static float eytzinger_f32_sorted[4 * SIXEL_PALETTE_MAX];
static uint16_t eytzinger_f32_ranks[eytzinger_f32_rank_steps];
static uint8_t eytzinger_f32_indexes[SIXEL_PALETTE_MAX];
static int eytzinger_f32_order[SIXEL_PALETTE_MAX];
static int eytzinger_f32_colors;

static char const *const eytzinger_f32_source[] = {
#include <generated-metal/lookup-policy-eytzinger-metal-float32-shader.inc.h>
    NULL
};

static char const *const eytzinger_f32_lookup_source[] = {
    "#define EYTZINGER_FP32_LOOKUP_PROGRAM 1\n",
#include <generated-metal/lookup-policy-eytzinger-metal-float32-shader.inc.h>
};

static int
eytzinger_f32_prepare(int report)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    size_t i;

    if (eytzinger_f32_pipeline != nil) return 1;
    if (eytzinger_f32_device == nil)
        eytzinger_f32_device = MTLCreateSystemDefaultDevice();
    if (eytzinger_f32_queue == nil)
        eytzinger_f32_queue = [eytzinger_f32_device newCommandQueue];
    if (eytzinger_f32_queue == nil) {
        if (report)
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 Eytzinger queue unavailable.");
        return 0;
    }
    source = [NSMutableString string];
    for (i = 0; eytzinger_f32_source[i] != NULL; ++i)
        [source appendString:@(eytzinger_f32_source[i])];
    options = [MTLCompileOptions new];
    /* The projection and distance error bounds require safe math. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [eytzinger_f32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    function = [library newFunctionWithName:
        @"sixel_gpu_palette_rgbf32_eytzinger"];
    if (function != nil)
        eytzinger_f32_pipeline = [eytzinger_f32_device
            newComputePipelineStateWithFunction:function error:&error];
    [function release];
    [library release];
    if (eytzinger_f32_pipeline == nil && report)
        sixel_helper_set_additional_message(error == nil
            ? "GPU palette apply: Metal FP32 Eytzinger unavailable."
            : [[error localizedDescription] UTF8String]);
    return eytzinger_f32_pipeline != nil;
}

void
sixel_lookup_policy_eytzinger_metal_float32_prepare_async(void)
{
    static dispatch_once_t submitted;

    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    (void)pthread_mutex_lock(&eytzinger_f32_lock);
                    (void)eytzinger_f32_prepare(0);
                    (void)pthread_mutex_unlock(&eytzinger_f32_lock);
                }
            });
    });
}

static int
eytzinger_f32_reserve(id<MTLBuffer> *slot, size_t length)
{
    id<MTLBuffer> replacement;

    if ([*slot length] >= length) return 1;
    replacement = [eytzinger_f32_device newBufferWithLength:length
        options:MTLResourceStorageModeShared];
    if (replacement == nil) return 0;
    [*slot release];
    *slot = replacement;
    return 1;
}

static double
eytzinger_f32_project(float const *color)
{
    double weight;

    /* Match CPU gamma RGB projection arithmetic for exact tie repair. */
    weight = 1.0f / sqrtf(3.0f);
    return (weight * color[0] + weight * color[1]) + weight * color[2];
}

static int
eytzinger_f32_compare(void const *left, void const *right)
{
    eytzinger_f32_entry_t const *a, *b;

    a = left;
    b = right;
    return (a->key > b->key) - (a->key < b->key);
}

static void
eytzinger_f32_sort(float const *palette, eytzinger_f32_entry_t *entries,
    int colors)
{
    int i;

    for (i = 0; i < colors; ++i) {
        entries[i].key = eytzinger_f32_project(palette + 3 * i);
        entries[i].index = i;
    }
    qsort(entries, (size_t)colors, sizeof(*entries), eytzinger_f32_compare);
}

static void
eytzinger_f32_prepare_repair(float const *palette, int *order, int colors)
{
    eytzinger_f32_entry_t entries[SIXEL_PALETTE_MAX];
    int i;

    /* Positional components supply their own order storage. */
    eytzinger_f32_sort(palette, entries, colors);
    for (i = 0; i < colors; ++i) order[i] = entries[i].index;
}

static void
eytzinger_f32_build(float const *palette, int colors)
{
    eytzinger_f32_entry_t entries[SIXEL_PALETTE_MAX];
    double weight;
    int i, index, rank;

    weight = 1.0f / sqrtf(3.0f);
    eytzinger_f32_sort(palette, entries, colors);
    for (i = 0; i < colors; ++i) {
        index = entries[i].index;
        eytzinger_f32_order[i] = index;
        memcpy(eytzinger_f32_sorted + 4 * i, palette + 3 * index,
               3 * sizeof(float));
        eytzinger_f32_sorted[4 * i + 3] =
            (float)(entries[i].key / weight);
        eytzinger_f32_indexes[i] = (uint8_t)index;
    }
    /* Initialize the final partial vector before uploading it. */
    while (i % 4 != 0) {
        memset(eytzinger_f32_sorted + 4 * i, 0, 4 * sizeof(float));
        ++i;
    }
    /* The seed is approximate. Monotonic bounds visit any closer rank. */
    rank = 0;
    for (i = 0; i < eytzinger_f32_rank_steps; ++i) {
        while (rank + 1 < colors &&
               eytzinger_f32_sorted[4 * rank + 3] < (float)i / 256.0f)
            ++rank;
        eytzinger_f32_ranks[i] = (uint16_t)rank;
    }
    memcpy(eytzinger_f32_palette, palette, (size_t)colors * 3U * sizeof(float));
    eytzinger_f32_colors = colors;
}

static double
eytzinger_f32_distance(float const *query, float const *color)
{
    double r, g, b;

    r = (double)query[0] - color[0];
    g = (double)query[1] - color[1];
    b = (double)query[2] - color[2];
    r *= r;
    g *= g;
    b *= b;
    return (r + g) + b;
}

static sixel_index_t
eytzinger_f32_exact(float const *query, float const *palette,
    int const *order, int colors)
{
    double key, distance, best;
    int low, high, mid, left, right, winner;

    key = eytzinger_f32_project(query);
    low = 0;
    high = colors - 1;
    while (low < high) {
        mid = low + (high - low) / 2;
        if (key <= eytzinger_f32_project(palette + 3 * order[mid]))
            high = mid;
        else
            low = mid + 1;
    }
    winner = low;
    best = eytzinger_f32_distance(query, palette + 3 * order[winner]);
    /* Visit on both sides in CPU order. Strict updates preserve its ties. */
    left = low - 1;
    right = low + 1;
    while (left >= 0 || right < colors) {
        if (left >= 0) {
            distance = eytzinger_f32_distance(query,
                palette + 3 * order[left]);
            if (distance < best) {
                best = distance;
                winner = left;
            }
            --left;
        }
        if (right < colors) {
            distance = eytzinger_f32_distance(query,
                palette + 3 * order[right]);
            if (distance < best) {
                best = distance;
                winner = right;
            }
            ++right;
        }
    }
    return (sixel_index_t)order[winner];
}

static SIXELSTATUS
eytzinger_f32_map(sixel_gpu_point_lookup_rgbf32_interface_t *self,
    float const *pixels, size_t count, float const *palette, int colors,
    sixel_index_t *dest, int scratch, void *metal_input)
{
    eytzinger_f32_params_t p;
    SIXELSTATUS status;
    id<MTLBuffer> prefix, input, tail, direct, output, output_tail;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger group;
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
                "GPU Eytzinger needs palette coordinates within [0, 1].");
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
    (void)pthread_mutex_lock(&eytzinger_f32_lock);
    @autoreleasepool {
        if (!eytzinger_f32_prepare(1)) {
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }
        if (bytes > [eytzinger_f32_device maxBufferLength]) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        prefix = (id<MTLBuffer>)metal_input;
        native_input = prefix != nil &&
            [prefix device] == eytzinger_f32_device &&
            [prefix contents] == pixels && [prefix length] >= bytes;
        if (native_input) {
            [prefix retain];
            borrowed = bytes;
        } else {
            prefix = sixel_gpu_metal_borrow_pages(eytzinger_f32_device, pixels,
                bytes, 3U * sizeof(float), &borrowed);
        }
        upload = bytes - borrowed;
        if (scratch) {
            direct = sixel_gpu_metal_borrow_pages(eytzinger_f32_device, dest,
                count, sizeof(*dest), &direct_count);
        }
        if (!eytzinger_f32_reserve(&eytzinger_f32_upload, upload) ||
            !eytzinger_f32_reserve(&eytzinger_f32_result,
                count - direct_count) ||
            !eytzinger_f32_reserve(&eytzinger_f32_counter, sizeof(*counter)) ||
            !eytzinger_f32_reserve(&eytzinger_f32_repairs,
                eytzinger_f32_repair_limit * sizeof(*repairs))) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        input = prefix == nil ? eytzinger_f32_upload : prefix;
        tail = input;
        if (upload != 0U) {
            memcpy([eytzinger_f32_upload contents],
                   (unsigned char const *)pixels + borrowed, upload);
            if (prefix != nil) {
                p.input_tail = (uint32_t)(borrowed / (3U * sizeof(float)));
                tail = eytzinger_f32_upload;
            }
        }
        output = direct == nil ? eytzinger_f32_result : direct;
        output_tail = count == direct_count ? output : eytzinger_f32_result;
        if (direct != nil) p.output_tail = (uint32_t)direct_count;
        counter = [eytzinger_f32_counter contents];
        *counter = 0;
        rebuild = eytzinger_f32_colors != colors ||
                  memcmp(eytzinger_f32_palette, palette, palette_bytes) != 0;
        if (rebuild) eytzinger_f32_build(palette, colors);
        command = [eytzinger_f32_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        [compute setComputePipelineState:eytzinger_f32_pipeline];
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:tail offset:0 atIndex:1];
        [compute setBuffer:output offset:0 atIndex:2];
        [compute setBuffer:output_tail offset:0 atIndex:3];
        [compute setBytes:eytzinger_f32_sorted length:((size_t)colors + 3U) /
            4U * 16U * sizeof(float) atIndex:4];
        [compute setBytes:eytzinger_f32_ranks length:sizeof(eytzinger_f32_ranks)
            atIndex:5];
        [compute setBytes:eytzinger_f32_indexes length:(size_t)colors
            atIndex:6];
        [compute setBytes:&p length:sizeof(p) atIndex:7];
        [compute setBuffer:eytzinger_f32_counter offset:0 atIndex:8];
        [compute setBuffer:eytzinger_f32_repairs offset:0 atIndex:9];
        group = [eytzinger_f32_pipeline threadExecutionWidth] * 4U;
        if (group > [eytzinger_f32_pipeline maxTotalThreadsPerThreadgroup])
            group = [eytzinger_f32_pipeline threadExecutionWidth];
        [compute dispatchThreadgroups:MTLSizeMake((count - 1U) / group + 1U,
            1, 1) threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
        [compute endEncoding];
        submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0U;
        [command commit];
        [command waitUntilCompleted];
        if (trace_wait)
            sixel_gpu_metal_trace_wait(command, "eytzinger.float32",
                submitted, sixel_gpu_metal_host_tick());
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 Eytzinger command failed.");
            goto end;
        }
        repair_count = *counter;
        indexes = [eytzinger_f32_result contents];
        if (repair_count > eytzinger_f32_repair_limit) {
            for (i = 0; i < count; ++i)
                dest[i] = eytzinger_f32_exact(pixels + 3U * i, palette,
                    eytzinger_f32_order, colors);
        } else {
            repairs = [eytzinger_f32_repairs contents];
            for (k = 0; k < repair_count; ++k) {
                i = repairs[k];
                repaired = eytzinger_f32_exact(pixels + 3U * i, palette,
                    eytzinger_f32_order, colors);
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
                "kernel=sixel_gpu_palette_rgbf32_eytzinger|pixels=%"
                SIXEL_PRI_SIZE "|cpu_rechecks=%u|rebuild=%d|native_input=%d"
                "|upload_bytes=%" SIXEL_PRI_SIZE "\n",
                SIXEL_PRINTF_SIZE(count), repair_count, rebuild, native_input,
                SIXEL_PRINTF_SIZE(upload));
        }
        status = SIXEL_OK;
    end:
        [direct release];
        [prefix release];
        (void)pthread_mutex_unlock(&eytzinger_f32_lock);
    }
    return status;
}

static void
eytzinger_f32_ref(sixel_gpu_point_lookup_rgbf32_interface_t *self)
{
    (void)self;
}

static SIXELSTATUS
eytzinger_f32_describe(sixel_gpu_point_lookup_rgbf32_interface_t const *self,
    int colors, sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    (void)self;
    if (view == NULL || colors < 1 || colors > SIXEL_PALETTE_MAX)
        return SIXEL_BAD_ARGUMENT;
    memset(view, 0, sizeof(*view));
    view->logical_name = "eytzinger";
    view->chunks = eytzinger_f32_lookup_source;
    view->chunk_count = sizeof(eytzinger_f32_lookup_source) /
        sizeof(*eytzinger_f32_lookup_source);
    view->build_groups = 1U;
    view->build_threads = 256U;
    view->workspace_size = eytzinger_f32_workspace_size;
    view->build_entry = "eytzinger_float32_build_lookup";
    view->prepare_repair = eytzinger_f32_prepare_repair;
    view->repair_index = eytzinger_f32_exact;
    return SIXEL_OK;
}

static sixel_gpu_point_lookup_rgbf32_vtbl_t const eytzinger_f32_vtbl = {
    eytzinger_f32_ref, eytzinger_f32_ref, eytzinger_f32_map,
    eytzinger_f32_describe
};

static sixel_gpu_point_lookup_rgbf32_interface_t eytzinger_f32_instance = {
    &eytzinger_f32_vtbl
};

SIXELSTATUS
sixel_lookup_policy_eytzinger_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = &eytzinger_f32_instance;
    return SIXEL_OK;
}
#endif
