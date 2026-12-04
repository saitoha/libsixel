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
#include <string.h>
#include "bit-scan.h"
#include "colorspace.h"
#include "filter-colors-metal-float32.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "timer.h"

static char const *const colors_srgb_source[] = {
#include "generated-metal/filter-colors-metal-float32-shader.inc.h"
};

enum {
    SRGB_BLOCK_SHIFT = 12,
    SRGB_FIRST = 118u << (23 - SRGB_BLOCK_SHIFT),
    SRGB_ENTRIES = 13u << (23 - SRGB_BLOCK_SHIFT),
    SRGB_REPAIR_CACHE_SIZE = 256
};

typedef struct colors_srgb_params {
    uint32_t count, first, entries, decline;
} colors_srgb_params_t;

typedef struct colors_srgb_repair_entry {
    uint32_t key;
    float value;
} colors_srgb_repair_entry_t;

static pthread_mutex_t colors_srgb_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLCommandQueue> colors_srgb_queue;
static id<MTLComputePipelineState> colors_srgb_pipeline;
static id<MTLBuffer> colors_srgb_coefficients;
static id<MTLBuffer> colors_srgb_repairs;
static id<MTLBuffer> colors_srgb_exact;

static int
colors_srgb_prepare(id<MTLDevice> device)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    size_t i;
    union {
        uint32_t bits;
        float value;
    } x;
    float *table;
    double base, powered, relative, step, exponent;

    if (colors_srgb_pipeline == nil) {
        source = [NSMutableString string];
        for (i = 0; i < sizeof(colors_srgb_source) /
                sizeof(colors_srgb_source[0]); ++i)
            [source appendString:[NSString stringWithUTF8String:
                colors_srgb_source[i]]];
        options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [options setFastMathEnabled:NO];
#pragma clang diagnostic pop
        library = [device newLibraryWithSource:source options:options
            error:NULL];
        [options release];
        function = [library newFunctionWithName:@"colors_srgb_float32"];
        if (function != nil) {
            colors_srgb_pipeline =
                [device newComputePipelineStateWithFunction:function
                    error:NULL];
        }
        [function release];
        [library release];
    }
    if ([colors_srgb_pipeline threadExecutionWidth] != 32u ||
            [colors_srgb_pipeline device] != device)
        return 0;
    if (colors_srgb_coefficients == nil) {
        colors_srgb_coefficients = [device newBufferWithLength:
            SRGB_ENTRIES * 4u * sizeof(float)
            options:MTLResourceStorageModeShared];
        if (colors_srgb_coefficients == nil) return 0;
        table = [colors_srgb_coefficients contents];
        exponent = 1.0 / 2.4;
        for (i = 0; i < SRGB_ENTRIES; ++i) {
            x.bits = (uint32_t)(SRGB_FIRST + i) << SRGB_BLOCK_SHIFT;
            step = ldexp(1.0, (int)(x.bits >> 23) - 127 - 11);
            relative = step / x.value;
            powered = 1.055 * pow((double)x.value, exponent);
            base = powered - 0.055;
            table[0] = (float)base;
            table[1] = (float)(base - (double)table[0]);
            table[2] = (float)(powered * exponent * relative);
            table[3] = (float)(powered * exponent * (exponent - 1.0) *
                relative * relative * 0.5);
            table += 4;
        }
    }
    if (colors_srgb_exact == nil) {
        colors_srgb_exact = [device newBufferWithLength:
            SRGB_REPAIR_CACHE_SIZE * sizeof(colors_srgb_repair_entry_t)
            options:MTLResourceStorageModeShared];
        if (colors_srgb_exact == nil) return 0;
        memset([colors_srgb_exact contents], 0xff,
            [colors_srgb_exact length]);
    }
    return 1;
}

/* The shared coefficients are immutable. For a caller-owned command,
 * capture a snapshot of the CPU repair cache while holding its lock. */
static int
colors_srgb_encode(id<MTLCommandBuffer> command, id<MTLBuffer> input,
    id<MTLBuffer> output, uint32_t count, id<MTLBuffer> failure,
    NSUInteger offset, uint32_t reason)
{
    id<MTLComputeCommandEncoder> compute;
    colors_srgb_params_t p;

    compute = [command computeCommandEncoder];
    if (compute == nil)
        return 0;
    p.count = count;
    p.first = SRGB_FIRST;
    p.entries = SRGB_ENTRIES;
    p.decline = reason;
    [compute setComputePipelineState:colors_srgb_pipeline];
    [compute setBuffer:input offset:0 atIndex:0];
    [compute setBuffer:output offset:0 atIndex:1];
    [compute setBuffer:colors_srgb_coefficients offset:0 atIndex:2];
    [compute setBuffer:reason ? failure : colors_srgb_repairs
                offset:0 atIndex:3];
    [compute setBytes:&p length:sizeof(p) atIndex:4];
    if (reason) {
        [compute setBytes:[colors_srgb_exact contents]
                   length:[colors_srgb_exact length] atIndex:5];
    } else {
        [compute setBuffer:colors_srgb_exact offset:0 atIndex:5];
    }
    [compute setBuffer:failure offset:offset atIndex:6];
    [compute dispatchThreadgroups:MTLSizeMake((count + 31u) / 32u, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(32, 1, 1)];
    [compute endEncoding];
    return 1;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_float32_encode(void *command_handle, void *source,
    void *destination, size_t count, void *failure_handle, size_t offset,
    uint32_t reason)
{
    id<MTLCommandBuffer> command;
    id<MTLBuffer> input, output, failure;
    id<MTLDevice> device;
    SIXELSTATUS status;

    command = (__bridge id<MTLCommandBuffer>)command_handle;
    input = (__bridge id<MTLBuffer>)source;
    output = (__bridge id<MTLBuffer>)destination;
    failure = (__bridge id<MTLBuffer>)failure_handle;
    if (count == 0u || count > UINT32_MAX - 32u || reason == 0u ||
            command == nil || input == nil || output == nil ||
            failure == nil || offset % sizeof(uint32_t) != 0u ||
            [failure length] < sizeof(uint32_t) ||
            offset > [failure length] - sizeof(uint32_t) ||
            pthread_mutex_trylock(&colors_srgb_lock) != 0)
        return SIXEL_FALSE;
    device = [command device];
    status = SIXEL_FALSE;
    if ([input device] == device && [output device] == device &&
            [failure device] == device &&
            [input length] >= count * sizeof(float) &&
            [output length] >= count * sizeof(float) &&
            colors_srgb_prepare(device) &&
            colors_srgb_encode(command, input, output, (uint32_t)count,
                               failure, offset, reason))
        status = SIXEL_OK;
    pthread_mutex_unlock(&colors_srgb_lock);
    return status;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_float32(void *source, float const *linear,
    size_t count, void *destination, float *gamma)
{
    id<MTLBuffer> input, output;
    id<MTLDevice> device;
    id<MTLCommandBuffer> command;
    uint32_t const *repairs;
    colors_srgb_repair_entry_t *exact;
    uint32_t mask, key;
    size_t groups, bytes, i, index, slot, repaired, evaluated;
    SIXELSTATUS status;
    int trace;
    double start, submitted, complete;

    if (count == 0u || count > UINT32_MAX - 32u || source == NULL ||
            destination == NULL || linear == NULL || gamma == NULL ||
            pthread_mutex_trylock(&colors_srgb_lock) != 0)
        return SIXEL_FALSE;
    input = (__bridge id<MTLBuffer>)source;
    output = (__bridge id<MTLBuffer>)destination;
    groups = (count + 31u) / 32u;
    bytes = groups * sizeof(*repairs);
    status = SIXEL_FALSE;
    trace = sixel_trace_topic_is_enabled("workspace");
    start = trace ? sixel_timer_monotonic() : 0.0;
    @autoreleasepool {
        device = [input device];
        if ([output device] != device ||
                [input length] < count * sizeof(float) ||
                [output length] < count * sizeof(float) ||
                !colors_srgb_prepare(device))
            goto end;
        if ([colors_srgb_repairs length] < bytes) {
            [colors_srgb_repairs release];
            colors_srgb_repairs = [device newBufferWithLength:bytes
                options:MTLResourceStorageModeShared];
            if (colors_srgb_repairs == nil) goto end;
        }
        if (colors_srgb_queue == nil)
            colors_srgb_queue = [device newCommandQueue];
        command = [colors_srgb_queue commandBuffer];
        if (!colors_srgb_encode(command, input, output, (uint32_t)count,
                                colors_srgb_repairs, 0u, 0u))
            goto end;
        submitted = trace ? sixel_timer_monotonic() : 0.0;
        [command commit];
        [command waitUntilCompleted];
        complete = trace ? sixel_timer_monotonic() : 0.0;
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted) goto end;
        repairs = [colors_srgb_repairs contents];
        exact = [colors_srgb_exact contents];
        repaired = 0u;
        evaluated = 0u;
        /* The command has finished reading the cache. Remember exact CPU
         * results by source bits for repeated values in later commands. */
        for (i = 0; i < groups; ++i) {
            for (mask = repairs[i]; mask != 0u; mask &= mask - 1u) {
                index = i * 32u + (unsigned)sixel_bit_scan_forward64(mask);
                memcpy(&key, linear + index, sizeof(key));
                if ((key & 0x7f800000u) == 0x7f800000u)
                    goto end;
                slot = (key ^ (key >> 11u) ^ (key >> 21u)) &
                       (SRGB_REPAIR_CACHE_SIZE - 1U);
                if (exact[slot].key != key) {
                    exact[slot].value = (float)sixel_color_encode_srgb(
                        linear[index]);
                    exact[slot].key = key;
                    ++evaluated;
                }
                gamma[index] = exact[slot].value;
                ++repaired;
            }
        }
        if (trace) {
            sixel_trace_topic_message("workspace",
                "metal-srgb channels=%u repaired=%u evaluations=%u "
                "setup_ms=%.3f wait_ms=%.3f gpu_ms=%.3f repair_ms=%.3f",
                (unsigned int)count, (unsigned int)repaired,
                (unsigned int)evaluated,
                1000.0 * (submitted - start),
                1000.0 * (complete - submitted),
                1000.0 * ([command GPUEndTime] - [command GPUStartTime]),
                1000.0 * (sixel_timer_monotonic() - complete));
        }
        status = SIXEL_OK;
    }
end:
    pthread_mutex_unlock(&colors_srgb_lock);
    return status;
}
#endif
