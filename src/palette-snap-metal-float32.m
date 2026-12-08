/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>

#include <math.h>
#include <pthread.h>
#include "compat_stub.h"
#include "palette-common-snap.h"
#include "palette-snap-metal-float32.h"

static char const *const snap_float32_source[] = {
#include <generated-metal/palette-snap-metal-float32-shader.inc.h>
};

id<MTLComputePipelineState>
sixel_palette_snap_metal_float32_prepare(id<MTLDevice> device)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static id<MTLComputePipelineState> pipeline;
    id<MTLComputePipelineState> result;
    id<MTLLibrary> library;
    MTLCompileOptions *options;
    id<MTLFunction> function;
    NSMutableString *source;
    size_t i;

    /* Frames with this policy disabled do not compile its shader. */
    pthread_mutex_lock(&lock);
    if (pipeline == nil) {
        source = [NSMutableString stringWithString:
            @"#include <metal_stdlib>\nusing namespace metal;\n"];
        for (i = 0; i < sizeof(snap_float32_source) /
                         sizeof(snap_float32_source[0]); ++i)
            [source appendString:@(snap_float32_source[i])];
        options = [[MTLCompileOptions alloc] init];
#if __has_include(<Metal/MTLResidencySet.h>)
        if (@available(macOS 15.0, *)) {
            options.mathMode = MTLMathModeSafe;
        } else
#endif
        {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            options.fastMathEnabled = NO;
#pragma clang diagnostic pop
        }
        library = [device newLibraryWithSource:source options:options
                                         error:NULL];
        [options release];
        function = [library newFunctionWithName:@"resident_snap_float32"];
        if (function != nil)
            pipeline = [device newComputePipelineStateWithFunction:function
                                                            error:NULL];
        [function release];
        [library release];
    }
    result = pipeline.device == device ? pipeline : nil;
    pthread_mutex_unlock(&lock);
    return result;
}

void
sixel_palette_snap_metal_float32_record(id<MTLComputeCommandEncoder> encoder,
    id<MTLComputePipelineState> pipeline, id<MTLBuffer> palette,
    id<MTLBuffer> count, NSUInteger count_offset, id<MTLBuffer> failure,
    NSUInteger failure_offset, unsigned int limit, int snap_policy,
    double rate)
{
    struct { float first, value, tail; } tones[256];
    uint32_t limits[2];
    unsigned int i, previous, n;
    double boundary, value, keep;
    float weights[2];
    float first;
    int reversible;

    reversible = snap_policy == SIXEL_PALETTE_SNAP_POLICY_REVERSIBLE;
    tones[0].first = -INFINITY;
    tones[0].value = 0.0f;
    tones[0].tail = 0.0f;
    n = 1U;
    previous = sixel_safe_tones[0];
    /* The CPU evaluates boundaries in binary64. Encode the first FP32
     * query that selects each tone, including nearest's lower-tone tie. */
    for (i = 1; i < 256U; ++i) {
        if (sixel_safe_tones[i] == previous)
            continue;
        boundary = reversible ? (i - 0.5) / 255.0 :
            (previous + sixel_safe_tones[i]) / 510.0;
        first = (float)boundary;
        if ((double)first < boundary ||
            (!reversible && (double)first == boundary))
            first = nextafterf(first, INFINITY);
        previous = sixel_safe_tones[i];
        tones[n].first = first;
        value = rate * (previous / 255.0);
        tones[n].value = (float)value;
        tones[n].tail = (float)(value - tones[n].value);
        ++n;
    }

    keep = 1.0 - rate;
    weights[0] = (float)keep;
    weights[1] = (float)(keep - weights[0]);
    limits[0] = limit;
    limits[1] = n;
    [encoder setComputePipelineState:pipeline];
    [encoder setBuffer:palette offset:0 atIndex:0];
    [encoder setBuffer:count offset:count_offset atIndex:1];
    [encoder setBuffer:failure offset:failure_offset atIndex:2];
    [encoder setBytes:tones length:n * sizeof(*tones) atIndex:3];
    [encoder setBytes:limits length:sizeof(limits) atIndex:4];
    [encoder setBytes:weights length:sizeof(weights) atIndex:5];
    [encoder dispatchThreads:MTLSizeMake(limit, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(pipeline.threadExecutionWidth, 1, 1)];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
}

#endif
