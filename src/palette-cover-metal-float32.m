/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>

#include <pthread.h>
#include "compat_stub.h"
#include "palette-common-cover.h"
#include "palette-cover-metal-float32.h"

static char const *const cover_float32_source[] = {
#include <generated-metal/palette-cover-metal-float32-shader.inc.h>
};

int
sixel_palette_cover_metal_float32_prepare(id<MTLDevice> device,
    sixel_cover_metal_float32_t *cover, int soft, int gather)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static id<MTLLibrary> library;
    static id<MTLComputePipelineState> pipelines[3];
    static NSString *const names[] = {
        @"resident_cover_float32", @"resident_cover_cells_float32",
        @"resident_cover_hist_float32"
    };
    id<MTLFunction> function;
    NSMutableString *source;
    MTLCompileOptions *options;
    size_t i, passes;

    pthread_mutex_lock(&lock);
    if (library == nil) {
        source = [NSMutableString stringWithString:
            @"#include <metal_stdlib>\nusing namespace metal;\n"];
        for (i = 0; i < sizeof(cover_float32_source) /
                         sizeof(cover_float32_source[0]); ++i)
            [source appendString:@(cover_float32_source[i])];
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
    }
    passes = soft ? (gather ? 3u : 2u) : 1u;
    if (library.device != device || library == nil)
        goto failed;
    for (i = 0; i < passes; ++i) {
        if (pipelines[i] != nil)
            continue;
        function = [library newFunctionWithName:names[i]];
        if (function != nil)
            pipelines[i] = [device newComputePipelineStateWithFunction:function
                                                                 error:NULL];
        [function release];
        if (pipelines[i] == nil)
            goto failed;
    }
    if (pipelines[0].maxTotalThreadsPerThreadgroup < 256u)
        goto failed;
    cover->repair = pipelines[0];
    cover->score = soft ? pipelines[1] : nil;
    cover->gather = soft && gather ? pipelines[2] : nil;
    pthread_mutex_unlock(&lock);
    return 1;

failed:
    pthread_mutex_unlock(&lock);
    return 0;
}

void
sixel_palette_cover_metal_float32_record(id<MTLComputeCommandEncoder> encoder,
    sixel_cover_metal_float32_t const *cover, id<MTLBuffer> palette,
    id<MTLBuffer> count, NSUInteger count_offset, id<MTLBuffer> failure,
    NSUInteger failure_offset, unsigned int capacity, unsigned int anchors,
    int grow, id<MTLBuffer> dispatch, unsigned int small_groups,
    unsigned int large_groups)
{
    uint32_t limits[6] = {
        capacity, anchors, (unsigned int)grow, small_groups, large_groups,
        cover->score != nil
    };
    float values[SIXEL_PALETTE_COVER_ANCHOR_MAX][3];
    unsigned char const *anchor;
    uint32_t params[2];
    unsigned int i, c;

    if (cover->gather != nil) {
        [encoder setComputePipelineState:cover->gather];
        [encoder setBuffer:cover->source offset:0 atIndex:0];
        [encoder setBuffer:cover->decode offset:0 atIndex:1];
        [encoder setBuffer:cover->histogram offset:0 atIndex:2];
        [encoder setBuffer:failure offset:failure_offset atIndex:3];
        [encoder setBytes:&cover->grid length:sizeof(cover->grid) atIndex:4];
        [encoder dispatchThreads:MTLSizeMake(cover->grid.samples, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }
    if (cover->score != nil) {
        params[0] = cover->grid.samples / SIXEL_PALETTE_COVER_CANDIDATE_SHARE;
        if (params[0] < SIXEL_PALETTE_COVER_CANDIDATE_MIN)
            params[0] = SIXEL_PALETTE_COVER_CANDIDATE_MIN;
        params[1] = cover->gather != nil ? 4u : cover->histogram_binbits;
        [encoder setComputePipelineState:cover->score];
        [encoder setBuffer:palette offset:0 atIndex:0];
        [encoder setBuffer:count offset:count_offset atIndex:1];
        [encoder setBuffer:failure offset:failure_offset atIndex:2];
        [encoder setBuffer:cover->histogram offset:0 atIndex:3];
        [encoder setBytes:params length:sizeof(params) atIndex:4];
        [encoder setBuffer:cover->cells offset:0 atIndex:5];
        [encoder dispatchThreads:MTLSizeMake(SIXEL_METAL_FLOAT32_COVER_CELLS,
                                             1, 1)
            threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }
    for (i = 0; i < anchors; ++i) {
        anchor = sixel_palette_cover_fixed_anchor(i);
        for (c = 0; c < 3u; ++c)
            values[i][c] = anchor[c] / 255.0;
    }
    [encoder setComputePipelineState:cover->repair];
    [encoder setBuffer:palette offset:0 atIndex:0];
    [encoder setBuffer:count offset:count_offset atIndex:1];
    [encoder setBuffer:failure offset:failure_offset atIndex:2];
    [encoder setBytes:values length:anchors * sizeof(*values) atIndex:3];
    [encoder setBytes:limits length:sizeof(limits) atIndex:4];
    [encoder setBuffer:dispatch != nil ? dispatch : count
        offset:dispatch != nil ? 6u * sizeof(uint32_t) : count_offset
        atIndex:5];
    [encoder setBuffer:cover->score != nil ? cover->cells : palette
        offset:0 atIndex:6];
    [encoder dispatchThreadgroups:MTLSizeMake(1, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
}

#endif
