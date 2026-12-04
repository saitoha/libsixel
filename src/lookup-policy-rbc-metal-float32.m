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
#include "lookup-policy-rbc-metal-float32.h"
#include "loader-common.h"

enum { rbc_f32_repair_limit = 4096 };

typedef struct rbc_f32_params {
    uint32_t count, colors, input_tail, output_tail;
} rbc_f32_params_t;

/* Serialize the component's scratch buffers and last completed palette. */
static pthread_mutex_t rbc_f32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> rbc_f32_device;
static id<MTLCommandQueue> rbc_f32_queue;
static id<MTLComputePipelineState> rbc_f32_pipeline;
static id<MTLComputePipelineState> rbc_f32_builder, rbc_f32_seed;
static id<MTLBuffer> rbc_f32_workspace;
static id<MTLBuffer> rbc_f32_upload, rbc_f32_result;
static id<MTLBuffer> rbc_f32_counter, rbc_f32_repairs;
static float rbc_f32_palette[3 * SIXEL_PALETTE_MAX];
static int rbc_f32_colors;

static char const *const rbc_f32_source[] = {
#include <generated-metal/lookup-policy-rbc-metal-float32-shader.inc.h>
    NULL
};

static char const *const rbc_f32_lookup_source[] = {
    "#define RBC_FLOAT32_LOOKUP_PROGRAM 1\n",
#include <generated-metal/lookup-policy-rbc-metal-float32-shader.inc.h>
};

/* Match RbcFloat32Table, including the two per-cell arrays. */
enum {
    rbc_f32_cover_bytes = 16 * 256 * 16 + 16 * 7 * 4,
    rbc_f32_workspace_bytes = rbc_f32_cover_bytes + 4096 * 12 + 16,
    rbc_f32_dither_bytes = rbc_f32_cover_bytes + 32768 * 12 + 16
};

static int
rbc_f32_prepare(int report)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    size_t i;

    if (rbc_f32_pipeline != nil) return 1;
    if (rbc_f32_device == nil)
        rbc_f32_device = MTLCreateSystemDefaultDevice();
    if (rbc_f32_queue == nil)
        rbc_f32_queue = [rbc_f32_device newCommandQueue];
    if (rbc_f32_queue == nil) {
        if (report)
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 RBC queue unavailable.");
        return 0;
    }
    source = [NSMutableString string];
    for (i = 0; rbc_f32_source[i] != NULL; ++i)
        [source appendString:@(rbc_f32_source[i])];
    options = [MTLCompileOptions new];
    /* The distance rounding bounds require safe math. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [rbc_f32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    function = [library newFunctionWithName:
        @"sixel_gpu_palette_rgbf32_rbc"];
    if (function != nil)
        rbc_f32_pipeline = [rbc_f32_device
            newComputePipelineStateWithFunction:function error:&error];
    [function release];
    function = [library newFunctionWithName:@"rbc_f32_build"];
    if (function != nil)
        rbc_f32_builder = [rbc_f32_device
            newComputePipelineStateWithFunction:function error:&error];
    [function release];
    function = [library newFunctionWithName:@"rbc_f32_seed"];
    if (function != nil)
        rbc_f32_seed = [rbc_f32_device
            newComputePipelineStateWithFunction:function error:&error];
    [function release];
    [library release];
    if ([rbc_f32_builder maxTotalThreadsPerThreadgroup] < 256U ||
            rbc_f32_seed == nil || rbc_f32_pipeline == nil) {
        [rbc_f32_pipeline release];
        [rbc_f32_builder release];
        [rbc_f32_seed release];
        rbc_f32_pipeline = rbc_f32_builder = rbc_f32_seed = nil;
    }
    if (rbc_f32_pipeline == nil && report)
        sixel_helper_set_additional_message(error == nil
            ? "GPU palette apply: Metal FP32 RBC unavailable."
            : [[error localizedDescription] UTF8String]);
    return rbc_f32_pipeline != nil;
}

void
sixel_lookup_policy_rbc_metal_float32_prepare_async(void)
{
    static dispatch_once_t submitted;

    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    (void)pthread_mutex_lock(&rbc_f32_lock);
                    (void)rbc_f32_prepare(0);
                    (void)pthread_mutex_unlock(&rbc_f32_lock);
                }
            });
    });
}

static int
rbc_f32_reserve(id<MTLBuffer> *slot, size_t length)
{
    id<MTLBuffer> replacement;

    if ([*slot length] >= length) return 1;
    replacement = [rbc_f32_device newBufferWithLength:length
        options:MTLResourceStorageModeShared];
    if (replacement == nil) return 0;
    [*slot release];
    *slot = replacement;
    return 1;
}

/* Resolve ambiguous GPU distances in the CPU policy's cluster order.
 * The double-precision cover is only needed when at least one query asks
 * for repair. FP32 cluster assignment may change the GPU pruning geometry,
 * but the GPU returns a register only when the winner is unique. */
typedef struct rbc_f32_exact_cover {
    double radius[16];
    int offsets[17];
    unsigned char members[SIXEL_PALETTE_MAX];
    int groups;
} rbc_f32_exact_cover_t;

static double
rbc_f32_distance(float const *a, float const *b)
{
    double r, g, blue;

    r = (double)a[0] - b[0];
    g = (double)a[1] - b[1];
    blue = (double)a[2] - b[2];
    return (r * r + g * g) + blue * blue;
}

static void
rbc_f32_prepare_exact(rbc_f32_exact_cover_t *cover, float const *palette,
    int colors)
{
    double distance, minimum, radius;
    unsigned char owners[SIXEL_PALETTE_MAX];
    int cursor[16];
    int i, j, owner;

    cover->groups = colors < 16 ? colors : 16;
    memset(cover->radius, 0, sizeof(cover->radius));
    memset(cover->offsets, 0, sizeof(cover->offsets));
    for (i = 0; i < colors; ++i) {
        minimum = INFINITY;
        owner = 0;
        for (j = 0; j < cover->groups; ++j) {
            distance = rbc_f32_distance(palette + 3 * i,
                palette + 3 * (j * colors / cover->groups));
            if (distance < minimum) {
                minimum = distance;
                owner = j;
            }
        }
        owners[i] = (unsigned char)owner;
        ++cover->offsets[owner + 1];
        radius = sqrt(minimum);
        if (cover->radius[owner] < radius) cover->radius[owner] = radius;
    }
    for (j = 0; j < cover->groups; ++j) {
        cover->offsets[j + 1] += cover->offsets[j];
        cursor[j] = cover->offsets[j];
    }
    /* Preserve ascending register order within each cluster. */
    for (i = 0; i < colors; ++i) {
        owner = owners[i];
        cover->members[cursor[owner]++] = (unsigned char)i;
    }
}

static sixel_index_t
rbc_f32_exact(rbc_f32_exact_cover_t const *cover, float const *query,
    float const *palette, int colors)
{
    double minimum, distance, lower;
    int i, j, index, best;

    minimum = INFINITY;
    best = 0;
    for (j = 0; j < cover->groups; ++j) {
        lower = sqrt(rbc_f32_distance(query,
            palette + 3 * (j * colors / cover->groups))) - cover->radius[j];
        if (lower > 0.0 && lower * lower >= minimum) continue;
        for (i = cover->offsets[j]; i < cover->offsets[j + 1]; ++i) {
            index = cover->members[i];
            distance = rbc_f32_distance(query, palette + 3 * index);
            if (distance < minimum) {
                minimum = distance;
                best = index;
            }
        }
    }
    return (sixel_index_t)best;
}

static SIXELSTATUS
rbc_f32_map(sixel_gpu_point_lookup_rgbf32_interface_t *self,
    float const *pixels, size_t count, float const *palette, int colors,
    sixel_index_t *dest, int scratch, void *metal_input)
{
    rbc_f32_params_t p;
    rbc_f32_exact_cover_t exact_cover;
    SIXELSTATUS status;
    id<MTLBuffer> prefix, input, tail, direct, output, output_tail;
    id<MTLBuffer> workspace;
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
                "GPU RBC needs palette coordinates within [0, 1].");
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
    (void)pthread_mutex_lock(&rbc_f32_lock);
    @autoreleasepool {
        if (!rbc_f32_prepare(1)) {
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }
        if (bytes > [rbc_f32_device maxBufferLength]) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        prefix = (id<MTLBuffer>)metal_input;
        native_input = prefix != nil &&
            [prefix device] == rbc_f32_device &&
            [prefix contents] == pixels && [prefix length] >= bytes;
        if (native_input) {
            [prefix retain];
            borrowed = bytes;
        } else {
            prefix = sixel_gpu_metal_borrow_pages(rbc_f32_device, pixels,
                bytes, 3U * sizeof(float), &borrowed);
        }
        upload = bytes - borrowed;
        /* A caller's borrowed output must be independent of its input. */
        if (scratch && ((uintptr_t)dest >= (uintptr_t)pixels
                ? (uintptr_t)dest - (uintptr_t)pixels >= bytes
                : (uintptr_t)pixels - (uintptr_t)dest >= count)) {
            direct = sixel_gpu_metal_borrow_pages(rbc_f32_device, dest,
                count, sizeof(*dest), &direct_count);
        }
        if (!rbc_f32_reserve(&rbc_f32_upload, upload) ||
            !rbc_f32_reserve(&rbc_f32_result,
                count - direct_count) ||
            !rbc_f32_reserve(&rbc_f32_counter, sizeof(*counter)) ||
            !rbc_f32_reserve(&rbc_f32_repairs,
                rbc_f32_repair_limit * sizeof(*repairs))) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        input = prefix == nil ? rbc_f32_upload : prefix;
        tail = input;
        if (upload != 0U) {
            memcpy([rbc_f32_upload contents],
                   (unsigned char const *)pixels + borrowed, upload);
            if (prefix != nil) {
                p.input_tail = (uint32_t)(borrowed / (3U * sizeof(float)));
                tail = rbc_f32_upload;
            }
        }
        output = direct == nil ? rbc_f32_result : direct;
        output_tail = count == direct_count ? output : rbc_f32_result;
        if (direct != nil) p.output_tail = (uint32_t)direct_count;
        counter = [rbc_f32_counter contents];
        *counter = 0;
        rebuild = rbc_f32_colors != colors ||
                  memcmp(rbc_f32_palette, palette, palette_bytes) != 0;
        if (rbc_f32_workspace == nil) {
            workspace = [rbc_f32_device
                newBufferWithLength:rbc_f32_workspace_bytes
                options:MTLResourceStorageModePrivate];
            if (workspace == nil) {
                status = SIXEL_BAD_ALLOCATION;
                goto end;
            }
            [rbc_f32_workspace release];
            rbc_f32_workspace = workspace;
            rebuild = 1;
        }
        command = [rbc_f32_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        if (rebuild) {
            /* Publish the palette key only after its builder finishes. */
            rbc_f32_colors = 0;
            [compute setComputePipelineState:rbc_f32_builder];
            [compute setBytes:palette length:palette_bytes atIndex:0];
            [compute setBytes:&p.colors length:sizeof(p.colors) atIndex:1];
            [compute setBuffer:rbc_f32_workspace offset:0 atIndex:2];
            [compute dispatchThreadgroups:
                MTLSizeMake(1, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
            /* The serial encoder orders the table build before its readers. */
            [compute setComputePipelineState:rbc_f32_seed];
            [compute dispatchThreadgroups:
                MTLSizeMake(32, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(128, 1, 1)];
        }
        [compute setComputePipelineState:rbc_f32_pipeline];
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:tail offset:0 atIndex:1];
        [compute setBuffer:output offset:0 atIndex:2];
        [compute setBuffer:output_tail offset:0 atIndex:3];
        [compute setBytes:palette length:palette_bytes atIndex:4];
        [compute setBuffer:rbc_f32_workspace offset:0 atIndex:5];
        [compute setBytes:&p length:sizeof(p) atIndex:7];
        [compute setBuffer:rbc_f32_counter offset:0 atIndex:8];
        [compute setBuffer:rbc_f32_repairs offset:0 atIndex:9];
        group = [rbc_f32_pipeline threadExecutionWidth] * 8U;
        if (group > [rbc_f32_pipeline maxTotalThreadsPerThreadgroup])
            group = [rbc_f32_pipeline threadExecutionWidth];
        [compute dispatchThreadgroups:MTLSizeMake((count - 1U) / group + 1U,
            1, 1) threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
        [compute endEncoding];
        submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0U;
        [command commit];
        [command waitUntilCompleted];
        if (trace_wait)
            sixel_gpu_metal_trace_wait(command, "rbc.float32",
                submitted, sixel_gpu_metal_host_tick());
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 RBC command failed.");
            goto end;
        }
        if (rebuild) {
            memcpy(rbc_f32_palette, palette, palette_bytes);
            rbc_f32_colors = colors;
        }
        repair_count = *counter;
        indexes = [rbc_f32_result contents];
        if (repair_count != 0U) {
            rbc_f32_prepare_exact(&exact_cover, palette, colors);
        }
        if (repair_count > rbc_f32_repair_limit) {
            for (i = 0; i < count; ++i) {
                repaired = rbc_f32_exact(&exact_cover, pixels + 3U * i,
                                          palette, colors);
                if (i < direct_count)
                    dest[i] = repaired;
                else
                    indexes[i - direct_count] = repaired;
            }
        } else {
            repairs = [rbc_f32_repairs contents];
            for (k = 0; k < repair_count; ++k) {
                i = repairs[k];
                repaired = rbc_f32_exact(&exact_cover, pixels + 3U * i,
                                          palette, colors);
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
                "kernel=sixel_gpu_palette_rgbf32_rbc|pixels=%"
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
        (void)pthread_mutex_unlock(&rbc_f32_lock);
    }
    return status;
}

static void
rbc_f32_ref(sixel_gpu_point_lookup_rgbf32_interface_t *self)
{
    (void)self;
}

/* Positional repairs visit the CPU cover's clusters in order. Each
 * cluster contains its original palette registers in ascending order. */
static void
rbc_f32_prepare_repair(float const *palette, int *order, int colors)
{
    rbc_f32_exact_cover_t cover;
    int i;

    rbc_f32_prepare_exact(&cover, palette, colors);
    for (i = 0; i < colors; ++i) order[i] = cover.members[i];
}

static sixel_index_t
rbc_f32_repair_index(float const *query, float const *palette,
    int const *order, int colors)
{
    rbc_f32_exact_cover_t cover;
    double best, distance;
    int i, candidate, index, tied;

    index = tied = 0;
    best = INFINITY;
    for (i = 0; i < colors; ++i) {
        candidate = order[i];
        distance = rbc_f32_distance(query, palette + 3 * candidate);
        if (distance < best) {
            best = distance;
            index = candidate;
            tied = 0;
        } else if (distance == best) {
            tied = 1;
        }
    }
    if (tied) {
        /* Follow the CPU's rounded ball bounds at exact boundaries. */
        rbc_f32_prepare_exact(&cover, palette, colors);
        return rbc_f32_exact(&cover, query, palette, colors);
    }
    return (sixel_index_t)index;
}

static SIXELSTATUS
rbc_f32_describe(sixel_gpu_point_lookup_rgbf32_interface_t const *self,
    int colors, sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    (void)self;
    if (view == NULL || colors < 1 || colors > SIXEL_PALETTE_MAX)
        return SIXEL_BAD_ARGUMENT;
    memset(view, 0, sizeof(*view));
    view->logical_name = "rbc";
    view->chunks = rbc_f32_lookup_source;
    view->chunk_count = sizeof(rbc_f32_lookup_source) /
        sizeof(*rbc_f32_lookup_source);
    view->build_entry = "rbc_f32_build_dither";
    view->build_threads = 256U;
    view->build_groups = colors <= 32 ? 16U : 128U;
    view->workspace_size = rbc_f32_dither_bytes;
    view->prepare_repair = rbc_f32_prepare_repair;
    view->repair_index = rbc_f32_repair_index;
    return SIXEL_OK;
}

static sixel_gpu_point_lookup_rgbf32_vtbl_t const rbc_f32_vtbl = {
    rbc_f32_ref, rbc_f32_ref, rbc_f32_map,
    rbc_f32_describe
};

static sixel_gpu_point_lookup_rgbf32_interface_t rbc_f32_instance = {
    &rbc_f32_vtbl
};

SIXELSTATUS
sixel_lookup_policy_rbc_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = &rbc_f32_instance;
    return SIXEL_OK;
}
#endif
