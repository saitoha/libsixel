/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "compat_stub.h"
#include "colorspace.h"
#include "threading.h"
#include "encoder-body-gpu-metal.h"
#include "filter-colors-metal-float32.h"
#include "gpu-palette.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "palette-apply-metal-float32.h"
#include "palette-cover-metal-float32.h"
#include "palette-snap-metal-float32.h"
#include "palette-heckbert-metal-float32.h"
#include "palette-heckbert.h"
#include "pixelformat.h"
#include "timer.h"

static char const *const hb_f32_metal_source[] = {
#include "generated-metal/palette-heckbert-metal-float32-shader.inc.h"
};

static char const *const hb_f32_ward_source[] = {
#include <generated-metal/palette-ward-metal-float32-heckbert-shader.inc.h>
};

typedef struct hb_f32_metal_params
 {
    uint32_t width, stride, columns, samples, pixels, limit, byte_input;
    uint32_t split, linear, srgb_first, srgb_entries;
    uint32_t publish_count, average_colors;
    uint32_t target, ward, lloyd, representative;
} hb_f32_metal_params_t;

enum {
    HB_F32_SAMPLE_SRGB, HB_F32_COLLECT, HB_F32_PALETTE, HB_F32_WEIGHT,
    HB_F32_SPLIT, HB_F32_CACHE, HB_F32_CACHE_SRGB, HB_F32_APPLY,
    HB_F32_PASSES, HB_F32_PIPELINES = HB_F32_PASSES + 1
};

enum {
    HB_F32_RESULT_FAILURE = 1U,
    HB_F32_DECLINE_SRGB = 8U,
    HB_F32_REPAIR_OVERFLOW = 16U,
    HB_F32_REPAIR_SLOTS = 64U,
    HB_F32_MAX_RETRIES = 2U,
    HB_F32_HASH_SLOTS = 1024U,
    HB_F32_MAX_SRGB_SAMPLES = 65536U
};

static pthread_mutex_t hb_f32_metal_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLComputePipelineState> hb_f32_metal_pass[HB_F32_PIPELINES];
static id<MTLCommandQueue> hb_f32_metal_queue;
static id<MTLLibrary> hb_f32_metal_library;
static id<MTLComputePipelineState> hb_f32_metal_ward, hb_f32_ward_small;
static id<MTLBuffer> hb_f32_metal_ward_work, hb_f32_metal_ward_stats;
static sixel_body_gpu_t *hb_f32_metal_body;
static id<MTLBuffer> hb_f32_metal_input, hb_f32_metal_indexes;
static id<MTLBuffer> hb_f32_metal_slots, hb_f32_metal_occupied;
static id<MTLBuffer> hb_f32_metal_result, hb_f32_metal_palette;
static id<MTLBuffer> hb_f32_metal_registers, hb_f32_metal_decode;
static id<MTLBuffer> hb_f32_metal_weights;
static id<MTLBuffer> hb_f32_metal_samples, hb_f32_metal_raw_slots;
static id<MTLBuffer> hb_f32_metal_raw_registers;
static id<MTLBuffer> hb_f32_metal_repair, hb_f32_metal_working;

static int
hb_f32_metal_prepare(id<MTLDevice> device)
{
    static NSString *const names[] = {
        @"heckbert_f32_sample_srgb", @"heckbert_f32_collect",
        @"heckbert_f32_palette",
        @"heckbert_f32_weights", @"heckbert_f32_split"
    };
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    float decode[256];
    unsigned int i;

    if (hb_f32_metal_queue != nil)
        return 1;
    source = [NSMutableString stringWithString:
        @"#define LIBSIXEL_SRGB_TRANSFER_ONLY 1\n"];
    sixel_filter_colors_metal_float32_append_shader((__bridge void *)source);
    sixel_palette_apply_metal_float32_append_cache(source);
    for (i = 0; i < sizeof(hb_f32_metal_source) /
                    sizeof(hb_f32_metal_source[0]); ++i) {
        [source appendString:[NSString stringWithUTF8String:
            hb_f32_metal_source[i]]];
    }
    for (i = 0; i < sizeof(hb_f32_ward_source) /
                    sizeof(hb_f32_ward_source[0]); ++i)
        [source appendString:@(hb_f32_ward_source[i])];
    options = [[MTLCompileOptions alloc] init];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    /* Use the safe arithmetic setting on older Metal SDKs as well. */
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    library = [device newLibraryWithSource:source options:options error:NULL];
    [options release];
    for (i = 0; library != nil && i < HB_F32_CACHE; ++i) {
        function = [library newFunctionWithName:names[i]];
        if (function != nil) {
            hb_f32_metal_pass[i] =
                [device newComputePipelineStateWithFunction:function
                    error:NULL];
        }
        [function release];
        if (hb_f32_metal_pass[i] == nil)
            break;
    }
    if (i == HB_F32_CACHE && sixel_palette_apply_metal_float32_prepare(
            library, hb_f32_metal_pass + HB_F32_CACHE, 1))
        i = HB_F32_PASSES;
    if (i != HB_F32_PASSES ||
            [hb_f32_metal_pass[HB_F32_SPLIT]
                maxTotalThreadsPerThreadgroup] < 256U)
        goto failure;

    for (i = 0; i < 256U; ++i) {
        decode[i] = sixel_pixelformat_byte_to_float(
            SIXEL_PIXELFORMAT_RGBFLOAT32, 0, (unsigned char)i);
    }
    hb_f32_metal_decode = [device newBufferWithBytes:decode
        length:sizeof(decode) options:MTLResourceStorageModeShared];
    hb_f32_metal_slots = [device newBufferWithLength:1024U * sizeof(uint32_t)
        options:MTLResourceStorageModePrivate];
    hb_f32_metal_occupied = [device newBufferWithLength:256U * sizeof(uint32_t)
        options:MTLResourceStorageModePrivate];
    hb_f32_metal_result = [device newBufferWithLength:3U * sizeof(uint32_t)
        options:MTLResourceStorageModeShared];
    hb_f32_metal_palette = [device newBufferWithLength:256U * 3U * sizeof(float)
        options:MTLResourceStorageModeShared];
    hb_f32_metal_weights = [device newBufferWithLength:1024U * sizeof(uint32_t)
        options:MTLResourceStorageModePrivate];
    hb_f32_metal_registers = [device newBufferWithLength:4096U *
        sizeof(uint32_t) options:MTLResourceStorageModePrivate];
    if (hb_f32_metal_decode && hb_f32_metal_slots && hb_f32_metal_occupied &&
            hb_f32_metal_result && hb_f32_metal_palette &&
            hb_f32_metal_registers && hb_f32_metal_weights) {
        hb_f32_metal_queue = [device newCommandQueue];
        if (hb_f32_metal_queue != nil) {
            hb_f32_metal_library = library;
            return 1;
        }
    }
failure:
    [library release];
    for (i = 0; i < HB_F32_PIPELINES; ++i) {
        [hb_f32_metal_pass[i] release];
        hb_f32_metal_pass[i] = nil;
    }
    [hb_f32_metal_decode release];
    hb_f32_metal_decode = nil;
    [hb_f32_metal_slots release];
    hb_f32_metal_slots = nil;
    [hb_f32_metal_occupied release];
    hb_f32_metal_occupied = nil;
    [hb_f32_metal_result release];
    hb_f32_metal_result = nil;
    [hb_f32_metal_palette release];
    hb_f32_metal_palette = nil;
    [hb_f32_metal_registers release];
    hb_f32_metal_registers = nil;
    [hb_f32_metal_weights release];
    hb_f32_metal_weights = nil;
    return 0;
}

static int
hb_f32_metal_prepare_samples(id<MTLDevice> device, size_t bytes)
{
    if ([hb_f32_metal_samples length] < bytes) {
        [hb_f32_metal_samples release];
        hb_f32_metal_samples = [device newBufferWithLength:bytes
            options:MTLResourceStorageModePrivate];
    }
    if (hb_f32_metal_raw_slots == nil) {
        hb_f32_metal_raw_slots = [device
            newBufferWithLength:HB_F32_HASH_SLOTS * sizeof(uint32_t)
            options:MTLResourceStorageModePrivate];
    }
    if (hb_f32_metal_raw_registers == nil) {
        hb_f32_metal_raw_registers = [device
            newBufferWithLength:HB_F32_HASH_SLOTS * 4U * sizeof(uint32_t)
            options:MTLResourceStorageModePrivate];
    }
    if (hb_f32_metal_repair == nil) {
        hb_f32_metal_repair = [device
            newBufferWithLength:(1U + HB_F32_REPAIR_SLOTS) * sizeof(uint32_t)
            options:MTLResourceStorageModeShared];
    }
    return hb_f32_metal_samples != nil && hb_f32_metal_raw_slots != nil &&
        hb_f32_metal_raw_registers != nil && hb_f32_metal_repair != nil;
}

/* Attach timestamps to existing encoders. Resolve them only after the
 * frame's usual completion, so tracing does not split the submission. */
static id<MTLCounterSampleBuffer>
hb_f32_metal_prepare_counters(id<MTLDevice> device)
    API_AVAILABLE(macos(11.0))
{
    static id<MTLCounterSampleBuffer> counters;
    MTLCounterSampleBufferDescriptor *descriptor;
    id<MTLCounterSet> set;

    if (counters != nil)
        return counters;
    if (![device supportsCounterSampling:
            MTLCounterSamplingPointAtStageBoundary])
        return nil;
    for (set in [device counterSets]) {
        if (![[set name] isEqualToString:MTLCommonCounterSetTimestamp])
            continue;
        descriptor = [MTLCounterSampleBufferDescriptor new];
        descriptor.counterSet = set;
        descriptor.storageMode = MTLStorageModeShared;
        descriptor.sampleCount = 2U * (HB_F32_PASSES + 1U);
        counters = [device newCounterSampleBufferWithDescriptor:descriptor
            error:NULL];
        [descriptor release];
        break;
    }
    return counters;
}

static void
hb_f32_metal_trace_counters(id<MTLCounterSampleBuffer> counters,
                           int linear, int ward)
    API_AVAILABLE(macos(11.0))
{
    NSData *data;
    MTLCounterResultTimestamp const *samples;
    double elapsed[HB_F32_PASSES + 1U] = {0.0};
    unsigned int i, count;
    uint64_t started, ended;

    count = HB_F32_PASSES + (ward != 0);
    data = [counters resolveCounterRange:NSMakeRange(0, 2U * count)];
    if ([data length] < sizeof(*samples) * 2U * count)
        return;
    samples = [data bytes];
    for (i = 0U; i < count; ++i) {
        elapsed[i] = 0.0;
        if (!linear && (i == HB_F32_SAMPLE_SRGB || i == HB_F32_CACHE_SRGB))
            continue;
        started = samples[2U * i].timestamp;
        ended = samples[2U * i + 1U].timestamp;
        if (started == MTLCounterErrorValue || ended == MTLCounterErrorValue ||
                ended < started)
            return;
        elapsed[i] = (double)(ended - started) * 1.0e-6;
    }
    sixel_trace_topic_message("palette_resident_detail",
        "LSXHBFP32PASS1|collect_ms=%.4f|palette_ms=%.4f|weights_ms=%.4f"
        "|split_ms=%.4f|query_cache_ms=%.4f|apply_ms=%.4f"
        "|srgb_samples_ms=%.4f|srgb_cache_ms=%.4f|ward_ms=%.4f",
        elapsed[HB_F32_COLLECT], elapsed[HB_F32_PALETTE],
        elapsed[HB_F32_WEIGHT], elapsed[HB_F32_SPLIT], elapsed[HB_F32_CACHE],
        elapsed[HB_F32_APPLY], elapsed[HB_F32_SAMPLE_SRGB],
        elapsed[HB_F32_CACHE_SRGB], elapsed[HB_F32_PASSES]);
}

static int
hb_f32_metal_prepare_ward(id<MTLDevice> device)
{
    id<MTLFunction> function;

    if (hb_f32_metal_ward == nil) {
        function = [hb_f32_metal_library newFunctionWithName:
            @"resident_heckbert_ward_float32"];
        if (function != nil)
            hb_f32_metal_ward =
                [device newComputePipelineStateWithFunction:function
                                                      error:NULL];
        [function release];
    }
    if (hb_f32_ward_small == nil) {
        function = [hb_f32_metal_library newFunctionWithName:
            @"heckbert_f32_split_ward_small"];
        if (function != nil)
            hb_f32_ward_small =
                [device newComputePipelineStateWithFunction:function
                                                      error:NULL];
        [function release];
    }
    if (hb_f32_ward_small.maxTotalThreadsPerThreadgroup < 32U ||
            hb_f32_metal_ward.maxTotalThreadsPerThreadgroup < 256U)
        return 0;
    // One ulong4 per tuple plus five ulong4 statistics per box.
    if (hb_f32_metal_ward_work == nil)
        hb_f32_metal_ward_work = [device newBufferWithLength:
            256U * 6U * 4U * sizeof(uint64_t)
            options:MTLResourceStorageModePrivate];
    if (hb_f32_metal_ward_stats == nil)
        hb_f32_metal_ward_stats = [device newBufferWithLength:
            2U * sizeof(uint32_t) options:MTLResourceStorageModeShared];
    return hb_f32_metal_ward_work != nil && hb_f32_metal_ward_stats != nil;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_heckbert_metal_float32(
sixel_filter_sample_grid_t const *grid,
    void *metal_input, void const *pixels, int pixelformat, unsigned int limit,
    unsigned char *indexes, float *palette, unsigned int *colors,
    int *retry_conversion, int average_colors, int snap_policy, double rate,
    unsigned int cover_anchors, unsigned int cover_capacity, int cover_grow,
    int cover_soft, sixel_heckbert_metal_float32_ward_t const *ward,
    sixel_fs_metal_float32_resident_options_t const *fs, int body_gri_limit,
    sixel_palette_resident_body_t *body)
{
    sixel_gpu_device_interface_t *runtime;
    id<MTLComputePipelineState> snap;
    static sixel_cover_metal_float32_t cover;
    id<MTLDevice> device;
    id<MTLBuffer> input, source, working;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> compute;
    id<MTLCounterSampleBuffer> counters;
    MTLComputePassDescriptor *pass;
    MTLComputePassSampleBufferAttachmentDescriptor *attachment;
    hb_f32_metal_params_t p;
    sixel_palette_apply_metal_float32_cached_t apply;
    sixel_body_metal_palette_t body_palette;
    sixel_metal_srgb_transfer_t transfer;
    size_t bytes, uploaded, sample_bytes;
    NSUInteger lanes;
    uint32_t *result;
    uint32_t const *repair, *ward_stats;
    uint32_t failure;
    uint32_t work[HB_F32_PASSES];
    unsigned int i, retries, repaired;
    SIXELSTATUS status;
    int trace;
    double submitted, completed, gpu_ms, repair_start;
    uint64_t wait_begin, wait_return;
    int detail, body_ready;

    if (!grid || !pixels || !indexes || !palette || !colors ||
            !grid->width || !grid->height || !grid->stride ||
            limit == 0U || limit > 256U ||
            grid->width > UINT32_MAX / 12U / grid->height) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (grid->columns != (grid->width - 1U) / grid->stride + 1U ||
            grid->rows != (grid->height - 1U) / grid->stride + 1U ||
            grid->count != (size_t)grid->columns * grid->rows)
        return SIXEL_BAD_ARGUMENT;
    if (pixelformat != SIXEL_PIXELFORMAT_RGB888 &&
            pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32)
        return SIXEL_BAD_ARGUMENT;
    if (retry_conversion != NULL) {
        if (pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32)
            return SIXEL_BAD_ARGUMENT;
        *retry_conversion = 1;
        if (grid->count > HB_F32_MAX_SRGB_SAMPLES)
            return SIXEL_FALSE;
    }
    if (cover_soft && grid->count > HB_F32_MAX_SRGB_SAMPLES)
        return SIXEL_FALSE;
    (void)pthread_mutex_lock(&hb_f32_metal_lock);
    p.width = grid->width;
    p.stride = grid->stride;
    p.columns = grid->columns;
    p.samples = (uint32_t)grid->count;
    p.pixels = grid->width * grid->height;
    p.target = limit;
    p.ward = ward != NULL && ward->oversplit > limit;
    p.limit = p.ward ? ward->oversplit : limit;
    if (p.limit > 256U)
        p.limit = 256U;
    p.lloyd = p.ward ? ward->lloyd : 0U;
    p.representative = p.ward ? ward->representative : 0U;
    p.byte_input = pixelformat == SIXEL_PIXELFORMAT_RGB888;
    p.split = grid->count <= HB_F32_MAX_SRGB_SAMPLES;
    p.linear = retry_conversion != NULL;
    p.publish_count = p.ward || fs != NULL || body != NULL ||
        snap_policy != 0 || cover_anchors != 0U;
    p.average_colors = average_colors != 0;
    memset(&transfer, 0, sizeof(transfer));
    p.srgb_first = 0U;
    p.srgb_entries = 0U;
    sample_bytes = p.linear ? (size_t)p.samples * 3U * sizeof(uint32_t) : 0U;
    bytes = (size_t)p.pixels * (p.byte_input ? 3U : 12U);
    work[HB_F32_SAMPLE_SRGB] = p.samples;
    work[HB_F32_COLLECT] = p.samples;
    work[HB_F32_PALETTE] = p.limit;
    work[HB_F32_WEIGHT] = p.samples;
    work[HB_F32_SPLIT] = 256U;
    trace = sixel_trace_topic_is_enabled("palette_resident");
    detail = fs == NULL &&
        sixel_trace_topic_is_enabled("palette_resident_detail");
    status = SIXEL_FALSE;
    retries = 0U;
    submitted = 0.0;
    gpu_ms = 0.0;
    @autoreleasepool {
        if (sixel_gpu_device_acquire(&runtime) != SIXEL_OK)
            goto end;
        device = sixel_gpu_metal_device(runtime);
        if (device == nil || !hb_f32_metal_prepare(device) ||
                (p.ward && !hb_f32_metal_prepare_ward(device)))
            goto end;
        snap = snap_policy != 0 ?
            sixel_palette_snap_metal_float32_prepare(device) : nil;
        if ((snap_policy != 0 && snap == nil) ||
                (cover_anchors != 0U &&
                 !sixel_palette_cover_metal_float32_prepare(device, &cover,
                                                            cover_soft, 1)))
            goto end;
        if (cover_soft) {
            if (cover.histogram == nil)
                cover.histogram = [device newBufferWithLength:
                    28U * SIXEL_METAL_FLOAT32_COVER_CELLS
                    options:MTLResourceStorageModePrivate];
            if (cover.cells == nil)
                cover.cells = [device newBufferWithLength:
                    16U * SIXEL_METAL_FLOAT32_COVER_CELLS
                    options:MTLResourceStorageModePrivate];
            if (cover.histogram == nil || cover.cells == nil)
                goto end;
            cover.grid = (sixel_cover_metal_float32_grid_t){
                p.width, p.stride, p.columns, p.samples,
                p.linear ? 0U : p.byte_input, p.linear
            };
            cover.decode = hb_f32_metal_decode;
        }
        input = (__bridge id<MTLBuffer>)metal_input;
        uploaded = 0U;
        if ([input device] != device || [input contents] != pixels ||
                [input length] < bytes) {
            if (retry_conversion != NULL)
                goto end;
            if ([hb_f32_metal_input length] < bytes) {
                [hb_f32_metal_input release];
                hb_f32_metal_input = [device newBufferWithLength:bytes
                    options:MTLResourceStorageModeShared];
            }
            input = hb_f32_metal_input;
            if (input == nil)
                goto end;
            memcpy([input contents], pixels, bytes);
            uploaded = bytes;
        }
        if ([hb_f32_metal_indexes length] < p.pixels) {
            [hb_f32_metal_indexes release];
            hb_f32_metal_indexes = [device newBufferWithLength:p.pixels
                options:MTLResourceStorageModeShared];
            if (hb_f32_metal_indexes == nil)
                goto end;
        }
        if (p.linear) {
            if (!hb_f32_metal_prepare_samples(device, sample_bytes) ||
                sixel_filter_colors_metal_float32_transfer(
                    (__bridge void *)device, &transfer) != SIXEL_OK)
                goto end;
            p.srgb_first = transfer.first;
            p.srgb_entries = transfer.entries;
        }
        if (cover_soft)
            cover.source = p.linear ? hb_f32_metal_samples : input;
    submit:
        command = [hb_f32_metal_queue commandBuffer];
        blit = [command blitCommandEncoder];
        if (blit == nil)
            goto end;
        [blit fillBuffer:hb_f32_metal_slots
            range:NSMakeRange(0, [hb_f32_metal_slots length]) value:0];
        [blit fillBuffer:hb_f32_metal_result
            range:NSMakeRange(0, [hb_f32_metal_result length]) value:0];
        [blit fillBuffer:hb_f32_metal_weights
            range:NSMakeRange(0, [hb_f32_metal_weights length]) value:0];
        [blit fillBuffer:hb_f32_metal_registers
            range:NSMakeRange(0, [hb_f32_metal_registers length]) value:0];
        if (p.linear) {
            [blit fillBuffer:hb_f32_metal_raw_slots
                range:NSMakeRange(0, [hb_f32_metal_raw_slots length]) value:0];
            [blit fillBuffer:hb_f32_metal_raw_registers
                range:NSMakeRange(0, [hb_f32_metal_raw_registers length])
                value:0];
            [blit fillBuffer:hb_f32_metal_repair
                range:NSMakeRange(0, [hb_f32_metal_repair length]) value:0];
        }
        if (fs != NULL && fs->lookup != NULL)
            [blit fillBuffer:hb_f32_metal_palette
                range:NSMakeRange(0, [hb_f32_metal_palette length]) value:0];
        if (cover_soft)
            [blit fillBuffer:cover.histogram
                range:NSMakeRange(0, [cover.histogram length]) value:0];
        if (p.ward)
            [blit fillBuffer:hb_f32_metal_ward_stats
                range:NSMakeRange(0, 2U * sizeof(uint32_t)) value:0];
        [blit endEncoding];

        counters = nil;
        if (@available(macOS 11.0, *)) {
            if (detail)
                counters = hb_f32_metal_prepare_counters(device);
        }
        for (i = 0; i < HB_F32_CACHE; ++i) {
            if (!p.linear && i == HB_F32_SAMPLE_SRGB)
                continue;
            compute = nil;
            if (@available(macOS 11.0, *)) {
                if (counters != nil) {
                    pass = [MTLComputePassDescriptor computePassDescriptor];
                    attachment = pass.sampleBufferAttachments[0];
                    attachment.sampleBuffer = counters;
                    attachment.startOfEncoderSampleIndex = 2U * i;
                    attachment.endOfEncoderSampleIndex = 2U * i + 1U;
                    compute =
                        [command computeCommandEncoderWithDescriptor:pass];
                }
            }
            if (compute == nil)
                compute = [command computeCommandEncoder];
            if (compute == nil)
                goto end;
            [compute setComputePipelineState:hb_f32_metal_pass[i]];
            source = p.linear && i >= HB_F32_COLLECT ?
                hb_f32_metal_samples : input;
            [compute setBuffer:source offset:0 atIndex:0];
            [compute setBuffer:hb_f32_metal_decode offset:0 atIndex:1];
            [compute setBuffer:hb_f32_metal_slots offset:0 atIndex:2];
            [compute setBuffer:hb_f32_metal_occupied offset:0 atIndex:3];
            [compute setBuffer:hb_f32_metal_result offset:0 atIndex:4];
            [compute setBuffer:hb_f32_metal_palette offset:0 atIndex:5];
            [compute setBuffer:hb_f32_metal_registers offset:0 atIndex:6];
            [compute setBytes:&p length:sizeof(p) atIndex:7];
            [compute setBuffer:hb_f32_metal_indexes offset:0 atIndex:8];
            [compute setBuffer:hb_f32_metal_weights offset:0 atIndex:9];
            if (p.linear) {
                [compute setBuffer:hb_f32_metal_samples offset:0 atIndex:10];
                [compute setBuffer:hb_f32_metal_raw_slots offset:0 atIndex:11];
                [compute setBuffer:hb_f32_metal_raw_registers
                    offset:0 atIndex:12];
                if (i == HB_F32_SAMPLE_SRGB) {
                    [compute setBuffer:(__bridge id<MTLBuffer>)
                        transfer.coefficients offset:0 atIndex:13];
                    [compute setBytes:transfer.exact
                        length:sizeof(transfer.exact) atIndex:14];
                    [compute setBuffer:hb_f32_metal_repair
                        offset:0 atIndex:15];
                }
            }
            if (i == HB_F32_SPLIT)
                [compute setBuffer:p.ward ? hb_f32_metal_ward_work :
                    hb_f32_metal_weights offset:0 atIndex:16];
            lanes = i == HB_F32_SPLIT ? 256U :
                [hb_f32_metal_pass[i] threadExecutionWidth] * 4U;
            [compute dispatchThreads:MTLSizeMake(work[i], 1, 1)
                threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
            if (i == HB_F32_SPLIT && p.ward) {
                // Both split kernels use the device-written histogram size.
                [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
                [compute setComputePipelineState:hb_f32_ward_small];
                [compute dispatchThreadgroups:MTLSizeMake(1, 1, 1)
                    threadsPerThreadgroup:MTLSizeMake(32, 1, 1)];
            }
            [compute endEncoding];
        }
        if (p.ward) {
            compute = nil;
            if (@available(macOS 11.0, *)) {
                if (counters != nil) {
                    pass = [MTLComputePassDescriptor computePassDescriptor];
                    attachment = pass.sampleBufferAttachments[0];
                    attachment.sampleBuffer = counters;
                    attachment.startOfEncoderSampleIndex = 2U * HB_F32_PASSES;
                    attachment.endOfEncoderSampleIndex =
                        2U * HB_F32_PASSES + 1U;
                    compute =
                        [command computeCommandEncoderWithDescriptor:pass];
                }
            }
            if (compute == nil)
                compute = [command computeCommandEncoder];
            if (compute == nil)
                goto end;
            [compute setComputePipelineState:hb_f32_metal_ward];
            [compute setBuffer:hb_f32_metal_result offset:0 atIndex:0];
            [compute setBuffer:hb_f32_metal_palette offset:0 atIndex:1];
            [compute setBuffer:hb_f32_metal_ward_work offset:0 atIndex:2];
            [compute setBytes:&p length:sizeof(p) atIndex:3];
            [compute setBuffer:hb_f32_metal_ward_stats offset:0 atIndex:4];
            [compute dispatchThreadgroups:MTLSizeMake(1, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
            [compute endEncoding];
        }
        if (snap_policy != 0 || cover_anchors != 0U) {
            compute = [command computeCommandEncoder];
            if (compute == nil)
                goto end;
            if (snap_policy != 0)
                sixel_palette_snap_metal_float32_record(compute,
                    snap, hb_f32_metal_palette,
                    hb_f32_metal_result, 2u * sizeof(uint32_t),
                    hb_f32_metal_result, sizeof(uint32_t), p.target,
                    snap_policy, rate);
            if (cover_anchors != 0U)
                sixel_palette_cover_metal_float32_record(compute,
                    &cover, hb_f32_metal_palette,
                    hb_f32_metal_result, 2u * sizeof(uint32_t),
                    hb_f32_metal_result, sizeof(uint32_t), cover_capacity,
                    cover_anchors, cover_grow, nil, 0U, 0U);
            [compute endEncoding];
        }
        apply = (sixel_palette_apply_metal_float32_cached_t){
            input, hb_f32_metal_palette, hb_f32_metal_result,
            hb_f32_metal_indexes, hb_f32_metal_decode,
            (__bridge id<MTLBuffer>)transfer.coefficients,
            hb_f32_metal_slots, hb_f32_metal_occupied, hb_f32_metal_registers,
            hb_f32_metal_raw_slots, hb_f32_metal_raw_registers,
            hb_f32_metal_samples, hb_f32_metal_repair, transfer.exact,
            p.width, p.stride, p.columns, p.pixels, p.byte_input, p.linear,
            p.srgb_first, p.srgb_entries, fs == NULL ? 0U : p.target
        };
        if (sixel_palette_apply_metal_float32_record_cache(command,
                hb_f32_metal_pass + HB_F32_CACHE, &apply, counters,
                2U * HB_F32_CACHE) != SIXEL_OK)
            goto end;
        if (fs != NULL) {
            working = input;
            if (p.linear || p.byte_input) {
                if ([hb_f32_metal_working length] < 12U * p.pixels) {
                    [hb_f32_metal_working release];
                    hb_f32_metal_working = [device
                        newBufferWithLength:12U * p.pixels
                        options:MTLResourceStorageModePrivate];
                }
                working = hb_f32_metal_working;
                if (working == nil)
                    goto end;
                if (sixel_palette_apply_metal_float32_record_diffusion_source(
                        command, hb_f32_metal_pass[HB_F32_PASSES],
                        &apply, working) != SIXEL_OK)
                    goto end;
            }
            if (sixel_fs_metal_float32_record(command, working,
                    hb_f32_metal_palette, hb_f32_metal_result,
                    2u * sizeof(uint32_t), hb_f32_metal_indexes,
                    hb_f32_metal_result, sizeof(uint32_t), nil, p.width,
                    grid->height, p.target, fs, NULL) != SIXEL_OK)
                goto end;
        }
        body_ready = 0;
        if (body != NULL && (hb_f32_metal_body != NULL ||
            sixel_body_metal_resident_new(&hb_f32_metal_body) == SIXEL_OK)) {
            body_palette = (sixel_body_metal_palette_t){
                hb_f32_metal_palette, hb_f32_metal_result,
                hb_f32_metal_result, 2U * sizeof(uint32_t), sizeof(uint32_t),
                p.linear ? hb_f32_metal_repair : nil, 1
            };
            body_ready = sixel_body_metal_record(hb_f32_metal_body, command,
                hb_f32_metal_indexes, &body_palette, p.width, grid->height,
                cover_capacity, body_gri_limit) == SIXEL_OK;
        }
        if (trace && retries == 0U)
            submitted = sixel_timer_monotonic();
        wait_begin = detail ? sixel_gpu_metal_host_tick() : 0U;
        [command commit];
        [command waitUntilCompleted];
        wait_return = detail ? sixel_gpu_metal_host_tick() : 0U;
        if ([command status] != MTLCommandBufferStatusCompleted)
            goto end;
        completed = trace ? sixel_timer_monotonic() : 0.0;
        if (trace)
            gpu_ms += 1000.0 * (command.GPUEndTime - command.GPUStartTime);
        sixel_gpu_statistics_record_metal(command);
        if (detail) {
            sixel_gpu_metal_trace_wait(command, "heckbert.float32",
                wait_begin, wait_return);
            if (@available(macOS 11.0, *)) {
                if (counters != nil)
                    hb_f32_metal_trace_counters(counters, p.linear, p.ward);
            }
        }
        result = [hb_f32_metal_result contents];
        /* Low-color frames use the standalone point policy. Its contract
         * can differ from the selected diffusion query program. */
        if (fs != NULL && fs->lookup != NULL && result[0] <= p.target &&
                result[HB_F32_RESULT_FAILURE] == 0U)
            goto end;
        failure = result[HB_F32_RESULT_FAILURE];
        if (p.linear) {
            repair = [hb_f32_metal_repair contents];
            failure |= repair[0];
            *retry_conversion = (failure & HB_F32_DECLINE_SRGB) != 0U;
            if (*retry_conversion && !(failure & HB_F32_REPAIR_OVERFLOW) &&
                    retries < HB_F32_MAX_RETRIES) {
                repair_start = trace ? sixel_timer_monotonic() : 0.0;
                if (sixel_filter_colors_metal_float32_repair(&transfer,
                        repair + 1U, HB_F32_REPAIR_SLOTS,
                        &repaired) == SIXEL_OK) {
                    ++retries;
                    if (trace) {
                        sixel_trace_topic_message("palette_resident",
                            "LSXHBFP32REPAIR1|retry=%u|keys=%u|cpu_ms=%.4f",
                            retries, repaired, 1000.0 *
                                (sixel_timer_monotonic() - repair_start));
                    }
                    goto submit;
                }
            }
        }
        *colors = result[2] != 0U ? result[2] : result[0];
        if (failure != 0U || *colors == 0U || *colors > cover_capacity) {
            if (trace) {
                sixel_trace_topic_message("palette_resident",
                    "LSXHBFP32DECLINE1|bins=%u|reason=%u|srgb_fused=%d",
                    result[0], failure, p.linear != 0U);
            }
            goto end;
        }
        if (!body_ready ||
                sixel_body_metal_copy(hb_f32_metal_body, &body->bytes,
                                      &body->size) != SIXEL_OK) {
            memcpy(indexes, [hb_f32_metal_indexes contents], p.pixels);
            memcpy(palette, [hb_f32_metal_palette contents],
                   3U * sizeof(float) * *colors);
        }
        if (trace && p.ward) {
            ward_stats = [hb_f32_metal_ward_stats contents];
            sixel_trace_topic_message("palette_resident",
                "LSXHBFP32WARD1|oversplit=%u|merges=%u|lloyd=%u|target=%u",
                p.limit, ward_stats[0], ward_stats[1], p.target);
        }
        if (trace) {
            sixel_trace_topic_message("palette_resident",
                "LSXHBFP32RESIDENT1|bins=%u|colors=%u|upload_bytes=%"
                SIXEL_PRI_SIZE
                "|submit_to_complete_ms=%.4f|gpu_ms=%.4f|submissions=%u"
                "|completion_waits=%u|intermediate_readbacks=%u|srgb_fused=%d"
                "|srgb_sample_bytes=%" SIXEL_PRI_SIZE
                "|srgb_raster_bytes=%" SIXEL_PRI_SIZE
                "|snap=%d|cover_anchors=%u|snap_rate=%.9g|cover_soft=%u",
                result[0], *colors, SIXEL_PRINTF_SIZE(uploaded),
                1000.0 * (completed - submitted), gpu_ms,
                retries + 1U, retries + 1U, retries, p.linear != 0U,
                SIXEL_PRINTF_SIZE(sample_bytes),
                SIXEL_PRINTF_SIZE(fs != NULL && p.linear ?
                    12U * (size_t)p.pixels : 0U), snap_policy, cover_anchors,
                rate, cover_soft != 0);
        }
        status = SIXEL_OK;
end:
        (void)pthread_mutex_unlock(&hb_f32_metal_lock);
    }
    return status;
}

enum {
    HB_OKLAB_MAX = 32768,
    HB_OKLAB_THREADS = 128,
    HB_OKLAB_LEVELS = 15,
    HB_OKLAB_CUT_CHECKS = 8
};

typedef struct hb_oklab_params {
    uint32_t count, slots, limit, average_colors, width, columns, step;
    uint32_t grid_count;
} hb_oklab_params_t;

static pthread_mutex_t hb_oklab_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLCommandQueue> hb_oklab_queue;
static id<MTLComputePipelineState> hb_oklab_histogram, hb_oklab_compact;
static id<MTLComputePipelineState> hb_oklab_split;
static id<MTLComputePipelineState> hb_oklab_select;
static id<MTLComputePipelineState> hb_oklab_prune;
static float hb_oklab_rgb101_edges[100];
static id<MTLBuffer> hb_oklab_input, hb_oklab_extra;
static id<MTLBuffer> hb_oklab_slots, hb_oklab_weights;
static id<MTLBuffer> hb_oklab_points, hb_oklab_work, hb_oklab_result;
static id<MTLBuffer> hb_oklab_ranges;
static id<MTLBuffer> hb_oklab_nodes, hb_oklab_frontier, hb_oklab_levels;
static id<MTLBuffer> hb_oklab_ranks;

static int
hb_oklab_prepare(id<MTLDevice> device)
{
    static NSString *const names[] = {
        @"heckbert_oklab_histogram", @"heckbert_oklab_compact",
        @"heckbert_oklab_split", @"heckbert_oklab_select",
        @"heckbert_oklab_prune"
    };
    id<MTLComputePipelineState> *stages[5];
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSUInteger i;
    NSError *error;

    if (hb_oklab_queue != nil)
        return [hb_oklab_queue device] == device;
    source = [NSMutableString stringWithString:
        @"#define SIXEL_HECKBERT_OKLAB\n"];
    for (i = 0; i < sizeof(hb_f32_metal_source) /
            sizeof(hb_f32_metal_source[0]); ++i)
        [source appendString:@(hb_f32_metal_source[i])];
    options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [device newLibraryWithSource:source options:options error:&error];
    [options release];
    if (library == nil) {
        sixel_trace_topic_message("palette_resident", "OKLab compiler: %s",
            error == nil ? "unavailable" : [[error description] UTF8String]);
        return 0;
    }
    stages[0] = &hb_oklab_histogram;
    stages[1] = &hb_oklab_compact;
    stages[2] = &hb_oklab_split;
    stages[3] = &hb_oklab_select;
    stages[4] = &hb_oklab_prune;
    for (i = 0; i < 5; ++i) {
        if (*stages[i] != nil) continue;
        function = [library newFunctionWithName:names[i]];
        if (function != nil)
            *stages[i] = [device newComputePipelineStateWithFunction:function
                error:&error];
        [function release];
        if (*stages[i] == nil) {
            sixel_trace_topic_message("palette_resident", "OKLab pipeline: %s",
                error == nil ? "unavailable" :
                    [[error description] UTF8String]);
            break;
        }
    }
    [library release];
    if (i != 5 || hb_oklab_split.maxTotalThreadsPerThreadgroup <
            HB_OKLAB_THREADS)
        return 0;
    for (i = 0; i < 100; ++i)
        hb_oklab_rgb101_edges[i] =
            (float)sixel_color_decode_srgb(((double)i + 0.5) / 100.0);
    hb_oklab_queue = [device newCommandQueue];
    return hb_oklab_queue != nil;
}

static int
hb_oklab_reserve(id<MTLDevice> device, id<MTLBuffer> *buffer, size_t length,
    MTLResourceOptions options)
{
    if ([*buffer length] < length) {
        [*buffer release];
        *buffer = [device newBufferWithLength:length options:options];
    }
    return *buffer != nil;
}

static int
hb_oklab_compare(const float *a, const float *b, unsigned int axis)
{
    unsigned int c;

    if (a[axis] != b[axis]) return a[axis] < b[axis] ? -1 : 1;
    for (c = 0; c < 3; ++c)
        if (a[c] != b[c]) return a[c] < b[c] ? -1 : 1;
    return 0;
}

static int
hb_oklab_compare_l(const void *a, const void *b)
{
    return hb_oklab_compare(a, b, 0);
}

static int
hb_oklab_compare_a(const void *a, const void *b)
{
    return hb_oklab_compare(a, b, 1);
}

static int
hb_oklab_compare_b(const void *a, const void *b)
{
    return hb_oklab_compare(a, b, 2);
}

typedef struct hb_oklab_rank_entry {
    double score;
    unsigned int slot, start;
} hb_oklab_rank_entry_t;

static int
hb_oklab_rank_compare(const void *a, const void *b)
{
    hb_oklab_rank_entry_t const *x;
    hb_oklab_rank_entry_t const *y;

    x = a;
    y = b;
    if (x->score != y->score) return x->score > y->score ? -1 : 1;
    return (x->start > y->start) - (x->start < y->start);
}

/* The frame and histogram buffers already share host-visible storage.
 * Bound the access to the parents that require exact CPU evaluation. */
static int
hb_oklab_check_parent(const float *points, unsigned int distinct,
    unsigned int start, unsigned int size, unsigned int cut, unsigned int axis,
    unsigned int *samples, double children[2])
{
    static int (*const compare[])(const void *, const void *) = {
        hb_oklab_compare_l, hb_oklab_compare_a, hb_oklab_compare_b
    };
    float sorted[4u * SIXEL_HECKBERT_OKLAB_REPAIR_LIMIT];

    if (axis > 2u || size > SIXEL_HECKBERT_OKLAB_REPAIR_LIMIT ||
            start + size > distinct || cut >= size ||
            size > distinct - *samples)
        return 0;
    memcpy(sorted, points + 4u * start, size * 4u * sizeof(float));
    qsort(sorted, size, 4u * sizeof(float), compare[axis]);
    *samples += size;
    return sixel_palette_heckbert_oklab_reference_cut(sorted, size,
        cut, children);
}

/* Only overlapping final priority intervals need the CPU reference.
 * Read those parent slices from the existing mapped histogram and use
 * the original sort axis and child cut. The certified splits and unrelated
 * palette slots are left in place. */
static int
hb_oklab_repair_rank(float *palette, sixel_heckbert_oklab_rgb101_t *codes,
    const float *points, const uint32_t *ranges, unsigned int count,
    unsigned int distinct, unsigned int *repairs, unsigned int *samples)
{
    hb_oklab_rank_entry_t ranked[SIXEL_PALETTE_MAX];
    double scores[SIXEL_PALETTE_MAX], children[2];
    unsigned int slots[SIXEL_PALETTE_MAX];
    unsigned char scored[SIXEL_PALETTE_MAX] = {0};
    float colors[3u * SIXEL_PALETTE_MAX];
    sixel_heckbert_oklab_rgb101_t wire[SIXEL_PALETTE_MAX];
    unsigned int i, j, n, start, parent, size, cut, axis, next;

    n = 0;
    for (i = 0; i < count; ++i) {
        if ((ranges[4u * i + 2u] & 64u) == 0u) continue;
        start = ranges[4u * i] & 0xffffu;
        if (!scored[i]) {
            parent = ranges[4u * i] >> 16u;
            size = ranges[4u * i + 1u] >> 16u;
            axis = ranges[4u * i + 3u];
            cut = start == parent ? ranges[4u * i + 1u] & 0xffffu
                                  : start - parent;
            if (!hb_oklab_check_parent(points, distinct, parent, size, cut,
                    axis, samples, children))
                return 0;
            for (j = i; j < count; ++j) {
                if ((ranges[4u * j + 2u] & 64u) != 0u &&
                        (ranges[4u * j] >> 16u) == parent &&
                        (ranges[4u * j + 1u] >> 16u) == size) {
                    scored[j] = 1;
                    scores[j] = children[(ranges[4u * j] & 0xffffu) !=
                        parent];
                }
            }
        }
        slots[n] = i;
        ranked[n++] = (hb_oklab_rank_entry_t){scores[i], i, start};
    }
    qsort(ranked, n, sizeof(*ranked), hb_oklab_rank_compare);
    for (i = 0; i < n; ++i) {
        memcpy(colors + 3u * i, palette + 3u * ranked[i].slot,
            3u * sizeof(float));
        wire[i] = codes[ranked[i].slot];
    }
    for (i = 0; i < n; ++i) {
        next = slots[i];
        memcpy(palette + 3u * next, colors + 3u * i, 3u * sizeof(float));
        codes[next] = wire[i];
    }
    *repairs = n;
    return 1;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_heckbert_metal_oklab(void *source, const float *pixels,
    sixel_filter_sample_grid_t const *grid, size_t count, unsigned int limit,
    int average_colors, void **palette_storage, float **palette,
    unsigned int *colors, unsigned int *distinct, int *uncertain)
{
    static int (*const compare[])(const void *, const void *) = {
        hb_oklab_compare_l, hb_oklab_compare_a, hb_oklab_compare_b
    };
    sixel_gpu_device_interface_t *runtime;
    id<MTLDevice> device;
    id<MTLBuffer> input, output, extra;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> compute;
    hb_oklab_params_t p;
    SIXELSTATUS status;
    size_t input_bytes, extra_bytes, palette_bytes, capacity, i, j, c;
    void *storage;
    float *mapped;
    unsigned int repairs, weight, mass, rank_repairs, rank_samples;
    unsigned int cut_checks, cut_samples;
    size_t start, size;
    uint32_t const *result, *ranges;
    uint32_t level, *levels;
    float *points;
    double sum[3], exact_children[2];
    int native;

    if (uncertain != NULL) *uncertain = 0;
    if (count == 0 || count > HB_OKLAB_MAX || limit == 0 ||
            limit > SIXEL_PALETTE_MAX || pixels == NULL ||
            (grid != NULL && (grid->count > count || source == NULL ||
                grid->columns == 0 || grid->stride == 0 ||
                grid->height == 0 || grid->width == 0 ||
                grid->width > UINT32_MAX / grid->height)))
        return SIXEL_FALSE;
    input_bytes = (grid == NULL ? count : (size_t)grid->width * grid->height)
        * 3u * sizeof(*pixels);
    for (capacity = 1; capacity < count; capacity *= 2u) {}
    p = (hb_oklab_params_t){ (uint32_t)count, (uint32_t)(capacity * 2u),
        limit, (uint32_t)(average_colors != 0), grid != NULL ? grid->width : 0,
        grid != NULL ? grid->columns : 0, grid != NULL ? grid->stride : 0,
        grid != NULL ? (uint32_t)grid->count : (uint32_t)count };
    extra_bytes = (count - p.grid_count) * 3u * sizeof(*pixels);
    status = SIXEL_FALSE;
    storage = NULL;
    runtime = NULL;
    palette_bytes = SIXEL_PALETTE_MAX * 3u * sizeof(float);
    (void)pthread_mutex_lock(&hb_oklab_lock);
    @autoreleasepool {
        if (sixel_gpu_device_acquire(&runtime) != SIXEL_OK) goto end;
        device = sixel_gpu_metal_device(runtime);
        if (device == nil || !hb_oklab_prepare(device)) goto end;
        input = (__bridge id<MTLBuffer>)source;
        native = [input device] == device && [input length] >= input_bytes;
        if (!native) {
            if (grid != NULL || !hb_oklab_reserve(device, &hb_oklab_input,
                    input_bytes, MTLResourceStorageModeShared))
                goto end;
            input = hb_oklab_input;
            memcpy([input contents], pixels, input_bytes);
        }
        extra = input;
        if (extra_bytes != 0u) {
            if (!hb_oklab_reserve(device, &hb_oklab_extra, extra_bytes,
                    MTLResourceStorageModeShared))
                goto end;
            memcpy([hb_oklab_extra contents], pixels + 3u * p.grid_count,
                extra_bytes);
            extra = hb_oklab_extra;
        }
        if (!hb_oklab_reserve(device, &hb_oklab_slots, p.slots * 4u,
                MTLResourceStorageModePrivate) ||
            !hb_oklab_reserve(device, &hb_oklab_weights, p.slots * 4u,
                MTLResourceStorageModePrivate) ||
            !hb_oklab_reserve(device, &hb_oklab_points, capacity * 16u,
                MTLResourceStorageModeShared) ||
            !hb_oklab_reserve(device, &hb_oklab_work, capacity * 32u,
                MTLResourceStorageModePrivate) ||
            !hb_oklab_reserve(device, &hb_oklab_result, 12u,
                MTLResourceStorageModeShared) ||
            !hb_oklab_reserve(device, &hb_oklab_ranges, limit * 16u,
                MTLResourceStorageModeShared) ||
            !hb_oklab_reserve(device, &hb_oklab_nodes, capacity * 64u,
                MTLResourceStorageModePrivate) ||
            !hb_oklab_reserve(device, &hb_oklab_frontier, count * 8u,
                MTLResourceStorageModePrivate) ||
            !hb_oklab_reserve(device, &hb_oklab_levels,
                (HB_OKLAB_LEVELS + 1u) * 16u, MTLResourceStorageModeShared) ||
            !hb_oklab_reserve(device, &hb_oklab_ranks, 2048u * 4u,
                MTLResourceStorageModePrivate))
            goto end;
        /* Allow a retained frame to reserve the last palette slot in place. */
        mapped = sixel_gpu_metal_allocate_frame_pixels(
            palette_bytes + SIXEL_PALETTE_MAX *
                sizeof(sixel_heckbert_oklab_rgb101_t), &storage, 0);
        if (mapped == NULL) goto end;
        output = sixel_gpu_metal_frame_input(storage);
        if ([output device] != device) goto end;
        command = [hb_oklab_queue commandBuffer];
        blit = [command blitCommandEncoder];
        if (blit == nil) goto end;
        [blit fillBuffer:hb_oklab_slots range:NSMakeRange(0, p.slots * 4u)
                   value:0];
        [blit fillBuffer:hb_oklab_weights range:NSMakeRange(0, p.slots * 4u)
                   value:0];
        [blit fillBuffer:hb_oklab_result range:NSMakeRange(0, 12u) value:0];
        [blit fillBuffer:hb_oklab_ranks range:NSMakeRange(0, 8192u) value:0];
        [blit endEncoding];
        levels = [hb_oklab_levels contents];
        for (level = 0; level < HB_OKLAB_LEVELS; ++level) {
            levels[level * 4u] = level == 0;
            levels[level * 4u + 1u] = 1u;
            levels[level * 4u + 2u] = 1u;
        }
        levels[HB_OKLAB_LEVELS * 4u] = 0;
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:hb_oklab_slots offset:0 atIndex:1];
        [compute setBuffer:hb_oklab_weights offset:0 atIndex:2];
        [compute setBuffer:hb_oklab_result offset:0 atIndex:3];
        [compute setBytes:&p length:sizeof(p) atIndex:4];
        [compute setBuffer:hb_oklab_points offset:0 atIndex:5];
        [compute setBuffer:hb_oklab_work offset:0 atIndex:6];
        [compute setBuffer:output offset:0 atIndex:7];
        [compute setBuffer:hb_oklab_ranges offset:0 atIndex:8];
        [compute setBuffer:hb_oklab_nodes offset:0 atIndex:9];
        [compute setBuffer:hb_oklab_frontier offset:0 atIndex:10];
        [compute setBuffer:hb_oklab_levels offset:0 atIndex:11];
        [compute setBuffer:hb_oklab_ranks offset:0 atIndex:13];
        [compute setBuffer:extra offset:0 atIndex:14];
        [compute setComputePipelineState:hb_oklab_histogram];
        [compute dispatchThreads:MTLSizeMake(count, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(HB_OKLAB_THREADS, 1, 1)];
        [compute setComputePipelineState:hb_oklab_compact];
        [compute dispatchThreads:MTLSizeMake(p.slots, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(HB_OKLAB_THREADS, 1, 1)];
        for (level = 0; level < HB_OKLAB_LEVELS; ++level) {
            [compute setComputePipelineState:hb_oklab_split];
            [compute setBytes:&level length:sizeof(level) atIndex:12];
            [compute dispatchThreadgroupsWithIndirectBuffer:hb_oklab_levels
                indirectBufferOffset:level * 16u
                threadsPerThreadgroup:MTLSizeMake(HB_OKLAB_THREADS, 1, 1)];
            if (level >= 6 && level + 1 < HB_OKLAB_LEVELS) {
                [compute setComputePipelineState:hb_oklab_prune];
                [compute dispatchThreads:MTLSizeMake(1, 1, 1)
                    threadsPerThreadgroup:MTLSizeMake(
                        hb_oklab_prune.threadExecutionWidth, 1, 1)];
            }
        }
        [compute setBuffer:output offset:palette_bytes atIndex:15];
        [compute setBytes:hb_oklab_rgb101_edges
            length:sizeof(hb_oklab_rgb101_edges) atIndex:16];
        [compute setComputePipelineState:hb_oklab_select];
        [compute dispatchThreadgroups:MTLSizeMake(1, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(HB_OKLAB_THREADS, 1, 1)];
        [compute endEncoding];
        [command commit];
        sixel_thread_work_end();
        [command waitUntilCompleted];
        sixel_thread_work_begin();
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted) goto end;
        result = [hb_oklab_result contents];
        if (result[0] == 0 || (result[1] & ~64u) != 0u) {
            /* Widest-axis, cut and box-priority certification flags. */
            if (uncertain != NULL) *uncertain = (result[1] & 14u) != 0;
            sixel_trace_topic_message("palette_resident",
                "OKLab solve declined distinct=%u flags=%u gpu_ms=%.3f",
                result[0], result[1],
                1000.0 * (command.GPUEndTime - command.GPUStartTime));
            goto end;
        }
        repairs = rank_repairs = rank_samples = cut_samples = 0;
        cut_checks = result[0] > limit ? levels[0] : 0u;
        if (cut_checks > HB_OKLAB_CUT_CHECKS) goto end;
        points = [hb_oklab_points contents];
        for (i = 0; i < cut_checks; ++i) {
            start = levels[2u + 2u * i];
            size = levels[3u + 2u * i];
            if (!hb_oklab_check_parent(points, result[0], start & 0xffffu,
                    start >> 16u, size & 0xffffu, size >> 16u,
                    &cut_samples, exact_children)) {
                if (uncertain != NULL) *uncertain = 1;
                sixel_trace_topic_message("palette_resident",
                    "OKLab cut verification declined distinct=%u"
                    " check=%u/%u", result[0], (unsigned int)i + 1u,
                    cut_checks);
                goto end;
            }
        }
        if (result[0] > limit) {
            points = [hb_oklab_points contents];
            ranges = [hb_oklab_ranges contents];
            for (i = 0; i < limit; ++i) {
                if ((ranges[4u * i + 2u] & 1u) == 0u) continue;
                start = ranges[4u * i] & 0xffffu;
                size = ranges[4u * i + 1u] & 0xffffu;
                qsort(points + 4u * start, size,
                    4u * sizeof(float), compare[ranges[4u * i + 3u]]);
                memset(sum, 0, sizeof(sum));
                mass = 0;
                for (j = start; j < start + size; ++j) {
                    weight = average_colors ? 1u : (unsigned)points[4*j+3];
                    for (c = 0; c < 3; ++c)
                        sum[c] += (double)points[4*j+c] * 255.0 * weight;
                    mass += weight;
                }
                for (c = 0; c < 3; ++c)
                    mapped[3*i+c] = (float)(sum[c] / mass / 255.0);
                ++repairs;
            }
        }
        rank_samples = cut_samples;
        if (result[1] == 64u && !hb_oklab_repair_rank(mapped,
                (void *)(mapped + 3u * SIXEL_PALETTE_MAX),
                [hb_oklab_points contents], [hb_oklab_ranges contents],
                limit, result[0], &rank_repairs, &rank_samples)) {
            if (uncertain != NULL) *uncertain = 1;
            sixel_trace_topic_message("palette_resident",
                "OKLab final rank repair declined distinct=%u", result[0]);
            goto end;
        }
        /* Repair still spends part of the CPU budget. Keep the existing
         * probe cadence for streams that repeatedly need host checks. */
        if (uncertain != NULL)
            *uncertain = cut_checks != 0u || rank_repairs != 0u;
        *palette_storage = storage;
        storage = NULL;
        *palette = mapped;
        *distinct = result[0];
        *colors = result[0] < limit ? result[0] : limit;
        sixel_trace_topic_message("palette_resident",
            "LSXHBOK1|distinct=%u|colors=%u|native=%d|repairs=%u|"
            "extra=%u|cut_checks=%u|cut_samples=%u|cutoff_checked=%u|"
            "rank_repairs=%u|rank_samples=%u|gpu_ms=%.3f",
            *distinct, *colors, native, repairs, p.count - p.grid_count,
            cut_checks, cut_samples, result[0] > limit ? levels[1] : 0u,
            rank_repairs,
            rank_samples - cut_samples,
            1000.0 * (command.GPUEndTime - command.GPUStartTime));
        status = SIXEL_OK;
    }
end:
    if (storage != NULL) sixel_gpu_metal_release_frame_pixels(storage);
    if (runtime != NULL) runtime->vtbl->unref(runtime);
    pthread_mutex_unlock(&hb_oklab_lock);
    return status;
}

#endif
