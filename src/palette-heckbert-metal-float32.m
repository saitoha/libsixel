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
#include "palette-heckbert-metal-float32.h"
#include "pixelformat.h"
#include "timer.h"

static char const *const hb_f32_metal_source[] = {
#include "generated-metal/palette-heckbert-metal-float32-shader.inc.h"
};

typedef struct hb_f32_metal_params {
    uint32_t width, stride, columns, samples, pixels, limit, byte_input;
    uint32_t split;
} hb_f32_metal_params_t;

enum {
    HB_F32_COLLECT, HB_F32_PALETTE, HB_F32_WEIGHT, HB_F32_SPLIT, HB_F32_CACHE,
    HB_F32_APPLY, HB_F32_PASSES
};

enum {
    HB_F32_RESULT_FAILURE = 1U,
    HB_F32_DECLINE_SRGB = 8U
};

static pthread_mutex_t hb_f32_metal_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLComputePipelineState> hb_f32_metal_pass[HB_F32_PASSES];
static id<MTLCommandQueue> hb_f32_metal_queue;
static id<MTLBuffer> hb_f32_metal_input, hb_f32_metal_indexes;
static id<MTLBuffer> hb_f32_metal_slots, hb_f32_metal_occupied;
static id<MTLBuffer> hb_f32_metal_result, hb_f32_metal_palette;
static id<MTLBuffer> hb_f32_metal_registers, hb_f32_metal_decode;
static id<MTLBuffer> hb_f32_metal_weights;
static id<MTLBuffer> hb_f32_metal_gamma;

static int
hb_f32_metal_prepare(id<MTLDevice> device)
{
    static NSString *const names[] = {
        @"heckbert_f32_collect", @"heckbert_f32_palette",
        @"heckbert_f32_weights", @"heckbert_f32_split", @"heckbert_f32_cache",
        @"heckbert_f32_apply"
    };
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    float decode[256];
    unsigned int i;

    if (hb_f32_metal_queue != nil)
        return 1;
    source = [NSMutableString string];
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
    for (i = 0; library != nil && i < HB_F32_PASSES; ++i) {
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
    for (i = 0; i < HB_F32_PASSES; ++i) {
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
hb_f32_metal_trace_counters(id<MTLCounterSampleBuffer> counters)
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
        started = samples[2U * i].timestamp;
        ended = samples[2U * i + 1U].timestamp;
        if (started == MTLCounterErrorValue || ended == MTLCounterErrorValue ||
                ended < started)
            return;
        elapsed[i] = (double)(ended - started) * 1.0e-6;
    }
    sixel_trace_topic_message("palette_resident_detail",
        "LSXHBFP32PASS1|collect_ms=%.4f|palette_ms=%.4f|weights_ms=%.4f"
        "|split_ms=%.4f|query_cache_ms=%.4f|apply_ms=%.4f",
        elapsed[HB_F32_COLLECT], elapsed[HB_F32_PALETTE],
        elapsed[HB_F32_WEIGHT], elapsed[HB_F32_SPLIT], elapsed[HB_F32_CACHE],
        elapsed[HB_F32_APPLY]);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_heckbert_metal_float32(sixel_filter_sample_grid_t const *grid,
    void *metal_input, void const *pixels, int pixelformat, unsigned int limit,
    unsigned char *indexes, float *palette, unsigned int *colors,
    int *retry_conversion)
{
    sixel_gpu_device_interface_t *runtime;
    id<MTLDevice> device;
    id<MTLBuffer> input;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> compute;
    id<MTLCounterSampleBuffer> counters;
    MTLComputePassDescriptor *pass;
    MTLComputePassSampleBufferAttachmentDescriptor *attachment;
    hb_f32_metal_params_t p;
    size_t bytes, uploaded;
    NSUInteger lanes;
    uint32_t *result;
    uint32_t work[HB_F32_PASSES];
    unsigned int i;
    SIXELSTATUS status;
    int trace;
    double submitted, completed;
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
    }
    (void)pthread_mutex_lock(&hb_f32_metal_lock);
    p.width = grid->width;
    p.stride = grid->stride;
    p.columns = grid->columns;
    p.samples = (uint32_t)grid->count;
    p.pixels = grid->width * grid->height;
    p.limit = limit;
    p.byte_input = pixelformat == SIXEL_PIXELFORMAT_RGB888;
    p.split = grid->count <= 65536U;
    bytes = (size_t)p.pixels * (p.byte_input ? 3U : 12U);
    work[HB_F32_COLLECT] = p.samples;
    work[HB_F32_PALETTE] = p.limit;
    work[HB_F32_WEIGHT] = p.samples;
    work[HB_F32_SPLIT] = 256U;
    work[HB_F32_CACHE] = 256U;
    work[HB_F32_APPLY] = (p.pixels + 3U) / 4U;
    trace = sixel_trace_topic_is_enabled("palette_resident");
    detail = sixel_trace_topic_is_enabled("palette_resident_detail");
    status = SIXEL_FALSE;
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
        [blit endEncoding];

        if (retry_conversion != NULL) {
            if ([hb_f32_metal_gamma length] < bytes) {
                [hb_f32_metal_gamma release];
                hb_f32_metal_gamma = [device newBufferWithLength:bytes
                    options:MTLResourceStorageModePrivate];
            }
            if (sixel_filter_colors_metal_float32_encode(
                    (__bridge void *)command, (__bridge void *)input,
                    (__bridge void *)hb_f32_metal_gamma, 3U * p.pixels,
                    (__bridge void *)hb_f32_metal_result,
                    HB_F32_RESULT_FAILURE * sizeof(uint32_t),
                    HB_F32_DECLINE_SRGB) != SIXEL_OK)
                goto end;
            /* A rounding miss uses the same GPU rejection word tested by
             * the following passes. The source survives a staged retry. */
            input = hb_f32_metal_gamma;
        }

        counters = nil;
        if (@available(macOS 11.0, *)) {
            if (detail)
                counters = hb_f32_metal_prepare_counters(device);
        }
        for (i = 0; i < HB_F32_PASSES; ++i) {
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
            [compute setBuffer:input offset:0 atIndex:0];
            [compute setBuffer:hb_f32_metal_decode offset:0 atIndex:1];
            [compute setBuffer:hb_f32_metal_slots offset:0 atIndex:2];
            [compute setBuffer:hb_f32_metal_occupied offset:0 atIndex:3];
            [compute setBuffer:hb_f32_metal_result offset:0 atIndex:4];
            [compute setBuffer:hb_f32_metal_palette offset:0 atIndex:5];
            [compute setBuffer:hb_f32_metal_registers offset:0 atIndex:6];
            [compute setBytes:&p length:sizeof(p) atIndex:7];
            [compute setBuffer:hb_f32_metal_indexes offset:0 atIndex:8];
            [compute setBuffer:hb_f32_metal_weights offset:0 atIndex:9];
            lanes = i == HB_F32_SPLIT ? 256U :
                [hb_f32_metal_pass[i] threadExecutionWidth] * 4U;
            [compute dispatchThreads:MTLSizeMake(work[i], 1, 1)
                threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
            [compute endEncoding];
        }
        submitted = trace ? sixel_timer_monotonic() : 0.0;
        wait_begin = detail ? sixel_gpu_metal_host_tick() : 0U;
        [command commit];
        [command waitUntilCompleted];
        wait_return = detail ? sixel_gpu_metal_host_tick() : 0U;
        if ([command status] != MTLCommandBufferStatusCompleted)
            goto end;
        completed = trace ? sixel_timer_monotonic() : 0.0;
        sixel_gpu_statistics_record_metal(command);
        if (detail) {
            sixel_gpu_metal_trace_wait(command, "heckbert.float32",
                wait_begin, wait_return);
            if (@available(macOS 11.0, *)) {
                if (counters != nil)
                    hb_f32_metal_trace_counters(counters);
            }
        }
        result = [hb_f32_metal_result contents];
        if (retry_conversion != NULL)
            *retry_conversion = result[HB_F32_RESULT_FAILURE] ==
                HB_F32_DECLINE_SRGB;
        *colors = result[2] != 0U ? result[2] : result[0];
        if (result[HB_F32_RESULT_FAILURE] != 0U ||
                *colors == 0U || *colors > limit) {
            if (trace) {
                sixel_trace_topic_message("palette_resident",
                    "LSXHBFP32DECLINE1|bins=%u|reason=%u|srgb_fused=%d",
                    result[0], result[HB_F32_RESULT_FAILURE],
                    retry_conversion != NULL);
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
                "|submit_to_complete_ms=%.4f|gpu_ms=%.4f|submissions=1"
                "|completion_waits=1|intermediate_readbacks=0|srgb_fused=%d",
                result[0], *colors, SIXEL_PRINTF_SIZE(uploaded),
                1000.0 * (completed - submitted),
                1000.0 * (command.GPUEndTime - command.GPUStartTime),
                retry_conversion != NULL);
        }
        status = SIXEL_OK;
end:
        (void)pthread_mutex_unlock(&hb_f32_metal_lock);
    }
    return status;
}
#endif
