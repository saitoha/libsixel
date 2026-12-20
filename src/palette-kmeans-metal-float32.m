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

#include "bluenoise_64x64.h"
#include "colorspace.h"
#include "compat_stub.h"
#include "dither-common-pipeline.h"
#include "encoder-body-metal-8bit.h"
#include "filter-colors-metal-float32.h"
#include "gpu-palette.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "palette-apply-metal-float32.h"
#include "palette-cover-metal-float32.h"
#include "palette-snap-metal-float32.h"
#include "palette-common-merge.h"
#include "palette-kmeans-metal-float32.h"
#include "pixelformat.h"

static char const *const kf_source[] = {
#include "generated-metal/palette-kmeans-metal-float32-shader.inc.h"
};

static char const *const kf_ward_source[] = {
#include <generated-metal/palette-ward-metal-float32-shader.inc.h>
#include <generated-metal/palette-ward-metal-float32-resident-shader.inc.h>
};

enum {
    KF_WARD_REFRESH, KF_WARD_SEED, KF_WARD_ROWS, KF_WARD_MERGE,
    KF_WARD_REPLAY, KF_WARD_STAGES
};

enum {
    KF_HIST, KF_COUNT, KF_PREFIX, KF_COMPACT, KF_SPARSE_INIT, KF_SPARSE_TILES,
    KF_SPARSE_COUNT, KF_SPARSE_COMPACT, KF_MOMENTS, KF_AXIS, KF_TILES,
    KF_MERGE, KF_SEED, KF_ASSIGN, KF_PARTIAL, KF_REDUCE, KF_UPDATE,
    KF_RESCORE, KF_SCORE_TILES, KF_SCORE, KF_SAVE, KF_RESTORE, KF_STAGES
};
enum {
    KF_POINTS, KF_WEIGHTS, KF_COLORS, KF_MEMBERS, KF_DIST, KF_PARTS, KF_SUMS,
    KF_STATE, KF_MAXIMA, KF_PARAMS, KF_INPUT, KF_BINS, KF_OFFSETS,
    KF_INDIRECT, KF_MOMENT, KF_VECTOR, KF_KEY_B, KF_KEY_A, KF_MASK,
    KF_TABLE, KF_EXACT, KF_INDEX, KF_GEOMETRY, KF_DECODE, KF_RUN,
    KF_REPAIR, KF_SHIFTS, KF_RECHECKS, KF_BEST, KF_BEST_COLORS, KF_SAMPLES,
    KF_BUFFER_COUNT
};
enum { KF_MAX_POINTS = 32768, KF_MAX_COLORS = 256, KF_PART_GROUPS = 64 };
enum { KF_BIN_BLOCKS = 256, KF_BIN_BYTES = 7 * sizeof(uint32_t) };
enum { KF_REPAIR_SLOTS = 64, KF_SRGB_MISS = 2, KF_RECHECK_LIMIT = 4096 };

typedef struct kf_geometry {
    uint32_t width, stride, columns, pixels, samples, colors, minimum;
    float threshold;
    uint32_t byte_input, linear, first, entries;
    uint32_t build_groups, small_build_groups, oversplit, binbits;
    uint32_t cover_histogram;
} kf_geometry_t;

typedef struct kf_best {
    float first, score;
    uint32_t completed, index, iterations, repairs, save;
} kf_best_t;

typedef struct kf_ward_scratch {
    id<MTLBuffer> state, means, moments, rows, pairs;
    unsigned int lane_count, iterations;
} kf_ward_scratch_t;

static pthread_mutex_t kf_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> kf_device;
static id<MTLCommandQueue> kf_queue;
static id<MTLComputePipelineState> kf_stages[KF_STAGES];
static id<MTLComputePipelineState> kf_ward_stages[KF_WARD_STAGES];
static id<MTLComputePipelineState> kf_apply[SIXEL_FP32_APPLY_GRID_PASSES];
/* Keep one compiled consumer per lookup; mutable tables belong to a slot. */
typedef struct kf_point_program {
    id<MTLComputePipelineState> passes[SIXEL_FP32_APPLY_GRID_PASSES];
} kf_point_program_t;

static kf_point_program_t kf_point_programs[4];

/* Pipelines are immutable after initialization. A playback record owns all
 * writable state until the command completes and its result is collected. */
struct sixel_metal_float32_kmeans_slot {
    id<MTLBuffer> buffers[KF_BUFFER_COUNT];
    id<MTLBuffer> upload, input, table, workspace;
    kf_point_program_t *point;
    unsigned int builder_lanes, diffuse, phase_x, phase_y, channel_rgb;
    float strength;
    char const *lookup, *dither;
    id<MTLCommandBuffer> command;
    sixel_metal_srgb_transfer_t transfer;
    kf_geometry_t geometry;
    kf_ward_scratch_t ward;
    size_t uploaded;
    unsigned int iterations, retries, cover_anchors, cover_capacity;
    unsigned int restarts;
    uint32_t seed;
    int dynamic_strength, cover_grow;
    double snap_rate;
    uint64_t submitted;
    id<MTLComputePipelineState> snap;
    sixel_cover_metal_float32_t cover;
    int trace, body_gri_limit, body_ready, snap_policy;
    sixel_body_gpu_t *body;
};

static pthread_mutex_t kf_sync_lock = PTHREAD_MUTEX_INITIALIZER;
static sixel_metal_float32_kmeans_slot_t kf_sync_slot;

static int
kf_prepare(id<MTLDevice> device)
{
    static char const *const names[KF_STAGES] = {
        "kf_histogram", "kf_count", "kf_prefix", "kf_compact",
        "kf_sparse_init", "kf_sparse_tiles", "kf_sparse_count",
        "kf_sparse_compact", "kf_moments", "kf_axis", "kf_tiles",
        "kf_merge_keys", "kf_seed", "km_assign", "km_partial", "km_reduce",
        "km_update", "kf_rescore", "kf_score_tiles", "kf_score", "kf_save",
        "kf_restore"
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
    sixel_kmeans_metal_append_sparse_shader((__bridge void *)source);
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

/* Build the Ward pipelines only for requests that oversplit. Metal's
 * row search and merge ordering operate on float4 means at both precisions. */
static int
kf_prepare_ward(void)
{
    static NSString *const names[KF_WARD_STAGES] = {
        @"ward_float32_refresh", @"ward_float32_seed", @"ward_rows",
        @"ward_merge", @"ward_float32_replay"
    };
    NSMutableString *source;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    MTLCompileOptions *options;
    NSError *error;
    unsigned int i;

    if (kf_ward_stages[KF_WARD_REPLAY] != nil)
        return 1;
    source = [NSMutableString string];
    sixel_kmeans_metal_append_lloyd_shader((__bridge void *)source);
    for (i = 0; i < sizeof(kf_ward_source) / sizeof(*kf_ward_source); ++i)
        [source appendString:@(kf_ward_source[i])];
    options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [kf_device newLibraryWithSource:source options:options
                                         error:&error];
    [options release];
    if (library != nil) {
        for (i = 0; i < KF_WARD_STAGES; ++i) {
            function = [library newFunctionWithName:names[i]];
            if (function == nil)
                break;
            kf_ward_stages[i] = [kf_device
                newComputePipelineStateWithFunction:function error:&error];
            [function release];
            if (kf_ward_stages[i] == nil)
                break;
        }
        [library release];
        if (i == KF_WARD_STAGES)
            return 1;
    }
    sixel_trace_topic_message("palette_resident", "Metal FP32 Ward: %s",
        error != nil ? [[error localizedDescription] UTF8String] :
            "pipeline unavailable");
    for (i = 0; i < KF_WARD_STAGES; ++i) {
        [kf_ward_stages[i] release];
        kf_ward_stages[i] = nil;
    }
    return 0;
}

static int
kf_reserve(id<MTLBuffer> *slot, size_t bytes, MTLResourceOptions storage)
{
    id<MTLBuffer> buffer;

    if ([*slot length] >= bytes)
        return 1;
    buffer = [kf_device newBufferWithLength:bytes options:storage];
    if (buffer == nil)
        return 0;
    [*slot release];
    *slot = buffer;
    return 1;
}

static int
kf_prepare_ward_slot(kf_ward_scratch_t *ward, unsigned int colors)
{
    id<MTLComputePipelineState> merge;

    merge = kf_ward_stages[KF_WARD_MERGE];
    ward->lane_count = sixel_ward_metal_merge_lanes(colors,
        (unsigned int)merge.threadExecutionWidth,
        (unsigned int)merge.maxTotalThreadsPerThreadgroup);
    return ward->lane_count != 0 &&
        kf_reserve(&ward->state, 5u * sizeof(uint32_t),
                   MTLResourceStorageModeShared) &&
        kf_reserve(&ward->means, 16u * colors, MTLResourceStorageModePrivate) &&
        kf_reserve(&ward->moments, 16u * colors,
                   MTLResourceStorageModePrivate) &&
        kf_reserve(&ward->rows, 8u * colors, MTLResourceStorageModePrivate) &&
        kf_reserve(&ward->pairs, sizeof(sixel_ward_pair_t) * colors,
                   MTLResourceStorageModePrivate);
}

static kf_point_program_t *
kf_prepare_point(int lookup, sixel_gpu_lookup_rgbf32_program_view_t const *p)
{
    kf_point_program_t *point;
    NSMutableString *source;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    MTLCompileOptions *options;
    NSError *error;
    size_t i;
    unsigned int index;

    if (p == NULL || p->build_entry == NULL || p->tile_edge ||
            p->build_passes != NULL || p->configuration != NULL)
        return NULL;
    switch (lookup) {
    case SIXEL_LUT_POLICY_5BIT: index = 0; break;
    case SIXEL_LUT_POLICY_6BIT: index = 1; break;
    case SIXEL_LUT_POLICY_GRIDLUT: index = 2; break;
    case SIXEL_LUT_POLICY_DELAUNAY: index = 3; break;
    default: return NULL;
    }
    point = &kf_point_programs[index];
    if (point->passes[1] != nil)
        return point;
    source = [NSMutableString stringWithString:
        @"#define KF_LOOKUP_PROGRAM 1\n"
         "#define LIBSIXEL_SRGB_TRANSFER_ONLY 1\n"];
    sixel_filter_colors_metal_float32_append_shader((__bridge void *)source);
    for (i = 0; i < p->chunk_count; ++i)
        [source appendString:@(p->chunks[i])];
    sixel_palette_apply_metal_float32_append_grid(source);
    options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [kf_device newLibraryWithSource:source options:options
                                        error:&error];
    [options release];
    if (library == nil) {
        sixel_trace_topic_message("palette_resident", "Metal K-means %s: %s",
            p->logical_name, [[error localizedDescription] UTF8String]);
        return NULL;
    }
    function = [library newFunctionWithName:@(p->build_entry)];
    if (function != nil) {
        point->passes[0] = [kf_device
            newComputePipelineStateWithFunction:function error:&error];
        [function release];
    }
    function = [library newFunctionWithName:@"kf_apply"];
    if (function != nil && point->passes[0] != nil) {
        point->passes[1] = [kf_device
            newComputePipelineStateWithFunction:function error:&error];
    }
    [function release];
    [library release];
    if (point->passes[1] == nil) {
        [point->passes[0] release];
        point->passes[0] = nil;
        return NULL;
    }
    return point;
}

static void
kf_prepare_shifts(float *shifts, unsigned int diffuse, float strength,
                  int dynamic)
{
    unsigned int phase, channel, next;
    int method;
    float noise, tap0, tap1;

    if (dynamic) {
        method = diffuse == 1u ? SIXEL_DIFFUSE_A_DITHER :
                 diffuse == 2u ? SIXEL_DIFFUSE_X_DITHER :
                                 SIXEL_DIFFUSE_BLUENOISE_DITHER;
        for (phase = 0u; phase <= KF_MAX_COLORS; ++phase)
            shifts[SIXEL_BN_W * SIXEL_BN_H + phase] =
                sixel_dither_positional_auto_strength(method, (int)phase);
    }
    if (diffuse == 1u) {
        for (phase = 0; phase < 256u; ++phase) {
            for (channel = 0; channel < 3u; ++channel) {
                noise = (float)((phase + 37u * channel) & 255u) /
                    128.0f - 1.0f;
                shifts[phase * 3u + channel] = dynamic ? noise :
                    (noise * strength) * (32.0f / 255.0f);
            }
        }
    } else if (diffuse == 3u) {
        for (phase = 0; phase < SIXEL_BN_W * SIXEL_BN_H; ++phase) {
            next = ((phase / SIXEL_BN_W + 29u) % SIXEL_BN_H) * SIXEL_BN_W +
                   (phase % SIXEL_BN_W + 13u) % SIXEL_BN_W;
            tap0 = (float)sixel_bn64[phase] / 127.5f - 1.0f;
            tap1 = (float)sixel_bn64[next] / 127.5f - 1.0f;
            noise = (tap0 + 1.0f) * 0.5f + (tap1 + 1.0f) * 0.5f - 1.0f;
            shifts[phase] = dynamic ? noise :
                (noise * strength) * (32.0f / 255.0f);
        }
    }
}

static int
kf_prepare_slot(sixel_metal_float32_kmeans_slot_t *slot, unsigned int colors)
{
    static size_t const sizes[KF_BUFFER_COUNT] = {
        12 * KF_MAX_POINTS, 4 * KF_MAX_POINTS, 0,
        4 * KF_MAX_POINTS, 4 * KF_MAX_POINTS,
        0, 0, 20,
        4 * 17 * KF_PART_GROUPS, 24, 0, 0, KF_BIN_BLOCKS * sizeof(uint32_t),
        9 * 4, 48 * (KF_MAX_POINTS / 64), 16, 8 * KF_MAX_POINTS,
        8 * KF_MAX_POINTS, 0, 0, 0, 0, 0, 256 * sizeof(float),
        0, (KF_REPAIR_SLOTS + 1) * sizeof(uint32_t),
        (SIXEL_BN_W * SIXEL_BN_H + KF_MAX_COLORS + 1) * sizeof(float),
        (KF_RECHECK_LIMIT + 1) * sizeof(uint32_t)
    };
    MTLResourceOptions storage;
    unsigned int i, channel;

    for (i = 0; i < KF_BUFFER_COUNT; ++i) {
        if (sizes[i] == 0 || slot->buffers[i] != nil)
            continue;
        storage = i == KF_COLORS || i == KF_STATE || i == KF_PARAMS ||
            i == KF_DECODE || i == KF_REPAIR || i == KF_SHIFTS ||
            i == KF_RECHECKS ?
            MTLResourceStorageModeShared :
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
    return kf_reserve(&slot->buffers[KF_COLORS], colors * 12u,
                      MTLResourceStorageModeShared) &&
        kf_reserve(&slot->buffers[KF_PARTS], 16u * KF_PART_GROUPS * colors,
                   MTLResourceStorageModePrivate) &&
        kf_reserve(&slot->buffers[KF_SUMS], 16u * colors,
                   MTLResourceStorageModePrivate);
}

static void
kf_pass(id<MTLComputeCommandEncoder> encoder, unsigned int stage,
    size_t count, size_t lanes, unsigned int indirect, id<MTLBuffer> dispatch)
{
    [encoder setComputePipelineState:kf_stages[stage]];
    if (indirect) {
        [encoder dispatchThreadgroupsWithIndirectBuffer:dispatch
            indirectBufferOffset:(indirect - 1u) * 3u * sizeof(uint32_t)
            threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
    } else {
        [encoder dispatchThreadgroups:MTLSizeMake((count + lanes - 1) / lanes,
                                                 1, 1)
            threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
    }
    // Later passes consume device writes, including the indirect counts.
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
}

static void
kf_iterate(id<MTLComputeCommandEncoder> encoder, id<MTLBuffer> dispatch,
    unsigned int colors, unsigned int iterations)
{
    unsigned int i;

    for (i = 0; i < iterations; ++i) {
        kf_pass(encoder, KF_ASSIGN, 0, 128, 1, dispatch);
        kf_pass(encoder, KF_PARTIAL, 0, 32, 2, dispatch);
        kf_pass(encoder, KF_REDUCE, colors, 32, 0, dispatch);
        kf_pass(encoder, KF_UPDATE, 1, 1, 0, dispatch);
    }
}

/* Both the bin keys and PCA projections use the same ordered merge passes.
 * In the sparse histogram the sample count is known before compaction. */
static void
kf_merge_runs(id<MTLComputeCommandEncoder> encoder,
    sixel_metal_float32_kmeans_slot_t *slot, id<MTLBuffer> dispatch,
    int indirect)
{
    id<MTLBuffer> tmp;
    uint32_t n;

    for (n = 128; n < slot->geometry.samples; n *= 2) {
        [encoder setBytes:&n length:sizeof(n) atIndex:KF_RUN];
        kf_pass(encoder, KF_MERGE, slot->geometry.samples, 128, indirect,
                dispatch);
        tmp = slot->buffers[KF_KEY_B];
        slot->buffers[KF_KEY_B] = slot->buffers[KF_KEY_A];
        slot->buffers[KF_KEY_A] = tmp;
        [encoder setBuffer:slot->buffers[KF_KEY_A] offset:0 atIndex:KF_KEY_A];
        [encoder setBuffer:slot->buffers[KF_KEY_B] offset:0 atIndex:KF_KEY_B];
    }
}

static void
kf_record_restarts(id<MTLComputeCommandEncoder> encoder,
    sixel_metal_float32_kmeans_slot_t const *slot, id<MTLBuffer> dispatch)
{
    uint32_t run[2];
    unsigned int colors;

    colors = slot->geometry.oversplit ? slot->geometry.oversplit :
                                      slot->geometry.colors;
    for (run[0] = 0; run[0] < slot->restarts; ++run[0]) {
        run[1] = (uint32_t)((uint64_t)slot->seed +
                            (uint64_t)run[0] * 0x9e3779b9u);
        if (!run[1])
            run[1] = 1;
        [encoder setBytes:run length:sizeof(run) atIndex:KF_RUN];
        kf_pass(encoder, KF_SEED, 1, 1, 0, dispatch);
        kf_iterate(encoder, dispatch, colors, slot->iterations);
        if (slot->restarts > 1u) {
            kf_pass(encoder, KF_RESCORE, 1, 1, 0, dispatch);
            kf_pass(encoder, KF_ASSIGN, 0, 128, 1, dispatch);
            kf_pass(encoder, KF_SCORE_TILES,
                    (slot->geometry.samples + 63u) / 64u, 32, 0, dispatch);
            kf_pass(encoder, KF_SCORE, 1, 1, 0, dispatch);
            // The inactive merge buffer preserves winning memberships.
            kf_pass(encoder, KF_SAVE, 0, 128, 1, dispatch);
        }
    }
    if (slot->restarts > 1u)
        kf_pass(encoder, KF_RESTORE, 0, 128, 1, dispatch);
}

static void
kf_record_ward(id<MTLComputeCommandEncoder> encoder,
    sixel_metal_float32_kmeans_slot_t *slot, id<MTLBuffer> dispatch)
{
    kf_ward_scratch_t const *ward;
    kf_geometry_t const *g;
    uint32_t limits[4];
    NSUInteger row_width;

    ward = &slot->ward;
    g = &slot->geometry;
    limits[0] = g->colors;
    limits[1] = g->oversplit;
    limits[2] = g->build_groups;
    limits[3] = g->small_build_groups;
    [encoder setBytes:limits length:sizeof(limits) atIndex:10];
    [encoder setBuffer:ward->state offset:0 atIndex:11];
    [encoder setComputePipelineState:kf_ward_stages[KF_WARD_REFRESH]];
    [encoder dispatchThreadgroups:MTLSizeMake(1, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
    kf_pass(encoder, KF_ASSIGN, 0, 128, 1, dispatch);
    kf_pass(encoder, KF_PARTIAL, 0, 32, 2, dispatch);
    kf_pass(encoder, KF_REDUCE, g->oversplit, 32, 0, dispatch);

    [encoder setBuffer:ward->means offset:0 atIndex:12];
    [encoder setBuffer:ward->moments offset:0 atIndex:13];
    [encoder setComputePipelineState:kf_ward_stages[KF_WARD_SEED]];
    [encoder dispatchThreadgroups:MTLSizeMake((g->oversplit + 31u) / 32u, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(32, 1, 1)];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];

    row_width = kf_ward_stages[KF_WARD_ROWS].threadExecutionWidth;
    [encoder setBuffer:ward->means offset:0 atIndex:0];
    [encoder setBuffer:ward->rows offset:0 atIndex:1];
    [encoder setBuffer:ward->state offset:0 atIndex:2];
    [encoder setBuffer:ward->pairs offset:0 atIndex:3];
    [encoder setComputePipelineState:kf_ward_stages[KF_WARD_ROWS]];
    [encoder dispatchThreadgroups:MTLSizeMake(g->oversplit, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(row_width, 1, 1)];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
    [encoder setComputePipelineState:kf_ward_stages[KF_WARD_MERGE]];
    [encoder dispatchThreadgroups:MTLSizeMake(1, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(ward->lane_count, 1, 1)];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];

    [encoder setBuffer:slot->buffers[KF_COLORS] offset:0 atIndex:2];
    [encoder setBuffer:dispatch offset:0 atIndex:8];
    [encoder setBuffer:ward->pairs offset:0 atIndex:14];
    [encoder setComputePipelineState:kf_ward_stages[KF_WARD_REPLAY]];
    [encoder dispatchThreadgroups:MTLSizeMake(1, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];

    if (ward->iterations) {
        [encoder setBuffer:slot->buffers[KF_POINTS] offset:0 atIndex:0];
        [encoder setBuffer:slot->buffers[KF_WEIGHTS] offset:0 atIndex:1];
        [encoder setBuffer:slot->buffers[KF_MEMBERS] offset:0 atIndex:3];
        [encoder setBuffer:slot->buffers[KF_MAXIMA] offset:0 atIndex:8];
        kf_iterate(encoder, dispatch, g->colors, ward->iterations);
    }
}

static SIXELSTATUS
kf_record(sixel_metal_float32_kmeans_slot_t *slot)
{
    sixel_palette_apply_metal_float32_grid_t apply;
    sixel_body_metal_palette_t body_palette;
    kf_geometry_t g;
    id<MTLBuffer> dispatch;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> encoder;
    size_t bins;
    unsigned int i;

    g = slot->geometry;
    dispatch = slot->buffers[KF_INDIRECT];
    command = [kf_queue commandBuffer];
    blit = [command blitCommandEncoder];
    if (blit == nil)
        return SIXEL_FALSE;
    bins = g.binbits <= 6u ? 1u << (3u * g.binbits) : 4096u;
    if (g.binbits <= 6u || g.cover_histogram)
        [blit fillBuffer:slot->buffers[KF_BINS]
            range:NSMakeRange(0, bins * KF_BIN_BYTES) value:0];
    [blit fillBuffer:slot->buffers[KF_STATE]
        range:NSMakeRange(0, [slot->buffers[KF_STATE] length]) value:0];
    if (g.linear)
        [blit fillBuffer:slot->buffers[KF_REPAIR]
            range:NSMakeRange(0, [slot->buffers[KF_REPAIR] length]) value:0];
    [blit fillBuffer:slot->buffers[KF_RECHECKS]
        range:NSMakeRange(0, sizeof(uint32_t)) value:0];
    if (slot->restarts > 1u)
        [blit fillBuffer:slot->buffers[KF_BEST]
            range:NSMakeRange(0, sizeof(kf_best_t)) value:0];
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
    if (g.binbits <= 6u) {
        kf_pass(encoder, KF_HIST, g.samples, 128, 0, dispatch);
        kf_pass(encoder, KF_COUNT, KF_BIN_BLOCKS, 64, 0, dispatch);
    } else {
        kf_pass(encoder, KF_SPARSE_INIT, 1, 1, 0, dispatch);
        kf_pass(encoder, KF_SPARSE_TILES, g.samples, 128, 0, dispatch);
        kf_merge_runs(encoder, slot, dispatch, 0);
        kf_pass(encoder, KF_SPARSE_COUNT, KF_BIN_BLOCKS, 64, 0, dispatch);
    }
    kf_pass(encoder, KF_PREFIX, 1, 1, 0, dispatch);
    kf_pass(encoder, g.binbits <= 6u ? KF_COMPACT : KF_SPARSE_COMPACT,
            KF_BIN_BLOCKS, 64, 0, dispatch);
    kf_pass(encoder, KF_MOMENTS, (g.samples + 63) / 64, 32, 0, dispatch);
    kf_pass(encoder, KF_AXIS, 1, 1, 0, dispatch);
    kf_pass(encoder, KF_TILES, 0, 128, 1, dispatch);
    kf_merge_runs(encoder, slot, dispatch, 1);
    kf_record_restarts(encoder, slot, dispatch);
    if (g.oversplit)
        kf_record_ward(encoder, slot, dispatch);
    if (slot->snap_policy != 0)
        sixel_palette_snap_metal_float32_record(encoder, slot->snap,
            slot->buffers[KF_COLORS], slot->buffers[KF_PARAMS],
            sizeof(uint32_t), slot->buffers[KF_STATE], 2u * sizeof(uint32_t),
            g.colors, slot->snap_policy, slot->snap_rate);
    if (slot->cover_anchors != 0u)
        sixel_palette_cover_metal_float32_record(encoder, &slot->cover,
            slot->buffers[KF_COLORS], slot->buffers[KF_PARAMS],
            sizeof(uint32_t), slot->buffers[KF_STATE], 2u * sizeof(uint32_t),
            slot->cover_capacity, slot->cover_anchors, slot->cover_grow,
            dispatch, g.small_build_groups, g.build_groups);
    if (slot->point != NULL) {
        // Read the device-written center count and dispatch the matching
        // lookup layout before applying the palette on this command.
        [encoder setComputePipelineState:slot->point->passes[0]];
        [encoder setBuffer:slot->buffers[KF_COLORS] offset:0 atIndex:0];
        [encoder setBuffer:slot->buffers[KF_PARAMS] offset:0 atIndex:1];
        [encoder setBuffer:slot->workspace offset:0 atIndex:2];
        [encoder dispatchThreadgroupsWithIndirectBuffer:dispatch
            indirectBufferOffset:6u * sizeof(uint32_t)
            threadsPerThreadgroup:MTLSizeMake(slot->builder_lanes, 1, 1)];
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }
    apply = (sixel_palette_apply_metal_float32_grid_t){
        slot->input, slot->buffers[KF_COLORS], slot->buffers[KF_PARAMS],
        slot->buffers[KF_STATE], slot->workspace, slot->buffers[KF_INDEX],
        slot->buffers[KF_DECODE], slot->table, slot->buffers[KF_REPAIR],
        slot->buffers[KF_SHIFTS], slot->buffers[KF_RECHECKS],
        slot->transfer.exact,
        sizeof(uint32_t), 2u * sizeof(uint32_t),
        g.pixels, g.byte_input, g.linear, g.first, g.entries, g.width,
        slot->diffuse, slot->phase_x, slot->phase_y, slot->channel_rgb,
        KF_RECHECK_LIMIT, slot->dynamic_strength, slot->strength
    };
    sixel_palette_apply_metal_float32_record_grid(encoder,
        slot->point != NULL ? slot->point->passes : kf_apply, &apply,
        slot->point == NULL);
    [encoder endEncoding];
    slot->body_ready = 0;
    if (slot->body_gri_limit >= 0 &&
            (slot->body != NULL ||
             sixel_body_metal_resident_new(&slot->body) == SIXEL_OK)) {
        body_palette = (sixel_body_metal_palette_t){
            slot->buffers[KF_COLORS], slot->buffers[KF_PARAMS],
            slot->buffers[KF_STATE], sizeof(uint32_t), 2u * sizeof(uint32_t),
            slot->buffers[KF_RECHECKS], 1
        };
        slot->body_ready = sixel_body_metal_record(slot->body, command,
            slot->buffers[KF_INDEX], &body_palette, g.width,
            g.pixels / g.width, slot->cover_capacity,
            slot->body_gri_limit) == SIXEL_OK;
    }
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
    [slot->workspace release];
    [slot->cover.cells release];
    [slot->ward.state release];
    [slot->ward.means release];
    [slot->ward.moments release];
    [slot->ward.rows release];
    [slot->ward.pairs release];
    sixel_body_gpu_destroy(slot->body);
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
    size_t bytes, workspace, bins;
    unsigned int centers;
    int ready;
    SIXELSTATUS status;

    if (slot->command != nil)
        return SIXEL_LOGIC_ERROR;
    grid = request->grid;
    if (pixels == NULL || !grid->count || grid->count > KF_MAX_POINTS ||
            !grid->width || !grid->height || !grid->stride ||
            grid->width > UINT32_MAX / 12u / grid->height ||
            grid->columns != (grid->width - 1u) / grid->stride + 1u ||
            grid->rows != (grid->height - 1u) / grid->stride + 1u ||
            grid->count != (size_t)grid->columns * grid->rows ||
            !request->colors || request->colors > KF_MAX_COLORS ||
            request->binbits < 4u || request->binbits > 8u ||
            !request->restarts || request->restarts > 32u ||
            (!isfinite(request->threshold) || request->threshold < 0.0f) ||
            !request->iterations || request->iterations > 116u ||
            (request->ward_colors && (request->ward_colors <= request->colors ||
             request->ward_colors > SIXEL_WARD_MAX_CLUSTERS ||
             request->ward_iterations > 30u)))
        return SIXEL_FALSE;
    memset(&g, 0, sizeof(g));
    g.width = grid->width;
    g.stride = grid->stride;
    g.columns = grid->columns;
    g.pixels = grid->width * grid->height;
    g.samples = (uint32_t)grid->count;
    g.colors = request->colors;
    g.binbits = request->binbits;
    g.cover_histogram = request->cover_soft && g.binbits > 6u;
    g.oversplit = request->ward_colors;
    slot->ward.iterations = request->ward_iterations;
    g.minimum = request->minimum_iterations;
    g.threshold = request->threshold;
    g.byte_input = request->pixelformat == SIXEL_PIXELFORMAT_RGB888;
    g.linear = request->linear != 0;
    if ((!g.byte_input &&
            request->pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32) ||
            (g.linear && g.byte_input))
        return SIXEL_FALSE;
    bytes = (size_t)g.pixels * (g.byte_input ? 3u : 12u);
    switch (request->diffuse) {
    case SIXEL_DIFFUSE_NONE:
        slot->diffuse = 0;
        slot->dither = "none";
        break;
    case SIXEL_DIFFUSE_A_DITHER:
        slot->diffuse = 1;
        slot->dither = "a_dither";
        break;
    case SIXEL_DIFFUSE_X_DITHER:
        slot->diffuse = 2;
        slot->dither = "x_dither";
        break;
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        slot->diffuse = 3;
        slot->dither = "bluenoise";
        break;
    default:
        return SIXEL_FALSE;
    }
    if (slot->diffuse && !request->cover_grow && g.samples <= g.colors)
        return SIXEL_FALSE;
    slot->phase_x = request->phase_x;
    slot->phase_y = request->phase_y;
    slot->channel_rgb = request->channel_rgb;
    slot->strength = request->strength;
    slot->dynamic_strength = request->cover_grow && slot->diffuse &&
        !request->strength_fixed;
    slot->snap_policy = request->snap_policy;
    slot->snap_rate = request->snap_rate;
    slot->cover_anchors = request->cover_anchors;
    slot->cover_capacity = request->cover_capacity ?
        request->cover_capacity : g.colors;
    slot->cover_grow = request->cover_grow;
    if (slot->cover_capacity < g.colors ||
            slot->cover_capacity > KF_MAX_COLORS)
        return SIXEL_FALSE;
    centers = g.oversplit > slot->cover_capacity ? g.oversplit :
                                                  slot->cover_capacity;
    bins = g.binbits <= 6u ? 1u << (3u * g.binbits) : 4096u;
    slot->lookup = request->program != NULL ?
        request->program->logical_name : "none";
    slot->point = NULL;
    slot->builder_lanes = 0;
    workspace = 4096u * ((slot->cover_capacity + 31u) / 32u) *
        sizeof(uint32_t);
    if (request->program != NULL) {
        workspace = request->program->workspace_size;
        g.build_groups = request->program->build_groups;
        g.small_build_groups = request->small_build_groups;
        slot->builder_lanes = request->program->build_threads;
    }

    @autoreleasepool {
        if (sixel_gpu_device_acquire(&runtime) != SIXEL_OK)
            return SIXEL_FALSE;
        device = sixel_gpu_metal_device(runtime);
        pthread_mutex_lock(&kf_lock);
        ready = device != nil && kf_prepare(device);
        if (ready && request->program != NULL) {
            slot->point = kf_prepare_point(request->lookup, request->program);
            ready = slot->point != NULL && slot->builder_lanes > 0 &&
                slot->builder_lanes <=
                    slot->point->passes[0].maxTotalThreadsPerThreadgroup;
        }
        if (ready && g.oversplit)
            ready = kf_prepare_ward();
        pthread_mutex_unlock(&kf_lock);
        if (ready && slot->snap_policy != 0) {
            slot->snap = sixel_palette_snap_metal_float32_prepare(device);
            ready = slot->snap != nil;
        }
        if (ready && slot->cover_anchors != 0u) {
            ready = sixel_palette_cover_metal_float32_prepare(device,
                &slot->cover, request->cover_soft, 0);
        }
        if (!ready || !kf_reserve(&slot->buffers[KF_BINS],
                bins * KF_BIN_BYTES, MTLResourceStorageModePrivate) ||
                !kf_prepare_slot(slot, centers) ||
                (g.oversplit && !kf_prepare_ward_slot(&slot->ward,
                                                     g.oversplit)))
            return SIXEL_FALSE;
        if (request->restarts > 1u &&
                (!kf_reserve(&slot->buffers[KF_BEST], sizeof(kf_best_t),
                             MTLResourceStorageModeShared) ||
                 !kf_reserve(&slot->buffers[KF_BEST_COLORS], centers * 12u,
                             MTLResourceStorageModePrivate)))
            return SIXEL_FALSE;
        if (g.binbits > 6u && !kf_reserve(&slot->buffers[KF_SAMPLES],
                (size_t)g.samples * 3u * sizeof(float),
                MTLResourceStorageModePrivate))
            return SIXEL_FALSE;

        if (request->cover_soft) {
            if (!kf_reserve(&slot->cover.cells,
                            16u * SIXEL_METAL_FLOAT32_COVER_CELLS,
                            MTLResourceStorageModePrivate))
                return SIXEL_FALSE;
            slot->cover.histogram = slot->buffers[KF_BINS];
            slot->cover.grid.samples = g.samples;
            slot->cover.histogram_binbits = g.cover_histogram ? 4u : g.binbits;
        }
        if ([slot->workspace length] < workspace) {
            [slot->workspace release];
            slot->workspace = [device newBufferWithLength:workspace
                options:MTLResourceStorageModePrivate];
        }
        if (slot->workspace == nil)
            return SIXEL_FALSE;
        kf_prepare_shifts([slot->buffers[KF_SHIFTS] contents], slot->diffuse,
                          slot->strength, slot->dynamic_strength);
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
        slot->body_gri_limit = request->body_gri_limit;
        slot->iterations = request->iterations;
        slot->restarts = request->restarts;
        slot->seed = request->seed;
        slot->retries = 0;
        slot->trace = slot != &kf_sync_slot &&
            sixel_trace_topic_is_enabled("playback_pipeline");
        status = kf_record(slot);
        if (status != SIXEL_OK)
            kf_clear_submission(slot);
        return status;
    }
}

/* Repair only uncertain final winners after the command. The original
 * source is still retained, including linear input when no raster exists
 * in working sRGB. No palette is read between construction and apply. */
static void
kf_recheck(sixel_metal_float32_kmeans_slot_t const *slot,
    uint32_t const *positions, unsigned int count, unsigned int colors)
{
    float const *source, *palette, *decode, *shifts;
    unsigned char const *bytes;
    unsigned char *indexes;
    float query[3], shift, noise, strength;
    double gap, distance, minimum;
    uint32_t pixel, phase, x, y, bx, by, channel_offset;
    unsigned int entry, channel, color, best;
    size_t offset;

    palette = [slot->buffers[KF_COLORS] contents];
    decode = [slot->buffers[KF_DECODE] contents];
    shifts = [slot->buffers[KF_SHIFTS] contents];
    strength = slot->dynamic_strength ?
        shifts[SIXEL_BN_W * SIXEL_BN_H + colors] : slot->strength;
    indexes = [slot->buffers[KF_INDEX] contents];
    bytes = [slot->input contents];
    source = (float const *)(void const *)bytes;
    for (entry = 0; entry < count; ++entry) {
        pixel = positions[entry];
        offset = (size_t)pixel * 3u;
        x = pixel % slot->geometry.width;
        y = pixel / slot->geometry.width;
        for (channel = 0; channel < 3; ++channel) {
            query[channel] = slot->geometry.byte_input ?
                decode[bytes[offset + channel]] : source[offset + channel];
            if (slot->geometry.linear)
                query[channel] = (float)sixel_color_encode_srgb(query[channel]);
            shift = 0.0f;
            if (slot->diffuse == 1u) {
                phase = ((x + 236u * y) * 119u) & 255u;
                shift = shifts[phase * 3u + channel];
            } else if (slot->diffuse == 2u) {
                phase = (((x & 511u) + channel * 29u) ^
                    ((y & 511u) * 149u)) * 1234u;
                noise = ((float)(phase & 511u) / 256.0f - 1.0f) *
                    strength;
                shift = noise * (32.0f / 255.0f);
            } else if (slot->diffuse == 3u) {
                channel_offset = slot->channel_rgb * (channel + 1u);
                bx = (x + slot->phase_x + 17u * channel_offset) & 63u;
                by = (y + slot->phase_y + 31u * channel_offset) & 63u;
                shift = shifts[by * 64u + bx];
            }
            if (slot->dynamic_strength && slot->diffuse != 2u)
                shift = (shift * strength) * (32.0f / 255.0f);
            query[channel] += shift;
        }
        minimum = INFINITY;
        best = 0;
        for (color = 0; color < colors; ++color) {
            distance = 0.0;
            for (channel = 0; channel < 3; ++channel) {
                gap = (double)query[channel] - palette[color * 3u + channel];
                distance += gap * gap;
            }
            if (distance < minimum) {
                minimum = distance;
                best = color;
            }
        }
        indexes[pixel] = (unsigned char)best;
    }
}

SIXELSTATUS
sixel_palette_kmeans_metal_float32_collect(
    sixel_metal_float32_kmeans_slot_t *slot, unsigned char *indexes,
    float *palette, unsigned int *colors, int *retry_srgb,
    sixel_palette_resident_body_t *body)
{
    id<MTLCommandBuffer> command;
    uint32_t const *result, *params, *repair, *rechecks, *ward;
    kf_best_t const *best;
    unsigned int repaired, publish, primary_iterations;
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
            rechecks = [slot->buffers[KF_RECHECKS] contents];
            ward = slot->geometry.oversplit ? [slot->ward.state contents] :
                NULL;
            primary_iterations = ward != NULL ? ward[4] : result[1];
            best = slot->restarts > 1u ?
                [slot->buffers[KF_BEST] contents] : NULL;
            /* Only growing cover carries an amplitude for each count. */
            publish = !result[2] && params[1] &&
                (best == NULL || best->completed == slot->restarts) &&
                params[1] <= slot->cover_capacity &&
                (!slot->diffuse || params[1] == slot->geometry.colors ||
                 slot->cover_grow) &&
                rechecks[0] <= KF_RECHECK_LIMIT;
            sixel_trace_topic_message("palette_resident",
                "LSXKMF32RES1|pixels=%u|samples=%u|bins=%u|iterations=%u|"
                "uploaded=%" SIXEL_PRI_SIZE "|linear=%u|status=%u|"
                "submissions=%u|waits=%u|intermediate_readbacks=%u|gpu_ms=%.3f"
                "|lookup=%s|dither=%s|colors=%u|rechecks=%u|published=%u"
                "|snap=%d|cover_anchors=%u|snap_rate=%.9g|cover_soft=%u",
                slot->geometry.pixels, slot->geometry.samples, params[0],
                primary_iterations, slot->uploaded, slot->geometry.linear,
                result[2],
                slot->retries + 1, slot->retries + 1, slot->retries,
                ([command GPUEndTime] - [command GPUStartTime]) * 1000,
                slot->lookup, slot->dither, params[1], rechecks[0], publish,
                slot->snap_policy, slot->cover_anchors, slot->snap_rate,
                slot->cover.score != nil);
            if (best != NULL)
                sixel_trace_topic_message("palette_resident",
                    "LSXKMF32RESTART1|requested=%u|completed=%u|winner=%u|"
                    "first_sse=%.9g|best_sse=%.9g",
                    slot->restarts, best->completed,
                    best->completed ? best->index + 1u : 0u,
                    (double)best->first, (double)best->score);
            if (ward != NULL) {
                sixel_trace_topic_message("palette_resident",
                    "LSXKMF32WARD1|oversplit=%u|initial=%u|merges=%u|"
                    "target=%u|primary_iterations=%u|refine_iterations=%u",
                    slot->geometry.oversplit, ward[2], ward[1],
                    slot->geometry.colors, ward[4], ward[2] ? result[1] : 0u);
            }
            if (slot->trace)
                sixel_trace_topic_message("playback_pipeline",
                    "LSXKMF32COLLECT1|slot=%p|submitted=%.9f|returned=%.9f|"
                    "gpu_start=%.9f|gpu_end=%.9f",
                    (void *)slot,
                    sixel_gpu_metal_host_seconds(slot->submitted),
                    sixel_gpu_metal_host_seconds(returned),
                    [command GPUStartTime], [command GPUEndTime]);
            if (publish) {
                if (rechecks[0])
                    kf_recheck(slot, rechecks + 1, rechecks[0], params[1]);
                *colors = params[1];
                if (body == NULL || !slot->body_ready || rechecks[0] ||
                        sixel_body_metal_copy(slot->body, &body->bytes,
                                              &body->size) != SIXEL_OK) {
                    memcpy(palette, [slot->buffers[KF_COLORS] contents],
                           3u * *colors * sizeof(float));
                    memcpy(indexes, [slot->buffers[KF_INDEX] contents],
                           slot->geometry.pixels);
                }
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
    unsigned int *colors, int *retry_srgb, sixel_palette_resident_body_t *body)
{
    SIXELSTATUS status;

    if (retry_srgb != NULL)
        *retry_srgb = 0;
    pthread_mutex_lock(&kf_sync_lock);
    status = sixel_palette_kmeans_metal_float32_submit(&kf_sync_slot,
        request, metal_input, pixels);
    if (status == SIXEL_OK)
        status = sixel_palette_kmeans_metal_float32_collect(&kf_sync_slot,
            indexes, palette, colors, retry_srgb, body);
    pthread_mutex_unlock(&kf_sync_lock);
    return status;
}
#endif
