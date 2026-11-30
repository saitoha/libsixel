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
#include "lookup-policy-certlut-metal-float32.h"
#include "loader-common.h"

enum {
    certlut_fp32_cell_bytes = 80U,
    certlut_fp32_coarse_cells = 4096U,
    certlut_fp32_passes = 3U,
    certlut_fp32_repair_limit = 4096U
};

typedef struct certlut_fp32_params {
    uint32_t count, colors, input_tail, output_tail, bounded_palette, bits;
} certlut_fp32_params_t;

/* The queue, palette cache and staging buffers belong to this component. */
static pthread_mutex_t certlut_fp32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> certlut_fp32_device;
static id<MTLCommandQueue> certlut_fp32_queue;
static id<MTLComputePipelineState> certlut_fp32_pipeline[certlut_fp32_passes];
static id<MTLBuffer> certlut_fp32_table;
static id<MTLBuffer> certlut_fp32_upload, certlut_fp32_indexes;
static id<MTLBuffer> certlut_fp32_counter, certlut_fp32_repairs;
static float certlut_fp32_key[3 * SIXEL_PALETTE_MAX];
static int certlut_fp32_key_count;

static char const *const certlut_fp32_source[] = {
#include <generated-metal/lookup-policy-certlut-metal-float32-shader.inc.h>
    NULL
};

static char const *const certlut_fp32_positional_source[] = {
    "#define CERTLUT_FP32_POSITIONAL 1\n",
#include <generated-metal/lookup-policy-certlut-metal-float32-shader.inc.h>
};

static int
certlut_fp32_prepare(int report)
{
    static NSString *const entries[] = {
        @"certlut_float32_build",
        @"certlut_float32_refine",
        @"sixel_gpu_palette_rgbf32_certlut"
    };
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    size_t i;

    error = nil;
    if (certlut_fp32_pipeline[2] != nil) return 1;
    if (certlut_fp32_device == nil)
        certlut_fp32_device = MTLCreateSystemDefaultDevice();
    if (certlut_fp32_queue == nil)
        certlut_fp32_queue = [certlut_fp32_device newCommandQueue];
    if (certlut_fp32_queue == nil) goto fail;

    source = [NSMutableString string];
    for (i = 0; certlut_fp32_source[i] != NULL; ++i)
        [source appendString:@(certlut_fp32_source[i])];
    options = [MTLCompileOptions new];
    /* Retain distance rounding and reject nonfinite input in the shader. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    library = [certlut_fp32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    for (i = 0; i < certlut_fp32_passes; ++i) {
        function = [library newFunctionWithName:entries[i]];
        if (function != nil) {
            certlut_fp32_pipeline[i] = [certlut_fp32_device
                newComputePipelineStateWithFunction:function error:&error];
        }
        [function release];
        if (certlut_fp32_pipeline[i] == nil) break;
    }
    [library release];
    if (i == certlut_fp32_passes) return 1;

fail:
    for (i = 0; i < certlut_fp32_passes; ++i) {
        [certlut_fp32_pipeline[i] release];
        certlut_fp32_pipeline[i] = nil;
    }
    if (report) {
        sixel_helper_set_additional_message(error == nil
            ? "GPU palette apply: Metal FP32 certlut unavailable."
            : [[error localizedDescription] UTF8String]);
    }
    return 0;
}

void
sixel_lookup_policy_certlut_metal_float32_prepare_async(void)
{
    static dispatch_once_t submitted;

    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    (void)pthread_mutex_lock(&certlut_fp32_lock);
                    (void)certlut_fp32_prepare(0);
                    (void)pthread_mutex_unlock(&certlut_fp32_lock);
                }
            });
    });
}

static int
certlut_fp32_reserve(id<MTLBuffer> *slot, size_t length,
    MTLResourceOptions options)
{
    id<MTLBuffer> replacement;

    if ([*slot length] >= length) return 1;
    replacement = [certlut_fp32_device newBufferWithLength:length
        options:options];
    if (replacement == nil) return 0;
    [*slot release];
    *slot = replacement;
    return 1;
}

/* Preserve the CPU's query-dependent tie order during sparse repair.
 * Stable median splits leave an implicit kd-tree in this index array. */
static void
certlut_fp32_order(float const *palette, int *order, int count, int axis)
{
    int i, j, key, mid, next;

    if (count < 2) return;
    for (i = 1; i < count; ++i) {
        key = order[i];
        j = i;
        while (j > 0) {
            if (palette[3 * order[j - 1] + axis] <= palette[3 * key + axis])
                break;
            order[j] = order[j - 1];
            --j;
        }
        order[j] = key;
    }
    mid = count / 2;
    next = (axis + 1) % 3;
    certlut_fp32_order(palette, order, mid, next);
    certlut_fp32_order(palette, order + mid + 1, count - mid - 1, next);
}

static void
certlut_fp32_search(float const *q, float const *palette,
    int const *order, int count, int axis, int *index, double *best)
{
    int mid, color, next;
    int const *near, *far;
    int near_count, far_count;
    double delta, r, g, b, distance;

    if (count == 0) return;
    mid = count / 2;
    color = order[mid];
    delta = (double)q[axis] - palette[3 * color + axis];
    near = order;
    far = order + mid + 1;
    near_count = mid;
    far_count = count - mid - 1;
    if (delta > 0.0) {
        near = far;
        far = order;
        near_count = far_count;
        far_count = mid;
    }
    next = (axis + 1) % 3;
    certlut_fp32_search(q, palette, near, near_count, next, index, best);
    r = (double)q[0] - palette[3 * color];
    g = (double)q[1] - palette[3 * color + 1];
    b = (double)q[2] - palette[3 * color + 2];
    r *= r;
    g *= g;
    b *= b;
    distance = (r + g) + b;
    if (distance < *best) {
        *best = distance;
        *index = color;
    }
    if (delta * delta < *best)
        certlut_fp32_search(q, palette, far, far_count, next, index, best);
}

static void
certlut_fp32_prepare_repair(float const *palette, int *order, int colors)
{
    int i;

    for (i = 0; i < colors; ++i)
        order[i] = i;
    certlut_fp32_order(palette, order, colors, 0);
}

static sixel_index_t
certlut_fp32_exact(float const *sample, float const *palette,
    int const *order, int colors)
{
    double best;
    int index;

    best = DBL_MAX;
    index = 0;
    certlut_fp32_search(sample, palette, order, colors, 0, &index, &best);
    return (sixel_index_t)index;
}

static SIXELSTATUS
certlut_fp32_map_native(sixel_gpu_cell_lookup_rgbf32_interface_t *self,
    float const *pixels, size_t count, float const *palette, int colors,
    sixel_index_t *dest, int scratch, void *metal_input)
{
    certlut_fp32_params_t params;
    SIXELSTATUS status;
    id<MTLBuffer> prefix, input, tail;
    id<MTLBuffer> direct, output, output_tail;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    id<MTLComputePipelineState> pipeline;
    NSUInteger group;
    uint64_t submitted;
    int trace_wait;
    int rebuild, native_input, c;
    int repair_order[SIXEL_PALETTE_MAX];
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
    params.output_tail = params.count;
    params.bounded_palette = 1U;
    params.bits = colors > 32 ? 5U : 4U;
    cells = params.bits == 5U ? 32768U : 0U;
    for (i = 0; i < (size_t)colors * 3U; ++i) {
        if (!isfinite(palette[i])) {
            /* A nonfinite pivot changes the CPU tree's traversal. */
            for (c = 0; c < colors; ++c) repair_order[c] = c;
            certlut_fp32_order(palette, repair_order, colors, 0);
            for (i = 0; i < count; ++i)
                dest[i] = certlut_fp32_exact(pixels + 3U * i, palette,
                                             repair_order, colors);
            return SIXEL_OK;
        }
        if (fabsf(palette[i]) > 0x1p40f) {
            /* Wide palettes use an exhaustive device scan.
             * Any ambiguous or unrepresentable distance is repaired. */
            params.bounded_palette = 0U;
        }
    }
    bytes = count * 3U * sizeof(float);
    palette_bytes = (size_t)colors * 3U * sizeof(float);
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    prefix = nil;
    direct = nil;
    direct_count = 0;
    status = SIXEL_RUNTIME_ERROR;
    (void)pthread_mutex_lock(&certlut_fp32_lock);
    @autoreleasepool {
        if (!certlut_fp32_prepare(1)) {
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }
        if (bytes > [certlut_fp32_device maxBufferLength]) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        prefix = (id<MTLBuffer>)metal_input;
        native_input = prefix != nil &&
            [prefix device] == certlut_fp32_device &&
            [prefix contents] == pixels && [prefix length] >= bytes;
        if (native_input) {
            [prefix retain];
            borrowed = bytes;
        } else {
            prefix = sixel_gpu_metal_borrow_pages(certlut_fp32_device, pixels,
                bytes, 3U * sizeof(float), &borrowed);
        }
        upload = bytes - borrowed;
        if (scratch) {
            direct = sixel_gpu_metal_borrow_pages(certlut_fp32_device, dest,
                count, sizeof(*dest), &direct_count);
        }
        if (!certlut_fp32_reserve(&certlut_fp32_upload, upload,
                            MTLResourceStorageModeShared) ||
            !certlut_fp32_reserve(&certlut_fp32_indexes, count - direct_count,
                            MTLResourceStorageModeShared) ||
            !certlut_fp32_reserve(&certlut_fp32_counter, sizeof(*counter),
                            MTLResourceStorageModeShared) ||
            !certlut_fp32_reserve(&certlut_fp32_repairs,
                certlut_fp32_repair_limit * sizeof(*repairs),
                MTLResourceStorageModeShared) ||
            !certlut_fp32_reserve(&certlut_fp32_table,
                (certlut_fp32_coarse_cells + cells) * certlut_fp32_cell_bytes,
                MTLResourceStorageModePrivate)) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        input = prefix == nil ? certlut_fp32_upload : prefix;
        tail = input;
        if (upload != 0U) {
            memcpy([certlut_fp32_upload contents],
                   (unsigned char const *)pixels + borrowed, upload);
            if (prefix != nil) {
                params.input_tail = (uint32_t)(borrowed / (3 * sizeof(float)));
                tail = certlut_fp32_upload;
            }
        }

        output = direct == nil ? certlut_fp32_indexes : direct;
        output_tail = count == direct_count ? output : certlut_fp32_indexes;
        if (direct != nil) params.output_tail = (uint32_t)direct_count;
        counter = [certlut_fp32_counter contents];
        *counter = 0;
        rebuild = params.bounded_palette &&
            (certlut_fp32_key_count != colors ||
             memcmp(certlut_fp32_key, palette, palette_bytes) != 0);
        if (rebuild) certlut_fp32_key_count = 0;
        /* A serial encoder orders each table write before its consumer. */
        command = [certlut_fp32_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        [compute setBytes:palette length:palette_bytes atIndex:0];
        [compute setBuffer:certlut_fp32_table offset:0 atIndex:1];
        [compute setBytes:&params length:sizeof(params) atIndex:2];
        for (pass = rebuild ? 0U : 2U; pass < certlut_fp32_passes; ++pass) {
            if (pass == 1U && cells == 0U) continue;
            pipeline = certlut_fp32_pipeline[pass];
            [compute setComputePipelineState:pipeline];
            if (pass == 2U) {
                [compute setBuffer:input offset:0 atIndex:3];
                [compute setBuffer:tail offset:0 atIndex:4];
                [compute setBuffer:output offset:0 atIndex:5];
                [compute setBuffer:output_tail offset:0 atIndex:6];
                [compute setBuffer:certlut_fp32_counter offset:0 atIndex:7];
                [compute setBuffer:certlut_fp32_repairs offset:0 atIndex:8];
            }
            lanes = pass == 0U ? certlut_fp32_coarse_cells :
                (pass == 1U ? cells : count);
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
            sixel_gpu_metal_trace_wait(command, "certlut.float32", submitted,
                                      sixel_gpu_metal_host_tick());
        }
        if ([command status] != MTLCommandBufferStatusCompleted) {
            sixel_helper_set_additional_message(
                "GPU palette apply: Metal FP32 certlut command failed.");
            goto end;
        }
        if (rebuild) {
            memcpy(certlut_fp32_key, palette, palette_bytes);
            certlut_fp32_key_count = colors;
        }

        /* A bounded sparse repair list avoids scanning the output plane. */
        indexes = [certlut_fp32_indexes contents];
        repairs_count = *counter;
        if (repairs_count != 0U) {
            for (c = 0; c < colors; ++c) repair_order[c] = c;
            certlut_fp32_order(palette, repair_order, colors, 0);
        }
        if (repairs_count > certlut_fp32_repair_limit) {
            for (i = 0; i < count; ++i)
                dest[i] = certlut_fp32_exact(pixels + 3U * i, palette,
                                             repair_order, colors);
        } else {
            repairs = [certlut_fp32_repairs contents];
            for (pass = 0; pass < repairs_count; ++pass) {
                i = repairs[pass];
                repaired = certlut_fp32_exact(pixels + 3U * i, palette,
                                              repair_order, colors);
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
                "kernel=sixel_gpu_palette_rgbf32_certlut|pixels=%"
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
        (void)pthread_mutex_unlock(&certlut_fp32_lock);
    }
    return status;
}

static SIXELSTATUS
certlut_fp32_map(sixel_gpu_cell_lookup_rgbf32_interface_t *self,
    float const *pixels, size_t count, float const *palette, int colors,
    sixel_index_t *dest, int scratch)
{
    return certlut_fp32_map_native(self, pixels, count, palette, colors,
        dest, scratch, NULL);
}

/* This point-mapping component owns its device cache for the process. */
static void
certlut_fp32_ref(sixel_gpu_cell_lookup_rgbf32_interface_t *self)
{
    (void)self;
}

static SIXELSTATUS
certlut_fp32_describe(sixel_gpu_cell_lookup_rgbf32_interface_t const *self,
    int ncolors, sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    (void)self;
    if (view == NULL || ncolors < 1 || ncolors > SIXEL_PALETTE_MAX)
        return SIXEL_BAD_ARGUMENT;
    memset(view, 0, sizeof(*view));
    view->logical_name = "certlut";
    view->chunks = certlut_fp32_positional_source;
    view->chunk_count = sizeof(certlut_fp32_positional_source) /
        sizeof(*certlut_fp32_positional_source);
    view->build_groups = ncolors <= 32 ? 32U : 256U;
    view->build_threads = 128U;
    view->workspace_size = view->build_groups * view->build_threads *
        certlut_fp32_cell_bytes;
    view->build_entry = "certlut_float32_build_positional";
    view->prepare_repair = certlut_fp32_prepare_repair;
    view->repair_index = certlut_fp32_exact;
    return SIXEL_OK;
}

static sixel_gpu_cell_lookup_rgbf32_vtbl_t const certlut_fp32_vtbl = {
    certlut_fp32_ref,
    certlut_fp32_ref,
    certlut_fp32_map,
    certlut_fp32_map_native,
    certlut_fp32_describe
};

static sixel_gpu_cell_lookup_rgbf32_interface_t certlut_fp32_instance = {
    &certlut_fp32_vtbl
};

SIXELSTATUS
sixel_lookup_policy_certlut_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = &certlut_fp32_instance;
    return SIXEL_OK;
}
#endif
