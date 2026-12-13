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
    SRGB_REPAIR_BITS = 32,
    SRGB_REPAIR_CACHE_SIZE = 256
};

typedef struct colors_srgb_params {
    uint32_t count, first, entries;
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

static size_t
colors_srgb_exact_slot(uint32_t key)
{
    return (key ^ (key >> 11u) ^ (key >> 21u)) &
           (SRGB_REPAIR_CACHE_SIZE - 1U);
}

static void
colors_srgb_fill_exact(colors_srgb_repair_entry_t *entry, uint32_t key)
{
    float linear;

    memcpy(&linear, &key, sizeof(linear));
    entry->value = (float)sixel_color_encode_srgb(linear);
    entry->key = key;
}

SIXEL_INTERNAL_API void
sixel_filter_colors_metal_float32_append_shader(void *source)
{
    NSMutableString *program;
    size_t i;

    program = (__bridge NSMutableString *)source;
    for (i = 0; i < sizeof(colors_srgb_source) /
            sizeof(colors_srgb_source[0]); ++i)
        [program appendString:[NSString stringWithUTF8String:
            colors_srgb_source[i]]];
}

static int
colors_srgb_prepare(id<MTLDevice> device)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    if (colors_srgb_pipeline == nil) {
        source = [NSMutableString string];
        sixel_filter_colors_metal_float32_append_shader(
            (__bridge void *)source);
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
    if ([colors_srgb_pipeline maxTotalThreadsPerThreadgroup] <
            SRGB_REPAIR_BITS ||
            [colors_srgb_pipeline device] != device)
        return 0;
    return 1;
}

static int
colors_srgb_prepare_tables(id<MTLDevice> device)
{
    size_t i;
    union {
        uint32_t bits;
        float value;
    } x;
    float *table;
    double base, powered, relative, step, exponent;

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
    if ([colors_srgb_coefficients device] != device)
        return 0;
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

static int
colors_srgb_encode(id<MTLCommandBuffer> command, id<MTLBuffer> input,
    id<MTLBuffer> output, uint32_t count, size_t groups)
{
    id<MTLComputeCommandEncoder> compute;
    colors_srgb_params_t p;

    compute = [command computeCommandEncoder];
    if (compute == nil)
        return 0;
    p.count = count;
    p.first = SRGB_FIRST;
    p.entries = SRGB_ENTRIES;
    [compute setComputePipelineState:colors_srgb_pipeline];
    [compute setBuffer:input offset:0 atIndex:0];
    [compute setBuffer:output offset:0 atIndex:1];
    [compute setBuffer:colors_srgb_coefficients offset:0 atIndex:2];
    [compute setBuffer:colors_srgb_repairs offset:0 atIndex:3];
    [compute setBytes:&p length:sizeof(p) atIndex:4];
    [compute setBuffer:colors_srgb_exact offset:0 atIndex:5];
    /* The repair bitmap has one word per workgroup. */
    [compute dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(SRGB_REPAIR_BITS, 1, 1)];
    [compute endEncoding];
    return 1;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_float32_transfer(void *device,
    sixel_metal_srgb_transfer_t *transfer)
{
    SIXELSTATUS status;

    if (device == NULL || transfer == NULL ||
            pthread_mutex_trylock(&colors_srgb_lock) != 0)
        return SIXEL_FALSE;
    status = SIXEL_FALSE;
    if (colors_srgb_prepare_tables((__bridge id<MTLDevice>)device) &&
            [colors_srgb_exact length] == sizeof(transfer->exact)) {
        transfer->coefficients = (__bridge void *)colors_srgb_coefficients;
        transfer->first = SRGB_FIRST;
        transfer->entries = SRGB_ENTRIES;
        memcpy(transfer->exact, [colors_srgb_exact contents],
               sizeof(transfer->exact));
        status = SIXEL_OK;
    }
    pthread_mutex_unlock(&colors_srgb_lock);
    return status;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_float32_repair(sixel_metal_srgb_transfer_t *transfer,
    uint32_t const *keys, size_t count, unsigned int *repaired)
{
    uint32_t pending[SRGB_REPAIR_CACHE_SIZE] = {0};
    colors_srgb_repair_entry_t *exact;
    size_t i, slot;
    uint32_t key;

    *repaired = 0U;
    for (i = 0U; i < count; ++i) {
        key = keys[i];
        if (key == 0U)
            continue;
        if ((key & 0x7f800000U) == 0x7f800000U)
            return SIXEL_FALSE;
        slot = colors_srgb_exact_slot(key);
        if (pending[slot] != 0U && pending[slot] != key)
            return SIXEL_FALSE;
        pending[slot] = key;
        ++*repaired;
    }
    if (*repaired == 0U || pthread_mutex_trylock(&colors_srgb_lock) != 0)
        return SIXEL_FALSE;
    exact = [colors_srgb_exact contents];
    for (i = 0U; i < count; ++i) {
        key = keys[i];
        if (key == 0U)
            continue;
        slot = colors_srgb_exact_slot(key);
        if (exact[slot].key != key)
            colors_srgb_fill_exact(exact + slot, key);
        /* Keep entries used by the first attempt even if another command
         * has since replaced them in the process-wide cache. */
        memcpy(transfer->exact + 2U * slot, exact + slot, sizeof(*exact));
    }
    pthread_mutex_unlock(&colors_srgb_lock);
    return SIXEL_OK;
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

    if (count == 0u || count > UINT32_MAX - SRGB_REPAIR_BITS ||
            source == NULL || destination == NULL ||
            linear == NULL || gamma == NULL ||
            pthread_mutex_trylock(&colors_srgb_lock) != 0)
        return SIXEL_FALSE;
    input = (__bridge id<MTLBuffer>)source;
    output = (__bridge id<MTLBuffer>)destination;
    groups = (count - 1u) / SRGB_REPAIR_BITS + 1u;
    bytes = groups * sizeof(*repairs);
    status = SIXEL_FALSE;
    trace = sixel_trace_topic_is_enabled("workspace");
    start = trace ? sixel_timer_monotonic() : 0.0;
    @autoreleasepool {
        device = [input device];
        if ([output device] != device ||
                [input length] < count * sizeof(float) ||
                [output length] < count * sizeof(float) ||
                !colors_srgb_prepare(device) ||
                !colors_srgb_prepare_tables(device))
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
                                groups))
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
                index = i * SRGB_REPAIR_BITS +
                    (unsigned)sixel_bit_scan_forward64(mask);
                memcpy(&key, linear + index, sizeof(key));
                if ((key & 0x7f800000u) == 0x7f800000u)
                    goto end;
                slot = colors_srgb_exact_slot(key);
                if (exact[slot].key != key) {
                    colors_srgb_fill_exact(exact + slot, key);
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

enum { OKLAB_REPAIR_LIMIT = 4096 };

typedef struct colors_oklab_tables {
    float primary[3][256][3][2];
    float neutral[256][3];
    float lms_to_oklab[9][2];
} colors_oklab_tables_t;

static pthread_mutex_t colors_workspace_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLCommandQueue> colors_workspace_queue;
static id<MTLComputePipelineState> colors_oklab_pipeline, colors_named_pipeline;
static id<MTLBuffer> colors_named_linear;
static id<MTLBuffer> colors_oklab_tables;
static id<MTLBuffer> colors_workspace_input;
static id<MTLBuffer> colors_oklab_repairs;

static void
colors_oklab_exact(unsigned char const *rgb, float *result)
{
    double gamma[3], lab[3];
    unsigned int c;

    for (c = 0; c < 3; ++c)
        gamma[c] = (float)rgb[c] / 255.0f;
    (void)sixel_color_convert(lab, gamma, SIXEL_COLORSPACE_SRGB,
                              SIXEL_COLORSPACE_OKLAB);
    for (c = 0; c < 3; ++c)
        result[c] = (float)lab[c];
}

static void
colors_oklab_fill_tables(colors_oklab_tables_t *table)
{
    static double const rgb_to_lms[3][3] = {
        { 0.4122214708, 0.5363325363, 0.0514459929 },
        { 0.2119034982, 0.6806995451, 0.1073969566 },
        { 0.0883024619, 0.2817188376, 0.6299787005 }
    };
    static double const lms_to_lab[9] = {
        0.2104542553, 0.7936177850, -0.0040720468,
        1.9779984951, -2.4285922050, 0.4505937099,
        0.0259040371, 0.7827717662, -0.8086757660
    };
    unsigned char neutral[3];
    double linear, product;
    float *pair;
    unsigned int v, rgb, lms;

    /* RGB888 enters the CPU path through float(byte)/255. Keep that
     * normalization and precompute each primary's LMS contribution. */
    for (v = 0; v < 256; ++v) {
        linear = sixel_color_decode_srgb((float)v / 255.0f);
        for (rgb = 0; rgb < 3; ++rgb) {
            for (lms = 0; lms < 3; ++lms) {
                product = rgb_to_lms[lms][rgb] * linear;
                pair = table->primary[rgb][v][lms];
                pair[0] = (float)product;
                pair[1] = (float)(product - pair[0]);
            }
        }
        neutral[0] = neutral[1] = neutral[2] = (unsigned char)v;
        colors_oklab_exact(neutral, table->neutral[v]);
    }
    for (v = 0; v < 9; ++v) {
        pair = table->lms_to_oklab[v];
        pair[0] = (float)lms_to_lab[v];
        pair[1] = (float)(lms_to_lab[v] - pair[0]);
    }
}

static int
colors_workspace_prepare(id<MTLDevice> device, int space)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;

    id<MTLComputePipelineState> *pipeline;
    float linear[256];
    unsigned int i;
    int oklab;

    oklab = space == SIXEL_COLORSPACE_OKLAB;
    pipeline = oklab ? &colors_oklab_pipeline : &colors_named_pipeline;
    if (*pipeline == nil) {
        source = [NSMutableString stringWithString:oklab
            ? @"#define LIBSIXEL_OKLAB_INPUT_ONLY 1\n"
            : @"#define LIBSIXEL_NAMED_WORKSPACE_ONLY 1\n"
               "#define LIBSIXEL_NAMED_WORKSPACE_INPUT 1\n"];
        sixel_filter_colors_metal_float32_append_shader(
            (__bridge void *)source);
        options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [options setFastMathEnabled:NO];
#pragma clang diagnostic pop
        library = [device newLibraryWithSource:source options:options
            error:NULL];
        [options release];
        function = [library newFunctionWithName:oklab
            ? @"colors_oklab_float32" : @"colors_named_float32"];
        if (function != nil)
            *pipeline =
                [device newComputePipelineStateWithFunction:function
                    error:NULL];
        [function release];
        [library release];
    }
    if (*pipeline == nil || [*pipeline device] != device) return 0;
    if (colors_workspace_queue == nil)
        colors_workspace_queue = [device newCommandQueue];
    if (colors_workspace_queue == nil) return 0;
    if (!oklab) {
        if (colors_named_linear == nil) {
            for (i = 0; i < 256; ++i)
                linear[i] = (float)sixel_color_decode_srgb((float)i / 255.0f);
            colors_named_linear = [device newBufferWithBytes:linear
                length:sizeof(linear) options:MTLResourceStorageModeShared];
        }
        return colors_named_linear != nil;
    }
    if (colors_oklab_tables == nil) {
        colors_oklab_tables = [device newBufferWithLength:
            sizeof(colors_oklab_tables_t) options:MTLResourceStorageModeShared];
        if (colors_oklab_tables == nil) return 0;
        colors_oklab_fill_tables([colors_oklab_tables contents]);
    }
    if (colors_oklab_repairs == nil)
        colors_oklab_repairs = [device newBufferWithLength:
            (1u + OKLAB_REPAIR_LIMIT) * sizeof(uint32_t)
            options:MTLResourceStorageModeShared];
    return colors_oklab_repairs != nil;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_workspace(void *source, unsigned char const *rgb,
    size_t count, void *destination, float *working, int space)
{
    id<MTLBuffer> input, output;
    id<MTLDevice> device;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    uint32_t *repairs;
    uint32_t params[2], i, at;
    size_t bytes, lanes;
    SIXELSTATUS status;
    double start, submitted, complete;
    int trace, native, oklab;

    if (count == 0 || count > UINT32_MAX || count > SIZE_MAX / 12u ||
            rgb == NULL || destination == NULL || working == NULL ||
            pthread_mutex_lock(&colors_workspace_lock) != 0)
        return SIXEL_FALSE;
    output = (__bridge id<MTLBuffer>)destination;
    device = [output device];
    input = (__bridge id<MTLBuffer>)source;
    bytes = count * 3u;
    status = SIXEL_FALSE;
    oklab = space == SIXEL_COLORSPACE_OKLAB;
    trace = sixel_trace_topic_is_enabled("workspace");
    start = trace ? sixel_timer_monotonic() : 0.0;
    @autoreleasepool {
        if ([output length] < bytes * sizeof(float) ||
                !colors_workspace_prepare(device, space)) goto end;
        native = [input device] == device && [input length] >= bytes;
        if (!native) {
            if ([colors_workspace_input length] < bytes) {
                [colors_workspace_input release];
                colors_workspace_input = [device newBufferWithLength:bytes
                    options:MTLResourceStorageModeShared];
            }
            input = colors_workspace_input;
            if (input == nil) goto end;
            memcpy([input contents], rgb, bytes);
        }
        repairs = oklab ? [colors_oklab_repairs contents] : NULL;
        if (oklab) repairs[0] = 0;
        command = [colors_workspace_queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil) goto end;
        params[0] = (uint32_t)count;
        params[1] = oklab ? OKLAB_REPAIR_LIMIT : (uint32_t)space;
        [compute setComputePipelineState:oklab ? colors_oklab_pipeline
                                               : colors_named_pipeline];
        [compute setBuffer:input offset:0 atIndex:0];
        [compute setBuffer:output offset:0 atIndex:1];
        [compute setBuffer:oklab ? colors_oklab_tables : colors_named_linear
            offset:0 atIndex:2];
        if (oklab) [compute setBuffer:colors_oklab_repairs offset:0 atIndex:3];
        [compute setBytes:params length:sizeof(params) atIndex:4];
        lanes = (oklab ? colors_oklab_pipeline :
            colors_named_pipeline).threadExecutionWidth;
        [compute dispatchThreadgroups:MTLSizeMake((count - 1) / lanes + 1,
            1, 1) threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
        [compute endEncoding];
        submitted = trace ? sixel_timer_monotonic() : 0.0;
        [command commit];
        [command waitUntilCompleted];
        complete = trace ? sixel_timer_monotonic() : 0.0;
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted) goto end;
        if (oklab && repairs[0] > OKLAB_REPAIR_LIMIT) goto end;
        for (i = 1; oklab && i <= repairs[0]; ++i) {
            at = repairs[i];
            colors_oklab_exact(rgb + 3u * (size_t)at,
                working + 3u * (size_t)at);
        }
        sixel_trace_topic_message("gpu_contract",
            "LSXGPU2|consumer=colors|backend=metal|source=rgb888"
            "|target=%s-float32|repairs=%u|native=%d",
            sixel_color_geometry(space)->name, oklab ? repairs[0] : 0,
            native);
        if (trace)
            sixel_trace_topic_message("workspace",
                "metal-%s pixels=%u repaired=%u setup_ms=%.3f "
                "wait_ms=%.3f gpu_ms=%.3f repair_ms=%.3f",
                sixel_color_geometry(space)->name, params[0],
                oklab ? repairs[0] : 0, 1000.0 * (submitted - start),
                1000.0 * (complete - submitted),
                1000.0 * ([command GPUEndTime] - [command GPUStartTime]),
                1000.0 * (sixel_timer_monotonic() - complete));
        status = SIXEL_OK;
    }
end:
    pthread_mutex_unlock(&colors_workspace_lock);
    return status;
}
#endif
