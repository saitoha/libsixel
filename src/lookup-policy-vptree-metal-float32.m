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
#include "lookup-policy-vptree-metal-float32.h"
#include "loader-common.h"

enum { vptree_f32_repair_limit = 4096 };

typedef struct vptree_f32_params {
    uint32_t count, colors, input_tail, output_tail;
} vptree_f32_params_t;

/* Serialize the component's scratch buffers and last completed palette. */
static pthread_mutex_t vptree_f32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> vptree_f32_device;
static id<MTLCommandQueue> vptree_f32_queue;
static id<MTLComputePipelineState> vptree_f32_pipeline;
static id<MTLComputePipelineState> vptree_f32_builder;
static id<MTLBuffer> vptree_f32_workspace;
static id<MTLBuffer> vptree_f32_upload, vptree_f32_result;
static id<MTLBuffer> vptree_f32_counter, vptree_f32_repairs;
static float vptree_f32_palette[3 * SIXEL_PALETTE_MAX];
static int vptree_f32_colors;

static char const *const vptree_f32_source[] = {
#include <generated-metal/lookup-policy-vptree-metal-float32-shader.inc.h>
    NULL
};

static char const *const vptree_f32_lookup_source[] = {
    "#define VPTREE_FP32_LOOKUP_PROGRAM 1\n",
#include <generated-metal/lookup-policy-vptree-metal-float32-shader.inc.h>
};

static void
vptree_f32_geometry(unsigned int colors, size_t *bytes, unsigned int *groups)
{
    unsigned int stride, edge, seeds;

    stride = (colors + 3U) & ~3U;
    edge = colors <= 32U ? 8U : 16U;
    seeds = edge * edge * edge;
    *bytes = (size_t)colors * stride *
        (sizeof(uint32_t) + 3U * sizeof(float)) + seeds + sizeof(uint32_t);
    *groups = colors + seeds / 256U;
}

static int
vptree_f32_prepare(int report)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    size_t i;

    if (vptree_f32_pipeline != nil) return 1;
    if (vptree_f32_device == nil)
        vptree_f32_device = MTLCreateSystemDefaultDevice();
    if (vptree_f32_queue == nil)
        vptree_f32_queue = [vptree_f32_device newCommandQueue];
    if (vptree_f32_queue == nil) {
        if (report)
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 VP-tree queue unavailable.");
        return 0;
    }
    source = [NSMutableString string];
    for (i = 0; vptree_f32_source[i] != NULL; ++i)
        [source appendString:@(vptree_f32_source[i])];
    options = [MTLCompileOptions new];
    /* The distance rounding bounds require safe math. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [vptree_f32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    function = [library newFunctionWithName:
        @"sixel_gpu_palette_rgbf32_vptree"];
    if (function != nil)
        vptree_f32_pipeline = [vptree_f32_device
            newComputePipelineStateWithFunction:function error:&error];
    [function release];
    function = [library newFunctionWithName:@"vptree_f32_build"];
    if (function != nil)
        vptree_f32_builder = [vptree_f32_device
            newComputePipelineStateWithFunction:function error:&error];
    [function release];
    [library release];
    if ([vptree_f32_builder maxTotalThreadsPerThreadgroup] < 256U) {
        [vptree_f32_pipeline release];
        [vptree_f32_builder release];
        vptree_f32_pipeline = vptree_f32_builder = nil;
    } else if (vptree_f32_pipeline == nil) {
        [vptree_f32_builder release];
        vptree_f32_builder = nil;
    }
    if (vptree_f32_pipeline == nil && report)
        sixel_helper_set_additional_message(error == nil
            ? "GPU palette apply: Metal FP32 VP-tree unavailable."
            : [[error localizedDescription] UTF8String]);
    return vptree_f32_pipeline != nil;
}

void
sixel_lookup_policy_vptree_metal_float32_prepare_async(void)
{
    static dispatch_once_t submitted;

    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    (void)pthread_mutex_lock(&vptree_f32_lock);
                    (void)vptree_f32_prepare(0);
                    (void)pthread_mutex_unlock(&vptree_f32_lock);
                }
            });
    });
}

static int
vptree_f32_reserve(id<MTLBuffer> *slot, size_t length)
{
    id<MTLBuffer> replacement;

    if ([*slot length] >= length) return 1;
    replacement = [vptree_f32_device newBufferWithLength:length
        options:MTLResourceStorageModeShared];
    if (replacement == nil) return 0;
    [*slot release];
    *slot = replacement;
    return 1;
}

/* Reproduce the CPU gamma RGB distance for overlapping FP32 scores. */
static sixel_index_t
vptree_f32_exact(float const *query, float const *palette, int colors)
{
    double minimum, r, g, b, distance;
    int i, best;

    minimum = INFINITY;
    best = 0;
    for (i = 0; i < colors; ++i) {
        r = (double)query[0] - palette[3 * i];
        g = (double)query[1] - palette[3 * i + 1];
        b = (double)query[2] - palette[3 * i + 2];
        distance = (r * r + g * g) + b * b;
        if (distance < minimum) {
            minimum = distance;
            best = i;
        }
    }
    return (sixel_index_t)best;
}

static SIXELSTATUS
vptree_f32_map(sixel_gpu_point_lookup_rgbf32_interface_t *self,
    float const *pixels, size_t count, float const *palette, int colors,
    sixel_index_t *dest, int scratch, void *metal_input)
{
    vptree_f32_params_t p;
    SIXELSTATUS status;
    id<MTLBuffer> prefix, input, tail, direct, output, output_tail;
    id<MTLBuffer> workspace;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger group;
    uint64_t submitted;
    size_t bytes, borrowed, upload, direct_count, i, k, palette_bytes;
    size_t workspace_bytes;
    unsigned int build_groups;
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
                "GPU VP-tree needs palette coordinates within [0, 1].");
            return SIXEL_FEATURE_ERROR;
        }
    }
    p.count = (uint32_t)count;
    p.colors = (uint32_t)colors;
    p.input_tail = p.output_tail = p.count;
    vptree_f32_geometry(p.colors, &workspace_bytes, &build_groups);
    bytes = count * 3U * sizeof(float);
    palette_bytes = (size_t)colors * 3U * sizeof(float);
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    prefix = direct = nil;
    direct_count = 0;
    status = SIXEL_RUNTIME_ERROR;
    (void)pthread_mutex_lock(&vptree_f32_lock);
    @autoreleasepool {
        if (!vptree_f32_prepare(1)) {
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }
        if (bytes > [vptree_f32_device maxBufferLength]) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        prefix = (id<MTLBuffer>)metal_input;
        native_input = prefix != nil &&
            [prefix device] == vptree_f32_device &&
            [prefix contents] == pixels && [prefix length] >= bytes;
        if (native_input) {
            [prefix retain];
            borrowed = bytes;
        } else {
            prefix = sixel_gpu_metal_borrow_pages(vptree_f32_device, pixels,
                bytes, 3U * sizeof(float), &borrowed);
        }
        upload = bytes - borrowed;
        if (scratch) {
            direct = sixel_gpu_metal_borrow_pages(vptree_f32_device, dest,
                count, sizeof(*dest), &direct_count);
        }
        if (!vptree_f32_reserve(&vptree_f32_upload, upload) ||
            !vptree_f32_reserve(&vptree_f32_result,
                count - direct_count) ||
            !vptree_f32_reserve(&vptree_f32_counter, sizeof(*counter)) ||
            !vptree_f32_reserve(&vptree_f32_repairs,
                vptree_f32_repair_limit * sizeof(*repairs))) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        input = prefix == nil ? vptree_f32_upload : prefix;
        tail = input;
        if (upload != 0U) {
            memcpy([vptree_f32_upload contents],
                   (unsigned char const *)pixels + borrowed, upload);
            if (prefix != nil) {
                p.input_tail = (uint32_t)(borrowed / (3U * sizeof(float)));
                tail = vptree_f32_upload;
            }
        }
        output = direct == nil ? vptree_f32_result : direct;
        output_tail = count == direct_count ? output : vptree_f32_result;
        if (direct != nil) p.output_tail = (uint32_t)direct_count;
        counter = [vptree_f32_counter contents];
        *counter = 0;
        rebuild = vptree_f32_colors != colors ||
                  memcmp(vptree_f32_palette, palette, palette_bytes) != 0;
        if ([vptree_f32_workspace length] < workspace_bytes) {
            workspace = [vptree_f32_device
                newBufferWithLength:workspace_bytes
                options:MTLResourceStorageModePrivate];
            if (workspace == nil) {
                status = SIXEL_BAD_ALLOCATION;
                goto end;
            }
            [vptree_f32_workspace release];
            vptree_f32_workspace = workspace;
            rebuild = 1;
        }
        command = [vptree_f32_queue commandBuffer];
        if (rebuild) {
            /* Publish the palette key only after its builder finishes. */
            vptree_f32_colors = 0;
            compute = [command computeCommandEncoder];
            if (compute == nil) goto end;
            [compute setComputePipelineState:vptree_f32_builder];
            [compute setBytes:palette length:palette_bytes atIndex:0];
            [compute setBytes:&p length:2U * sizeof(uint32_t) atIndex:1];
            [compute setBuffer:vptree_f32_workspace offset:0 atIndex:2];
            [compute dispatchThreadgroups:
                MTLSizeMake(build_groups, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
            [compute endEncoding];
        }
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        [compute setComputePipelineState:vptree_f32_pipeline];
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:tail offset:0 atIndex:1];
        [compute setBuffer:output offset:0 atIndex:2];
        [compute setBuffer:output_tail offset:0 atIndex:3];
        [compute setBytes:palette length:palette_bytes atIndex:4];
        [compute setBuffer:vptree_f32_workspace offset:0 atIndex:5];
        [compute setBytes:&p length:sizeof(p) atIndex:7];
        [compute setBuffer:vptree_f32_counter offset:0 atIndex:8];
        [compute setBuffer:vptree_f32_repairs offset:0 atIndex:9];
        group = [vptree_f32_pipeline threadExecutionWidth] * 4U;
        if (group > [vptree_f32_pipeline maxTotalThreadsPerThreadgroup])
            group = [vptree_f32_pipeline threadExecutionWidth];
        [compute dispatchThreadgroups:MTLSizeMake((count - 1U) / group + 1U,
            1, 1) threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
        [compute endEncoding];
        submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0U;
        [command commit];
        [command waitUntilCompleted];
        if (trace_wait)
            sixel_gpu_metal_trace_wait(command, "vptree.float32",
                submitted, sixel_gpu_metal_host_tick());
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 VP-tree command failed.");
            goto end;
        }
        if (rebuild) {
            memcpy(vptree_f32_palette, palette, palette_bytes);
            vptree_f32_colors = colors;
        }
        repair_count = *counter;
        indexes = [vptree_f32_result contents];
        if (repair_count > vptree_f32_repair_limit) {
            for (i = 0; i < count; ++i)
                dest[i] = vptree_f32_exact(pixels + 3U * i, palette,
                    colors);
        } else {
            repairs = [vptree_f32_repairs contents];
            for (k = 0; k < repair_count; ++k) {
                i = repairs[k];
                repaired = vptree_f32_exact(pixels + 3U * i, palette,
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
                "kernel=sixel_gpu_palette_rgbf32_vptree|pixels=%"
                SIXEL_PRI_SIZE "|cpu_rechecks=%u|rebuild=%d|native_input=%d"
                "|upload_bytes=%" SIXEL_PRI_SIZE "\n",
                SIXEL_PRINTF_SIZE(count), repair_count, rebuild, native_input,
                SIXEL_PRINTF_SIZE(upload));
        }
        status = SIXEL_OK;
    end:
        [direct release];
        [prefix release];
        (void)pthread_mutex_unlock(&vptree_f32_lock);
    }
    return status;
}

static void
vptree_f32_ref(sixel_gpu_point_lookup_rgbf32_interface_t *self)
{
    (void)self;
}

static SIXELSTATUS
vptree_f32_describe(sixel_gpu_point_lookup_rgbf32_interface_t const *self,
    int colors, sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    (void)self;
    if (view == NULL || colors < 1 || colors > SIXEL_PALETTE_MAX)
        return SIXEL_BAD_ARGUMENT;
    memset(view, 0, sizeof(*view));
    view->logical_name = "vptree";
    view->chunks = vptree_f32_lookup_source;
    view->chunk_count = sizeof(vptree_f32_lookup_source) /
        sizeof(*vptree_f32_lookup_source);
    view->build_threads = 256U;
    view->build_entry = "vptree_f32_build";
    vptree_f32_geometry((unsigned int)colors, &view->workspace_size,
                         &view->build_groups);
    return SIXEL_OK;
}

static sixel_gpu_point_lookup_rgbf32_vtbl_t const vptree_f32_vtbl = {
    vptree_f32_ref, vptree_f32_ref, vptree_f32_map,
    vptree_f32_describe
};

static sixel_gpu_point_lookup_rgbf32_interface_t vptree_f32_instance = {
    &vptree_f32_vtbl
};

SIXELSTATUS
sixel_lookup_policy_vptree_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = &vptree_f32_instance;
    return SIXEL_OK;
}
#endif
