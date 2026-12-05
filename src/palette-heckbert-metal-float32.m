/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

#include "compat_stub.h"
#include "filter-colors-metal-float32.h"
#include "gpu-palette.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "palette-apply-metal-float32.h"
#include "palette-heckbert-metal-float32.h"
#include "pixelformat.h"
#include "timer.h"

static char const *const hb_f32_metal_source[] = {
#include "generated-metal/palette-heckbert-metal-float32-shader.inc.h"
};

typedef struct hb_f32_metal_params {
    uint32_t width, stride, columns, samples, pixels, limit, byte_input;
    uint32_t split, linear, srgb_first, srgb_entries;
    uint32_t publish_count, average_colors;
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
    [library release];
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
        if (hb_f32_metal_queue != nil)
            return 1;
    }
failure:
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
        descriptor.sampleCount = 2U * HB_F32_PASSES;
        counters = [device newCounterSampleBufferWithDescriptor:descriptor
            error:NULL];
        [descriptor release];
        break;
    }
    return counters;
}

static void
hb_f32_metal_trace_counters(id<MTLCounterSampleBuffer> counters, int linear)
    API_AVAILABLE(macos(11.0))
{
    NSData *data;
    MTLCounterResultTimestamp const *samples;
    double elapsed[HB_F32_PASSES];
    unsigned int i;
    uint64_t started, ended;

    data = [counters resolveCounterRange:NSMakeRange(0, 2U * HB_F32_PASSES)];
    if ([data length] < sizeof(*samples) * 2U * HB_F32_PASSES)
        return;
    samples = [data bytes];
    for (i = 0U; i < HB_F32_PASSES; ++i) {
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
        "|srgb_samples_ms=%.4f|srgb_cache_ms=%.4f",
        elapsed[HB_F32_COLLECT], elapsed[HB_F32_PALETTE],
        elapsed[HB_F32_WEIGHT], elapsed[HB_F32_SPLIT], elapsed[HB_F32_CACHE],
        elapsed[HB_F32_APPLY], elapsed[HB_F32_SAMPLE_SRGB],
        elapsed[HB_F32_CACHE_SRGB]);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_heckbert_metal_float32(sixel_filter_sample_grid_t const *grid,
    void *metal_input, void const *pixels, int pixelformat, unsigned int limit,
    unsigned char *indexes, float *palette, unsigned int *colors,
    int *retry_conversion, int average_colors,
    sixel_fs_metal_float32_resident_options_t const *fs)
{
    sixel_gpu_device_interface_t *runtime;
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
    sixel_metal_srgb_transfer_t transfer;
    size_t bytes, uploaded, sample_bytes;
    NSUInteger lanes;
    uint32_t *result;
    uint32_t const *repair;
    uint32_t failure;
    uint32_t work[HB_F32_PASSES];
    unsigned int i, retries, repaired;
    SIXELSTATUS status;
    int trace;
    double submitted, completed, gpu_ms, repair_start;
    uint64_t wait_begin, wait_return;
    int detail;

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
    (void)pthread_mutex_lock(&hb_f32_metal_lock);
    p.width = grid->width;
    p.stride = grid->stride;
    p.columns = grid->columns;
    p.samples = (uint32_t)grid->count;
    p.pixels = grid->width * grid->height;
    p.limit = limit;
    p.byte_input = pixelformat == SIXEL_PIXELFORMAT_RGB888;
    p.split = grid->count <= HB_F32_MAX_SRGB_SAMPLES;
    p.linear = retry_conversion != NULL;
    p.publish_count = fs != NULL;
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
        if (device == nil || !hb_f32_metal_prepare(device))
            goto end;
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
            lanes = i == HB_F32_SPLIT ? 256U :
                [hb_f32_metal_pass[i] threadExecutionWidth] * 4U;
            [compute dispatchThreads:MTLSizeMake(work[i], 1, 1)
                threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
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
            p.srgb_first, p.srgb_entries, fs == NULL ? 0U : p.limit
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
                    grid->height, p.limit, fs, NULL) != SIXEL_OK)
                goto end;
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
                    hb_f32_metal_trace_counters(counters, p.linear);
            }
        }
        result = [hb_f32_metal_result contents];
        /* Low-color frames use the standalone point policy. Its contract
         * can differ from the selected diffusion query program. */
        if (fs != NULL && fs->lookup != NULL && result[0] <= p.limit &&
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
        if (failure != 0U || *colors == 0U || *colors > limit) {
            if (trace) {
                sixel_trace_topic_message("palette_resident",
                    "LSXHBFP32DECLINE1|bins=%u|reason=%u|srgb_fused=%d",
                    result[0], failure, p.linear != 0U);
            }
            goto end;
        }
        memcpy(indexes, [hb_f32_metal_indexes contents], p.pixels);
        memcpy(palette, [hb_f32_metal_palette contents],
               3U * sizeof(float) * *colors);
        if (trace) {
            sixel_trace_topic_message("palette_resident",
                "LSXHBFP32RESIDENT1|bins=%u|colors=%u|upload_bytes=%"
                SIXEL_PRI_SIZE
                "|submit_to_complete_ms=%.4f|gpu_ms=%.4f|submissions=%u"
                "|completion_waits=%u|intermediate_readbacks=%u|srgb_fused=%d"
                "|srgb_sample_bytes=%" SIXEL_PRI_SIZE
                "|srgb_raster_bytes=%" SIXEL_PRI_SIZE,
                result[0], *colors, SIXEL_PRINTF_SIZE(uploaded),
                1000.0 * (completed - submitted), gpu_ms,
                retries + 1U, retries + 1U, retries, p.linear != 0U,
                SIXEL_PRINTF_SIZE(sample_bytes),
                SIXEL_PRINTF_SIZE(fs != NULL && p.linear ?
                    12U * (size_t)p.pixels : 0U));
        }
        status = SIXEL_OK;
end:
        (void)pthread_mutex_unlock(&hb_f32_metal_lock);
    }
    return status;
}
#endif
