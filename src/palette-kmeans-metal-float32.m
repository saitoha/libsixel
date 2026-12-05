/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "compat_stub.h"
#include "filter-colors-metal-float32.h"
#include "gpu-palette.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "palette-apply-metal-float32.h"
#include "palette-kmeans-metal-float32.h"
#include "pixelformat.h"

static char const *const kf_source[] = {
#include "generated-metal/palette-kmeans-metal-float32-shader.inc.h"
};

enum {
    KF_HIST, KF_COUNT, KF_PREFIX, KF_COMPACT, KF_MOMENTS, KF_AXIS, KF_TILES,
    KF_MERGE, KF_SEED, KF_ASSIGN, KF_PARTIAL, KF_REDUCE, KF_UPDATE, KF_STAGES
};
enum {
    KF_POINTS, KF_WEIGHTS, KF_COLORS, KF_MEMBERS, KF_DIST, KF_PARTS, KF_SUMS,
    KF_STATE, KF_MAXIMA, KF_PARAMS, KF_INPUT, KF_BINS, KF_OFFSETS,
    KF_INDIRECT, KF_MOMENT, KF_VECTOR, KF_KEY_B, KF_KEY_A, KF_MASK,
    KF_TABLE, KF_EXACT, KF_INDEX, KF_GEOMETRY, KF_DECODE, KF_RUN,
    KF_REPAIR, KF_BUFFER_COUNT
};
enum { KF_MAX_POINTS = 32768, KF_MAX_COLORS = 32, KF_PART_GROUPS = 64 };
enum { KF_REPAIR_SLOTS = 64, KF_SRGB_MISS = 2 };

typedef struct kf_geometry {
    uint32_t width, stride, columns, pixels, samples, colors, minimum;
    float threshold;
    uint32_t byte_input, linear, first, entries;
} kf_geometry_t;

static pthread_mutex_t kf_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> kf_device;
static id<MTLCommandQueue> kf_queue;
static id<MTLComputePipelineState> kf_stages[KF_STAGES];
static id<MTLComputePipelineState> kf_apply[SIXEL_FP32_APPLY_GRID_PASSES];
/* Pipelines are immutable after initialization. A playback record owns all
 * writable state until the command completes and its result is collected. */
struct sixel_metal_float32_kmeans_slot {
    id<MTLBuffer> buffers[KF_BUFFER_COUNT];
    id<MTLBuffer> upload, input, table;
    id<MTLCommandBuffer> command;
    sixel_metal_srgb_transfer_t transfer;
    kf_geometry_t geometry;
    size_t uploaded;
    unsigned int iterations, retries;
    uint64_t submitted;
    int trace;
};

static pthread_mutex_t kf_sync_lock = PTHREAD_MUTEX_INITIALIZER;
static sixel_metal_float32_kmeans_slot_t kf_sync_slot;

static int
kf_prepare(id<MTLDevice> device)
{
    static char const *const names[KF_STAGES] = {
        "kf_histogram", "kf_count", "kf_prefix", "kf_compact", "kf_moments",
        "kf_axis", "kf_tiles", "kf_merge_keys", "kf_seed", "km_assign",
        "km_partial", "km_reduce", "km_update"
    };
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    unsigned int i;

    if (kf_device != nil)
        return kf_device == device;
    source = [NSMutableString string];
    sixel_kmeans_metal_append_lloyd_shader((__bridge void *)source);
    [source appendString:@"\n#define LIBSIXEL_SRGB_TRANSFER_ONLY 1\n"];
    sixel_filter_colors_metal_float32_append_shader((__bridge void *)source);
    sixel_palette_apply_metal_float32_append_grid(source);
    for (i = 0; i < sizeof(kf_source) / sizeof(kf_source[0]); ++i)
        [source appendString:@(kf_source[i])];
    options = [[MTLCompileOptions alloc] init];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    /* Match the arithmetic mode of the standalone Lloyd solver. */
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [device newLibraryWithSource:source options:options error:&error];
    [options release];
    if (library == nil) {
        sixel_trace_topic_message("palette_resident", "Metal K-means: %s",
                                  [[error localizedDescription] UTF8String]);
        return 0;
    }
    for (i = 0; i < KF_STAGES; ++i) {
        function = [library newFunctionWithName:@(names[i])];
        if (function == nil)
            goto failed;
        kf_stages[i] = [device newComputePipelineStateWithFunction:function
                                                            error:&error];
        [function release];
        if (kf_stages[i] == nil)
            goto failed;
    }
    if (!sixel_palette_apply_metal_float32_prepare(library, kf_apply, 0))
        goto failed;
    kf_queue = [device newCommandQueue];
    if (kf_queue == nil)
        goto failed;
    kf_device = device;
    [library release];
    return 1;

failed:
    for (i = 0; i < SIXEL_FP32_APPLY_GRID_PASSES; ++i) {
        [kf_apply[i] release];
        kf_apply[i] = nil;
    }
    for (i = 0; i < KF_STAGES; ++i) {
        [kf_stages[i] release];
        kf_stages[i] = nil;
    }
    [library release];
    return 0;
}

static int
kf_prepare_slot(sixel_metal_float32_kmeans_slot_t *slot)
{
    static size_t const sizes[KF_BUFFER_COUNT] = {
        12 * KF_MAX_POINTS, 4 * KF_MAX_POINTS, 12 * KF_MAX_COLORS,
        4 * KF_MAX_POINTS, 4 * KF_MAX_POINTS,
        16 * KF_PART_GROUPS * KF_MAX_COLORS, 16 * KF_MAX_COLORS, 20,
        4 * 17 * KF_PART_GROUPS, 24, 0, 28 * KF_MAX_POINTS, 256 * 4,
        6 * 4, 48 * (KF_MAX_POINTS / 64), 16, 8 * KF_MAX_POINTS,
        8 * KF_MAX_POINTS, 4096 * 4, 0, 0, 0, 0, 256 * sizeof(float),
        0, (KF_REPAIR_SLOTS + 1) * sizeof(uint32_t)
    };
    MTLResourceOptions storage;
    unsigned int i, channel;

    for (i = 0; i < KF_BUFFER_COUNT; ++i) {
        if (sizes[i] == 0 || slot->buffers[i] != nil)
            continue;
        storage = i == KF_COLORS || i == KF_STATE || i == KF_PARAMS ||
            i == KF_DECODE || i == KF_REPAIR ? MTLResourceStorageModeShared :
            MTLResourceStorageModePrivate;
        slot->buffers[i] = [kf_device newBufferWithLength:sizes[i]
                                                 options:storage];
        if (slot->buffers[i] == nil)
            return 0;
        if (i == KF_DECODE) {
            for (channel = 0; channel < 256; ++channel)
                ((float *)[slot->buffers[i] contents])[channel] =
                    sixel_pixelformat_byte_to_float(
                        SIXEL_PIXELFORMAT_RGBFLOAT32, 0,
                        (unsigned char)channel);
        }
    }
    return 1;
}

static void
kf_pass(id<MTLComputeCommandEncoder> encoder, unsigned int stage,
    size_t count, size_t lanes, unsigned int indirect, id<MTLBuffer> dispatch)
{
    [encoder setComputePipelineState:kf_stages[stage]];
    if (indirect) {
        [encoder dispatchThreadgroupsWithIndirectBuffer:dispatch
            indirectBufferOffset:(indirect - 1U) * 3U * sizeof(uint32_t)
            threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
    } else {
        [encoder dispatchThreadgroups:MTLSizeMake((count + lanes - 1) / lanes,
                                                 1, 1)
            threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
    }
    // Later passes consume device writes, including the indirect counts.
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
}

static SIXELSTATUS
kf_record(sixel_metal_float32_kmeans_slot_t *slot)
{
    sixel_palette_apply_metal_float32_grid_t apply;
    kf_geometry_t g;
    id<MTLBuffer> tmp, dispatch;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> encoder;
    uint32_t n;
    unsigned int i;

    g = slot->geometry;
    dispatch = slot->buffers[KF_INDIRECT];
    command = [kf_queue commandBuffer];
    blit = [command blitCommandEncoder];
    if (blit == nil)
        return SIXEL_FALSE;
    [blit fillBuffer:slot->buffers[KF_BINS]
        range:NSMakeRange(0, [slot->buffers[KF_BINS] length]) value:0];
    [blit fillBuffer:slot->buffers[KF_STATE]
        range:NSMakeRange(0, [slot->buffers[KF_STATE] length]) value:0];
    if (g.linear)
        [blit fillBuffer:slot->buffers[KF_REPAIR]
            range:NSMakeRange(0, [slot->buffers[KF_REPAIR] length]) value:0];
    [blit endEncoding];
    encoder = [command computeCommandEncoder];
    if (encoder == nil)
        return SIXEL_FALSE;
    for (i = 0; i < KF_BUFFER_COUNT; ++i) {
        if (slot->buffers[i] != nil)
            [encoder setBuffer:slot->buffers[i] offset:0 atIndex:i];
    }
    [encoder setBuffer:slot->input offset:0 atIndex:KF_INPUT];
    [encoder setBuffer:slot->table offset:0 atIndex:KF_TABLE];
    [encoder setBytes:slot->transfer.exact length:sizeof(slot->transfer.exact)
              atIndex:KF_EXACT];
    [encoder setBytes:&g length:sizeof(g) atIndex:KF_GEOMETRY];
    kf_pass(encoder, KF_HIST, g.samples, 128, 0, dispatch);
    kf_pass(encoder, KF_COUNT, 256, 64, 0, dispatch);
    kf_pass(encoder, KF_PREFIX, 1, 1, 0, dispatch);
    kf_pass(encoder, KF_COMPACT, 256, 64, 0, dispatch);
    kf_pass(encoder, KF_MOMENTS, (g.samples + 63) / 64, 32, 0, dispatch);
    kf_pass(encoder, KF_AXIS, 1, 1, 0, dispatch);
    kf_pass(encoder, KF_TILES, 0, 128, 1, dispatch);
    for (n = 128; n < g.samples; n *= 2) {
        [encoder setBytes:&n length:sizeof(n) atIndex:KF_RUN];
        kf_pass(encoder, KF_MERGE, 0, 128, 1, dispatch);
        tmp = slot->buffers[KF_KEY_B];
        slot->buffers[KF_KEY_B] = slot->buffers[KF_KEY_A];
        slot->buffers[KF_KEY_A] = tmp;
        [encoder setBuffer:slot->buffers[KF_KEY_A] offset:0 atIndex:KF_KEY_A];
        [encoder setBuffer:slot->buffers[KF_KEY_B] offset:0 atIndex:KF_KEY_B];
    }
    kf_pass(encoder, KF_SEED, 1, 1, 0, dispatch);
    for (i = 0; i < slot->iterations; ++i) {
        kf_pass(encoder, KF_ASSIGN, 0, 128, 1, dispatch);
        kf_pass(encoder, KF_PARTIAL, 0, 32, 2, dispatch);
        kf_pass(encoder, KF_REDUCE, 32, 32, 0, dispatch);
        kf_pass(encoder, KF_UPDATE, 1, 1, 0, dispatch);
    }
    apply = (sixel_palette_apply_metal_float32_grid_t){
        slot->input, slot->buffers[KF_COLORS], slot->buffers[KF_PARAMS],
        slot->buffers[KF_STATE], slot->buffers[KF_MASK],
        slot->buffers[KF_INDEX],
        slot->buffers[KF_DECODE], slot->table, slot->buffers[KF_REPAIR],
        slot->transfer.exact,
        sizeof(uint32_t), 2u * sizeof(uint32_t),
        g.pixels, g.byte_input, g.linear, g.first, g.entries
    };
    sixel_palette_apply_metal_float32_record_grid(encoder, kf_apply,
                                                  &apply);
    [encoder endEncoding];
    slot->command = [command retain];
    if (slot->trace)
        slot->submitted = sixel_gpu_metal_host_tick();
    [command commit];
    return SIXEL_OK;
}

sixel_metal_float32_kmeans_slot_t *
sixel_palette_kmeans_metal_float32_slot_new(void)
{
    return calloc(1, sizeof(sixel_metal_float32_kmeans_slot_t));
}

static void
kf_clear_submission(sixel_metal_float32_kmeans_slot_t *slot)
{
    [slot->command release];
    [slot->input release];
    slot->command = nil;
    slot->input = nil;
}

void
sixel_palette_kmeans_metal_float32_discard(
    sixel_metal_float32_kmeans_slot_t *slot)
{
    if (slot->command != nil)
        [slot->command waitUntilCompleted];
    kf_clear_submission(slot);
}

void
sixel_palette_kmeans_metal_float32_slot_free(
    sixel_metal_float32_kmeans_slot_t *slot)
{
    unsigned int i;

    if (slot == NULL)
        return;
    sixel_palette_kmeans_metal_float32_discard(slot);
    for (i = 0; i < KF_BUFFER_COUNT; ++i)
        [slot->buffers[i] release];
    [slot->upload release];
    free(slot);
}

SIXELSTATUS
sixel_palette_kmeans_metal_float32_submit(
    sixel_metal_float32_kmeans_slot_t *slot,
    sixel_kmeans_metal_float32_request_t const *request, void *metal_input,
    void const *pixels)
{
    sixel_filter_sample_grid_t const *grid;
    sixel_gpu_device_interface_t *runtime;
    kf_geometry_t g;
    id<MTLDevice> device;
    id<MTLBuffer> input;
    size_t bytes;
    int ready;
    SIXELSTATUS status;

    if (slot->command != nil)
        return SIXEL_LOGIC_ERROR;
    grid = request->grid;
    if (pixels == NULL || !grid->count || grid->count > KF_MAX_POINTS ||
            !grid->width || !grid->height || !grid->stride ||
            grid->width > UINT32_MAX / 12U / grid->height ||
            grid->columns != (grid->width - 1U) / grid->stride + 1U ||
            grid->rows != (grid->height - 1U) / grid->stride + 1U ||
            grid->count != (size_t)grid->columns * grid->rows ||
            !request->colors || request->colors > KF_MAX_COLORS ||
            (!isfinite(request->threshold) || request->threshold < 0.0f) ||
            !request->iterations || request->iterations > 16U)
        return SIXEL_FALSE;
    memset(&g, 0, sizeof(g));
    g.width = grid->width;
    g.stride = grid->stride;
    g.columns = grid->columns;
    g.pixels = grid->width * grid->height;
    g.samples = (uint32_t)grid->count;
    g.colors = request->colors;
    g.minimum = request->minimum_iterations;
    g.threshold = request->threshold;
    g.byte_input = request->pixelformat == SIXEL_PIXELFORMAT_RGB888;
    g.linear = request->linear != 0;
    if ((!g.byte_input &&
            request->pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32) ||
            (g.linear && g.byte_input))
        return SIXEL_FALSE;
    bytes = (size_t)g.pixels * (g.byte_input ? 3U : 12U);


    @autoreleasepool {
        if (sixel_gpu_device_acquire(&runtime) != SIXEL_OK)
            return SIXEL_FALSE;
        device = sixel_gpu_metal_device(runtime);
        pthread_mutex_lock(&kf_lock);
        ready = device != nil && kf_prepare(device);
        pthread_mutex_unlock(&kf_lock);
        if (!ready || !kf_prepare_slot(slot))
            return SIXEL_FALSE;

        input = (__bridge id<MTLBuffer>)metal_input;
        slot->uploaded = 0;
        if ([input device] != device || [input contents] != pixels ||
                [input length] < bytes) {
            if (g.linear)
                return SIXEL_FALSE;
            if ([slot->upload length] < bytes) {
                [slot->upload release];
                slot->upload = [device newBufferWithLength:bytes
                    options:MTLResourceStorageModeShared];
            }
            input = slot->upload;
            if (input == nil)
                return SIXEL_FALSE;
            memcpy([input contents], pixels, bytes);
            slot->uploaded = bytes;
        }
        if ([slot->buffers[KF_INDEX] length] < g.pixels) {
            [slot->buffers[KF_INDEX] release];
            slot->buffers[KF_INDEX] = [device newBufferWithLength:g.pixels
                options:MTLResourceStorageModeShared];
        }
        if (slot->buffers[KF_INDEX] == nil)
            return SIXEL_FALSE;
        memset(&slot->transfer, 0, sizeof(slot->transfer));
        slot->table = slot->buffers[KF_DECODE];
        if (g.linear) {
            if (sixel_filter_colors_metal_float32_transfer(
                    (__bridge void *)device, &slot->transfer) != SIXEL_OK)
                return SIXEL_FALSE;
            slot->table = (__bridge id<MTLBuffer>)slot->transfer.coefficients;
            g.first = slot->transfer.first;
            g.entries = slot->transfer.entries;
        }
        slot->input = [input retain];
        slot->geometry = g;
        slot->iterations = request->iterations;
        slot->retries = 0;
        slot->trace = slot != &kf_sync_slot &&
            sixel_trace_topic_is_enabled("playback_pipeline");
        status = kf_record(slot);
        if (status != SIXEL_OK)
            kf_clear_submission(slot);
        return status;
    }
}

SIXELSTATUS
sixel_palette_kmeans_metal_float32_collect(
    sixel_metal_float32_kmeans_slot_t *slot, unsigned char *indexes,
    float *palette, unsigned int *colors, int *retry_srgb)
{
    id<MTLCommandBuffer> command;
    uint32_t const *result, *params, *repair;
    unsigned int repaired;
    uint64_t returned;
    SIXELSTATUS status;

    if (retry_srgb != NULL)
        *retry_srgb = 0;
    if (slot->command == nil)
        return SIXEL_FALSE;
    status = SIXEL_FALSE;
    @autoreleasepool {
        for (;;) {
            command = slot->command;
            [command waitUntilCompleted];
            if ([command status] != MTLCommandBufferStatusCompleted)
                break;
            returned = slot->trace ? sixel_gpu_metal_host_tick() : 0;
            sixel_gpu_statistics_record_metal(command);
            result = [slot->buffers[KF_STATE] contents];
            params = [slot->buffers[KF_PARAMS] contents];
            sixel_trace_topic_message("palette_resident",
                "LSXKMF32RES1|pixels=%u|samples=%u|bins=%u|iterations=%u|"
                "uploaded=%" SIXEL_PRI_SIZE "|linear=%u|status=%u|"
                "submissions=%u|waits=%u|intermediate_readbacks=%u|gpu_ms=%.3f",
                slot->geometry.pixels, slot->geometry.samples, params[0],
                result[1], slot->uploaded, slot->geometry.linear, result[2],
                slot->retries + 1, slot->retries + 1, slot->retries,
                ([command GPUEndTime] - [command GPUStartTime]) * 1000);
            if (slot->trace)
                sixel_trace_topic_message("playback_pipeline",
                    "LSXKMF32COLLECT1|slot=%p|submitted=%.9f|returned=%.9f|"
                    "gpu_start=%.9f|gpu_end=%.9f",
                    (void *)slot,
                    sixel_gpu_metal_host_seconds(slot->submitted),
                    sixel_gpu_metal_host_seconds(returned),
                    [command GPUStartTime], [command GPUEndTime]);
            /* The apply masks contain only the device-produced center
             * range. Require that same nonempty count for publication. */
            if (!result[2] && params[1] && params[1] <= slot->geometry.colors) {
                *colors = params[1];
                memcpy(palette, [slot->buffers[KF_COLORS] contents],
                       3U * *colors * sizeof(float));
                memcpy(indexes, [slot->buffers[KF_INDEX] contents],
                       slot->geometry.pixels);
                status = SIXEL_OK;
                break;
            }
            if (retry_srgb == NULL || !(result[2] & KF_SRGB_MISS))
                break;
            *retry_srgb = 1;
            repair = [slot->buffers[KF_REPAIR] contents];
            if (slot->retries || result[2] != KF_SRGB_MISS ||
                    repair[KF_REPAIR_SLOTS] ||
                    sixel_filter_colors_metal_float32_repair(&slot->transfer,
                        repair, KF_REPAIR_SLOTS, &repaired) != SIXEL_OK)
                break;
            ++slot->retries;
            sixel_trace_topic_message("palette_resident",
                "LSXKMF32REPAIR1|keys=%u|retry=%u", repaired, slot->retries);
            [slot->command release];
            slot->command = nil;
            if (kf_record(slot) != SIXEL_OK)
                break;
            *retry_srgb = 0;
        }
        kf_clear_submission(slot);
    }
    return status;
}

SIXELSTATUS
sixel_palette_kmeans_metal_float32(
    sixel_kmeans_metal_float32_request_t const *request, void *metal_input,
    void const *pixels, unsigned char *indexes, float *palette,
    unsigned int *colors, int *retry_srgb)
{
    SIXELSTATUS status;

    if (retry_srgb != NULL)
        *retry_srgb = 0;
    pthread_mutex_lock(&kf_sync_lock);
    status = sixel_palette_kmeans_metal_float32_submit(&kf_sync_slot,
        request, metal_input, pixels);
    if (status == SIXEL_OK)
        status = sixel_palette_kmeans_metal_float32_collect(&kf_sync_slot,
            indexes, palette, colors, retry_srgb);
    pthread_mutex_unlock(&kf_sync_lock);
    return status;
}
#endif
