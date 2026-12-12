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
#include <stdio.h>
#include <string.h>

#include "palette-resident.h"
#include "filter-binning.h"
#include "filter-factory.h"
#include "filter-sample.h"
#include "compat_stub.h"
#include "palette-kmeans-metal-float32.h"
#include "loader-common.h"
#include "options.h"
#include "timer.h"
#include "gpu-runtime-metal.h"
#include "encoder-body-metal-8bit.h"
#include "lookup-policy-6bit-metal-8bit-resident.h"
#include "palette-common-cover.h"
#include "palette-common-merge.h"
#include "palette-common-snap.h"
#include "pixelformat.h"

/* Assemble the Lloyd and selected quantizer programs. */
static char const *const sixel_hb_resident_source[] = {
#include <generated-metal/palette-heckbert-metal-8bit-shader.inc.h>
};

static char const *const sixel_km_resident_sources[] = {
#include <generated-metal/palette-kmeans-metal-8bit-resident-shader.inc.h>
};

static char const *const sixel_ward_resident_sources[] = {
#include <generated-metal/palette-ward-metal-float32-shader.inc.h>
#include <generated-metal/palette-ward-metal-float32-moments-shader.inc.h>
};

enum {
    KM_HISTOGRAM, KM_COUNT, KM_PREFIX, KM_COMPACT, KM_MOMENTS, KM_AXIS,
    KM_TILES, KM_MERGE, KM_SEED, KM_ASSIGN, KM_PARTIAL, KM_REDUCE, KM_UPDATE,
    KM_PACK, KM_SNAP, KM_COVER_HIST, KM_COVER_GAPS,
    KM_COVER, HB_FIRST,
    HB_ACCUMULATE, HB_PREFIX, HB_COMPACT,
    HB_SOLVE, HB_REP, HB_WARD_SOLVE,
    WD_KM_POINTS, WD_KM_INIT, WD_KM_COLLECT, WD_KM_CLUSTERS,
    WD_HB_POINTS, WD_HB_CLUSTERS, WD_SEED, WD_ROWS, WD_MERGE, WD_REPLAY,
    WD_LLOYD_CLEAR, WD_LLOYD_ASSIGN, WD_LLOYD_UPDATE, WD_PACK, KM_STAGE_COUNT
};

enum {
    KM_PARAMS = 9, KM_RGB = 10, KM_HIST = 11, KM_GEOMETRY = 12,
    KM_OFFSETS = 13,
    KM_DISPATCH = 14, KM_FIRST_KEYS = 17, KM_SECOND_KEYS = 18,
    KM_ARGUMENT = 19, KM_LUT_MASKS = 20, KM_PALETTE = 21, KM_TABLE = 22,
    KM_INDICES = 23,
    KM_POLICY = 24, KM_SNAP_TABLE = 25, KM_COVER_BINS = 26,
    KM_ANCHORS = 28, KM_RESULT = 29, KM_BUFFER_COUNT = 30
};

static pthread_mutex_t sixel_km_resident_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> sixel_km_resident_device;
static id<MTLCommandQueue> sixel_km_resident_queue;
static sixel_body_gpu_t *sixel_km_resident_body;
static id<MTLComputePipelineState> sixel_km_resident_stages[KM_STAGE_COUNT];
static id<MTLComputePipelineState>
    sixel_km_resident_lookup[SIXEL_LOOKUP_6BIT_METAL_8BIT_PASSES];
static id<MTLBuffer> sixel_km_resident_buffers[KM_BUFFER_COUNT];
enum {
    HB_POINTS, HB_ORDER, HB_SCRATCH, HB_BOXES, HB_PARAMS, HB_SOLVED,
    HB_FIRST_INDEX, HB_MOMENTS, HB_SAMPLES,
    HB_TILES = 9, HB_BUFFER_COUNT = 10, HB_TONES = 20,
    HB_GRID_TILE = 128, HB_GRID_CELLS = 64 * 64 * 64
};
static id<MTLBuffer> sixel_hb_resident_buffers[HB_BUFFER_COUNT];
enum { WD_WORK, WD_MEANS, WD_CACHE, WD_PARAMS, WD_PAIRS, WD_BUFFERS };
static id<MTLBuffer> sixel_ward_resident_buffers[WD_BUFFERS];

typedef struct sixel_hb_resident_params {
    uint32_t count, colors, total;
    float weight0, weight1, weight2;
} sixel_hb_resident_params_t;

typedef struct sixel_km_geometry {
    uint32_t width, height, stride, colors, min_iterations;
    float threshold;
    uint32_t target, heckbert, representative;
} sixel_km_geometry_t;

static SIXELSTATUS
sixel_km_resident_prepare(int heckbert, int ward)
{
    static char const *const names[KM_STAGE_COUNT] = {
        "histogram", "count_bins", "prefix", "compact", "moments", "axis",
        "tiles", "merge_keys", "seed", "km_assign", "km_partial", "km_reduce",
        "km_update", "pack", "final_snap",
        "cover_histogram", "cover_gaps", "cover_repair",
        "heckbert_histogram_first",
        "heckbert_histogram_accumulate", "heckbert_histogram_prefix",
        "heckbert_histogram_compact", "heckbert_solve",
        "heckbert_representatives", "heckbert_solve",
        "resident_ward_km_points", "resident_ward_km_init",
        "resident_ward_km_collect", "resident_ward_km_clusters",
        "resident_ward_hb_points", "resident_ward_hb_clusters",
        "resident_ward_seed", "ward_rows", "ward_merge", "resident_ward_replay",
        "resident_ward_lloyd_clear", "resident_ward_lloyd_assign",
        "resident_ward_lloyd_update", "resident_ward_pack"
    };
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    unsigned int i;

    if (sixel_km_resident_lookup[0] != nil &&
            sixel_km_resident_stages[heckbert ? HB_REP : KM_PACK] != nil &&
            (!heckbert || sixel_km_resident_stages[ward ? HB_WARD_SOLVE
                                                         : HB_SOLVE]) &&
            (!ward || sixel_km_resident_stages[heckbert ? WD_HB_CLUSTERS
                                                        : WD_KM_CLUSTERS]))
        return SIXEL_OK;
    if (sixel_km_resident_device == nil)
        sixel_km_resident_device = MTLCreateSystemDefaultDevice();
    if (sixel_km_resident_device == nil)
        return SIXEL_FALSE;
    if (sixel_km_resident_queue == nil)
        sixel_km_resident_queue = [sixel_km_resident_device newCommandQueue];
    if (sixel_km_resident_queue == nil)
        return SIXEL_BAD_ALLOCATION;
    source = [NSMutableString string];
    sixel_kmeans_metal_append_lloyd_shader((__bridge void *)source);
    if (heckbert) {
        [source appendString:@"\n#define SIXEL_HECKBERT_RESIDENT 1\n"];
        if (ward)
            [source appendString:@"#define SIXEL_HECKBERT_WARD_RESIDENT 1\n"];
        for (i = 0; i < sizeof(sixel_hb_resident_source) /
                        sizeof(sixel_hb_resident_source[0]); ++i)
            [source appendString:@(sixel_hb_resident_source[i])];
    }
    for (i = 0; i < sizeof(sixel_km_resident_sources) /
                    sizeof(sixel_km_resident_sources[0]); ++i)
        [source appendString:@(sixel_km_resident_sources[i])];
    if (ward) {
        for (i = 0; i < sizeof(sixel_ward_resident_sources) /
                         sizeof(sixel_ward_resident_sources[0]); ++i)
            [source appendString:@(sixel_ward_resident_sources[i])];
    }
    sixel_lookup_6bit_metal_8bit_append(source);
    options = [[MTLCompileOptions alloc] init];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    library = [sixel_km_resident_device newLibraryWithSource:source
                                                 options:options error:&error];
    [options release];
    if (library == nil) {
        NSLog(@"Resident Metal palette: %@", error);
        return SIXEL_FEATURE_ERROR;
    }
    for (i = 0; i < KM_STAGE_COUNT; ++i) {
        if (sixel_km_resident_stages[i] != nil ||
                (heckbert && i < KM_SNAP) ||
                (!heckbert && i >= HB_FIRST && i <= HB_WARD_SOLVE) ||
                (ward && i == HB_SOLVE) ||
                (!ward && i >= HB_WARD_SOLVE) ||
                (heckbert && i >= WD_KM_POINTS && i <= WD_KM_CLUSTERS) ||
                (!heckbert && i >= WD_HB_POINTS && i <= WD_HB_CLUSTERS))
            continue;
        function = [library newFunctionWithName:@(names[i])];
        sixel_km_resident_stages[i] = function == nil ? nil :
            [sixel_km_resident_device newComputePipelineStateWithFunction:
                function error:nil];
        [function release];
        if (sixel_km_resident_stages[i] == nil) {
            NSLog(@"Resident Metal palette stage %s is unavailable", names[i]);
            [library release];
            return SIXEL_FEATURE_ERROR;
        }
    }
    if (!sixel_lookup_6bit_metal_8bit_prepare(library,
                                           sixel_km_resident_lookup)) {
        [library release];
        return SIXEL_FEATURE_ERROR;
    }
    [library release];
    return SIXEL_OK;
}

static int
sixel_resident_buffers_allocate(id<MTLBuffer> *buffers,
    NSUInteger const *lengths, unsigned int count, uint32_t shared)
{
    id<MTLBuffer> buffer;
    MTLResourceOptions mode;
    unsigned int i;

    for (i = 0; i < count; ++i) {
        if (lengths[i] == 0)
            continue;
        mode = (shared & (1u << i)) != 0
            ? MTLResourceStorageModeShared : MTLResourceStorageModePrivate;
        if (buffers[i].length >= lengths[i] &&
                buffers[i].resourceOptions == mode)
            continue;
        buffer = [sixel_km_resident_device newBufferWithLength:lengths[i]
                                                      options:mode];
        if (buffer == nil)
            return 0;
        [buffers[i] release];
        buffers[i] = buffer;
    }
    return 1;
}

static int
sixel_km_resident_storage(unsigned int samples, unsigned int pixels,
                          unsigned int colors, int heckbert, int ward,
                          int spell, int copy_rgb)
{
    NSUInteger padded, groups;
    NSUInteger lengths[KM_BUFFER_COUNT];
    NSUInteger hb_lengths[HB_BUFFER_COUNT];
    /* WardWork contains fixed byte-grid storage and integer cluster
     * moments. The trailing pad covers its aligned control words. */
    static NSUInteger const ward_lengths[WD_BUFFERS] = {
        24u*32768u + 128u*SIXEL_WARD_MAX_CLUSTERS + 32u,
        16u*SIXEL_WARD_MAX_CLUSTERS, 8u*SIXEL_WARD_MAX_CLUSTERS, 8u,
        4u*SIXEL_WARD_MAX_CLUSTERS
    };
    uint32_t shared;

    padded = (samples + 127u) & ~127u;
    groups = (padded + 511u) / 512u;
    shared = (1u << KM_RGB) | (1u << KM_INDICES) | (1u << KM_SNAP_TABLE) |
             (1u << KM_ANCHORS) | (1u << KM_RESULT);
    if (spell)
        shared &= ~(1u << KM_INDICES);
    memcpy(lengths, (NSUInteger[]){
        12*padded, 4*padded, 12*colors, 4*padded, 4*padded,
        16*colors*groups, 16*colors, 20, 68*groups, 24,
        copy_rgb ? 3*(NSUInteger)pixels : 0, 16*32768, 0, 4*256, 24,
        48*((padded+63)/64), 16, 8*padded, 8*padded, 0, 4096*4,
        768, 262144, pixels, 0, 256, 16*4096, 4*4096, 78, 776
    }, sizeof(lengths));
    if (heckbert) {
        /* The shared palette tail uses only state, parameters and slots
         * 10 onward. The Heckbert split has its own typed buffers. */
        memcpy(hb_lengths, (NSUInteger[]){
            [HB_POINTS] = 16*samples,
            [HB_ORDER] = 4*samples,
            [HB_SCRATCH] = 4*samples,
            [HB_BOXES] = 16*colors,
            [HB_PARAMS] = sizeof(sixel_hb_resident_params_t),
            [HB_SOLVED] = 4,
            [HB_FIRST_INDEX] = 4*HB_GRID_CELLS,
            [HB_MOMENTS] = 16*samples,
            [HB_SAMPLES] = 4*samples,
            [HB_TILES] = 4*((samples + HB_GRID_TILE - 1u) / HB_GRID_TILE)
        }, sizeof(hb_lengths));
        memset(lengths, 0, SIXEL_KM_STATE*sizeof(*lengths));
        lengths[SIXEL_KM_MAXIMA] = 0;
        lengths[KM_HIST] = 0;
        memset(lengths + KM_OFFSETS, 0, (KM_PALETTE-KM_OFFSETS)*
                                            sizeof(*lengths));
        if (!sixel_resident_buffers_allocate(sixel_hb_resident_buffers,
                hb_lengths, HB_BUFFER_COUNT, 0u))
            return 0;
    }
    if (ward && !sixel_resident_buffers_allocate(sixel_ward_resident_buffers,
            ward_lengths, WD_BUFFERS, 0u))
        return 0;
    return sixel_resident_buffers_allocate(sixel_km_resident_buffers,
        lengths, KM_BUFFER_COUNT, shared);
}

static int
sixel_km_resident_dispatch(id<MTLCommandBuffer> command, unsigned int stage,
    unsigned int count, unsigned int lanes, int indirect, unsigned int arg,
    int reverse, sixel_km_geometry_t const *geometry, uint32_t const policy[4],
    id<MTLBuffer> rgb_input)
{
    id<MTLComputeCommandEncoder> encoder;
    id<MTLBuffer> *buffers;
    MTLSize group;
    unsigned int i, slots;

    buffers = sixel_km_resident_buffers;
    if (lanes > sixel_km_resident_stages[stage].maxTotalThreadsPerThreadgroup)
        return 0;
    encoder = [command computeCommandEncoder];
    if (encoder == nil)
        return 0;
    [encoder setComputePipelineState:sixel_km_resident_stages[stage]];
    for (i = 0; i < KM_RESULT; ++i) {
        if (i == KM_RGB)
            [encoder setBuffer:rgb_input offset:0 atIndex:i];
        else if (buffers[i] != nil)
            [encoder setBuffer:buffers[i] offset:0 atIndex:i];
    }
    if ((stage >= HB_FIRST && stage <= HB_WARD_SOLVE) ||
            stage == WD_HB_POINTS || stage == WD_HB_CLUSTERS) {
        slots = stage < HB_SOLVE ? HB_BUFFER_COUNT : HB_FIRST_INDEX;
        for (i = 0; i < slots; ++i)
            [encoder setBuffer:sixel_hb_resident_buffers[i] offset:0
                        atIndex:i];
        if (stage == HB_FIRST || stage == HB_COMPACT)
            [encoder setBytes:sixel_safe_tones length:sizeof(sixel_safe_tones)
                      atIndex:HB_TONES];
    }
    if (stage >= WD_KM_POINTS) {
        [encoder setBuffer:sixel_ward_resident_buffers[WD_WORK] offset:0
                    atIndex:30];
        [encoder setBuffer:sixel_ward_resident_buffers[WD_MEANS] offset:0
                    atIndex:29];
        [encoder setBuffer:sixel_ward_resident_buffers[WD_PARAMS] offset:0
                    atIndex:28];
        [encoder setBuffer:sixel_ward_resident_buffers[WD_PAIRS] offset:0
                    atIndex:27];
        if (stage == WD_PACK)
            [encoder setBytes:sixel_safe_tones length:sizeof(sixel_safe_tones)
                      atIndex:HB_TONES];
        if (stage == WD_ROWS || stage == WD_MERGE) {
            [encoder setBuffer:sixel_ward_resident_buffers[WD_MEANS] offset:0
                        atIndex:0];
            [encoder setBuffer:sixel_ward_resident_buffers[WD_CACHE] offset:0
                        atIndex:1];
            [encoder setBuffer:sixel_ward_resident_buffers[WD_PARAMS] offset:0
                        atIndex:2];
            [encoder setBuffer:sixel_ward_resident_buffers[WD_PAIRS] offset:0
                        atIndex:3];
        }
    }
    if (reverse) {
        [encoder setBuffer:buffers[KM_SECOND_KEYS] offset:0
                    atIndex:KM_FIRST_KEYS];
        [encoder setBuffer:buffers[KM_FIRST_KEYS] offset:0
                    atIndex:KM_SECOND_KEYS];
    }
    [encoder setBytes:geometry length:sizeof(*geometry) atIndex:KM_GEOMETRY];
    [encoder setBytes:&arg length:sizeof(arg) atIndex:KM_ARGUMENT];
    [encoder setBytes:policy length:4*sizeof(*policy) atIndex:KM_POLICY];
    group = MTLSizeMake(lanes, 1, 1);
    if (indirect >= 0) {
        [encoder dispatchThreadgroupsWithIndirectBuffer:buffers[KM_DISPATCH]
            indirectBufferOffset:(NSUInteger)indirect
            threadsPerThreadgroup:group];
    } else {
        [encoder dispatchThreadgroups:MTLSizeMake((count+lanes-1)/lanes, 1, 1)
                 threadsPerThreadgroup:group];
    }
    [encoder endEncoding];
    return 1;
}

typedef struct sixel_metal_binning_context {
    id<MTLCommandBuffer> command;
    id<MTLBuffer> rgb_input;
    sixel_km_geometry_t const *geometry;
    uint32_t const *policy;
    int heckbert;
} sixel_metal_binning_context_t;

static SIXELSTATUS
sixel_metal_record_binning(void *context,
    sixel_filter_sample_grid_t const *grid)
{
    sixel_metal_binning_context_t const *binning;
    unsigned int samples, tiles, lanes;

    binning = context;
    samples = (unsigned int)grid->count;
#define RECORD(stage, count, lanes, arg) \
    if (!sixel_km_resident_dispatch(binning->command, stage, count, lanes, \
             -1, arg, 0, binning->geometry, binning->policy, \
             binning->rgb_input)) \
        return SIXEL_RUNTIME_ERROR
    if (binning->heckbert) {
        tiles = (samples + HB_GRID_TILE - 1u) / HB_GRID_TILE;
        lanes = (unsigned int)
            sixel_km_resident_stages[HB_COMPACT].threadExecutionWidth;
        if (!lanes)
            return SIXEL_RUNTIME_ERROR;

        /* The first pass gathers sampled pixels directly from the RGB
         * buffer and writes the first-seen cell index in the same launch. */
        RECORD(HB_FIRST, samples, HB_GRID_TILE, 0);
        RECORD(HB_ACCUMULATE, samples, HB_GRID_TILE, samples);
        RECORD(HB_PREFIX, 1, 1, samples);
        RECORD(HB_COMPACT, tiles * lanes, lanes, samples);
    } else {
        RECORD(KM_HISTOGRAM, samples, 128, 0);
        RECORD(KM_COUNT, 256, 64, 0);
        RECORD(KM_PREFIX, 1, 1, 0);
        RECORD(KM_COMPACT, 256, 64, 0);
    }
#undef RECORD
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_metal_resident(sixel_palette_resident_request_t const *request,
    void *metal_input, unsigned char const *rgb, unsigned char *indices,
    unsigned char *palette, unsigned int *colors,
    sixel_palette_resident_body_t *body)
{
    sixel_body_metal_palette_t body_palette;
    sixel_lookup_6bit_metal_8bit_resident_t lookup;
    sixel_km_geometry_t geometry;
    sixel_filter_sample_grid_t const *grid;
    sixel_filter_binning_config_t binning;
    sixel_metal_binning_context_t binning_context;
    sixel_filter_t binning_filter;
    NSUInteger simd, lanes;
    uint32_t policy[4];
    uint32_t const *result;
    unsigned int samples, pixels, i, run, tiles, split_stage;
    unsigned int ward_rows_width, ward_merge_lanes;
    int reverse, heckbert, ward, trace;
    double uploaded, submitted, waited, readback;
    size_t rgb_bytes, upload_bytes, result_bytes;
    SIXELSTATUS status;
    id<MTLBuffer> *buffers;
    id<MTLBuffer> rgb_input;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    unsigned char *table;
    float value, target;

    if (request == NULL || rgb == NULL ||
            (body == NULL && (!indices || !palette || !colors)) ||
            request->colors == 0 ||
            request->colors > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    heckbert = request->quantizer == SIXEL_QUANTIZE_MODEL_MEDIANCUT;
    ward = request->ward_colors != 0;
    ward_rows_width = 0;
    ward_merge_lanes = 0;
    if (ward && (request->ward_colors <= request->colors ||
            request->ward_colors > SIXEL_WARD_MAX_CLUSTERS ||
            request->ward_iterations > 30u))
        return SIXEL_BAD_ARGUMENT;
    if (!heckbert &&
            (request->max_iterations == 0 || request->max_iterations > 116u))
        return SIXEL_BAD_ARGUMENT;
    grid = request->grid;
    if (grid == NULL || !grid->stride || !grid->width || !grid->height ||
            !grid->count || grid->count > 32768u ||
            grid->width > UINT32_MAX / 3u / grid->height)
        return SIXEL_FALSE;
    pixels = grid->width * grid->height;
    samples = (unsigned int)grid->count;
    geometry = (sixel_km_geometry_t){grid->width, grid->height, grid->stride,
        ward ? request->ward_colors : request->colors, request->min_iterations,
        request->threshold, request->colors, heckbert, request->representative};
    tiles = (samples + HB_GRID_TILE - 1u) / HB_GRID_TILE;
    policy[0] = request->snap;
    policy[1] = request->cover;
    policy[2] = request->soft;
    policy[3] = request->grow;
    buffers = sixel_km_resident_buffers;
    trace = sixel_trace_topic_is_enabled("palette_resident");
    pthread_mutex_lock(&sixel_km_resident_lock);
    @autoreleasepool {
        if (body != NULL && sixel_km_resident_body == NULL &&
                sixel_body_metal_resident_new(&sixel_km_resident_body) !=
                    SIXEL_OK) {
            status = SIXEL_FALSE;
            goto end;
        }
        status = sixel_km_resident_prepare(heckbert, ward);
        if (ward && status == SIXEL_FEATURE_ERROR)
            status = SIXEL_FALSE;
        if (status != SIXEL_OK)
            goto end;
        if (ward) {
            ward_rows_width = (unsigned int)
                sixel_km_resident_stages[WD_ROWS].threadExecutionWidth;
            ward_merge_lanes = sixel_ward_metal_merge_lanes(geometry.colors,
                (unsigned int)
                    sixel_km_resident_stages[WD_MERGE].threadExecutionWidth,
                (unsigned int)sixel_km_resident_stages[WD_MERGE]
                    .maxTotalThreadsPerThreadgroup);
            if (!ward_rows_width || !ward_merge_lanes) {
                status = SIXEL_FALSE;
                goto end;
            }
        }
        /* All sampling and application dispatches read the same input.
         * A different device or CPU view still uses the shared upload. */
        rgb_bytes = 3U * (size_t)pixels;
        rgb_input = (__bridge id<MTLBuffer>)metal_input;
        if ([rgb_input device] != sixel_km_resident_device ||
                [rgb_input contents] != rgb || [rgb_input length] < rgb_bytes)
            rgb_input = nil;
        upload_bytes = rgb_input == nil ? rgb_bytes : 0U;
        status = SIXEL_BAD_ALLOCATION;
        if (!sixel_km_resident_storage(samples, pixels, geometry.colors,
                heckbert, ward, body != NULL, upload_bytes != 0U))
            goto end;
        uploaded = 0.0;
        if (upload_bytes != 0U) {
            rgb_input = buffers[KM_RGB];
            uploaded = trace ? sixel_timer_monotonic() : 0.0;
            memcpy([rgb_input contents], rgb, upload_bytes);
            if (trace)
                uploaded = sixel_timer_monotonic() - uploaded;
        }
        if (request->snap) {
            table = buffers[KM_SNAP_TABLE].contents;
            for (i = 0; i < 256; ++i) {
                value = sixel_pixelformat_byte_to_float(
                    SIXEL_PIXELFORMAT_RGB888, 0, (unsigned char)i);
                target = sixel_pixelformat_byte_to_float(
                    SIXEL_PIXELFORMAT_RGB888, 0,
                    sixel_palette_reversible_value(i));
                value += (target-value)*(float)request->snap_rate;
                table[i] = sixel_pixelformat_float_channel_to_byte(
                    SIXEL_PIXELFORMAT_RGB888, 0, value);
            }
        }
        if (request->cover && !request->soft) {
            table = buffers[KM_ANCHORS].contents;
            for (i = 0; i < SIXEL_PALETTE_COVER_ANCHOR_MAX; ++i)
                memcpy(table+3*i, sixel_palette_cover_fixed_anchor(i), 3);
        }

        status = SIXEL_RUNTIME_ERROR;
        command = [sixel_km_resident_queue commandBuffer];
        blit = [command blitCommandEncoder];
        if (blit == nil)
            goto end;
        if (heckbert) {
            [blit fillBuffer:sixel_hb_resident_buffers[HB_FIRST_INDEX]
                       range:NSMakeRange(0,4*HB_GRID_CELLS) value:255];
            [blit fillBuffer:sixel_hb_resident_buffers[HB_MOMENTS]
                       range:NSMakeRange(0,16*samples) value:0];
            [blit fillBuffer:sixel_hb_resident_buffers[HB_TILES]
                       range:NSMakeRange(0,4*tiles) value:0];
        } else {
            [blit fillBuffer:buffers[KM_HIST]
                       range:NSMakeRange(0,16*32768) value:0];
        }
        [blit fillBuffer:buffers[SIXEL_KM_STATE]
                   range:NSMakeRange(0,20) value:0];
        if (request->cover && request->soft && heckbert)
            [blit fillBuffer:buffers[KM_COVER_BINS]
                       range:NSMakeRange(0,16*4096) value:0];
        [blit endEncoding];

        memset(&binning, 0, sizeof(binning));
        binning_context = (sixel_metal_binning_context_t){
            command, rgb_input, &geometry, policy, heckbert};
        binning.grid_input = grid;
        binning.record = sixel_metal_record_binning;
        binning.record_context = &binning_context;
        status = sixel_filter_factory_init_by_kind(SIXEL_FILTER_KIND_BINNING,
                                                   &binning, &binning_filter);
        if (status != SIXEL_OK)
            goto end;
        status = sixel_filter_run(&binning_filter, NULL, NULL);
        sixel_filter_teardown(&binning_filter);
        if (status != SIXEL_OK)
            goto end;
        status = SIXEL_RUNTIME_ERROR;

#define RUN(stage, count, lanes, indirect, arg, reverse) \
        if (!sixel_km_resident_dispatch(command, stage, count, lanes, \
                 indirect, arg, reverse, &geometry, policy, rgb_input)) \
            goto end
        if (heckbert) {
            split_stage = ward ? HB_WARD_SOLVE : HB_SOLVE;
            simd = sixel_km_resident_stages[split_stage].threadExecutionWidth;
            lanes = sixel_km_resident_stages[split_stage]
                .maxTotalThreadsPerThreadgroup;
            if (!simd || 256u % simd != 0u)
                goto end;
            if (lanes > 1024u)
                lanes = 1024u;
            if (lanes > 32u * simd)
                lanes = 32u * simd;
            lanes -= lanes % simd;
            if (lanes < 256u)
                goto end;
            RUN(split_stage, (unsigned int)lanes, (unsigned int)lanes,
                -1, 0, 0);
            if (ward) {
                RUN(WD_HB_POINTS, samples, 128, -1, 0, 0);
                RUN(WD_HB_CLUSTERS, geometry.colors, 128, -1, 0, 0);
            } else {
                RUN(HB_REP, request->colors, 128, -1, 0, 0);
            }
        } else {
            if (ward)
                RUN(WD_KM_POINTS, 256, 64, -1, 0, 0);
            RUN(KM_MOMENTS, (samples+63)/64, 32, -1, 0, 0);
            RUN(KM_AXIS, 1, 1, -1, 0, 0);
            RUN(KM_TILES, 0, 128, 0, 0, 0);
            reverse = 0;
            for (run = 128; run < samples; run *= 2) {
                RUN(KM_MERGE, 0, 128, 0, run, reverse);
                reverse = !reverse;
            }
            RUN(KM_SEED, 1, 1, -1, 0, reverse);
            for (i = 0; i < request->max_iterations; ++i) {
                RUN(KM_ASSIGN, 0, 128, 0, 0, 0);
                RUN(KM_PARTIAL, 0, 128, 12, 0, 0);
                RUN(KM_REDUCE, geometry.colors, 128, -1, 0, 0);
                RUN(KM_UPDATE, 1, 1, -1, 0, 0);
            }
            if (ward) {
                RUN(WD_KM_INIT, geometry.colors, 128, -1, 0, 0);
                RUN(KM_ASSIGN, 0, 128, 0, 0, 0);
                RUN(WD_KM_COLLECT, 0, 128, 0, 0, 0);
                RUN(WD_KM_CLUSTERS, geometry.colors, 128, -1, 0, 0);
            } else {
                /* Resident K-means has one restart. Nothing consumes a
                 * final SSE score before packing the selected centers. */
                RUN(KM_PACK, request->colors, 128, -1, 0, 0);
            }
        }
        if (ward) {
            RUN(WD_SEED, geometry.colors, 128, -1, 0, 0);
            RUN(WD_ROWS, geometry.colors * ward_rows_width, ward_rows_width,
                -1, 0, 0);
            RUN(WD_MERGE, ward_merge_lanes, ward_merge_lanes, -1, 0, 0);
            RUN(WD_REPLAY, 1, 1, -1, 0, 0);
            for (i = 0; i < request->ward_iterations; ++i) {
                RUN(WD_LLOYD_CLEAR, request->colors, 128, -1, 0, 0);
                RUN(WD_LLOYD_ASSIGN, samples, 128, -1, 0, 0);
                RUN(WD_LLOYD_UPDATE, 1, 1, -1, 0, 0);
            }
            RUN(WD_PACK, request->colors, 128, -1, 0, 0);
        }
        if (request->snap) {
            RUN(KM_SNAP, request->colors, 128, -1, 0, 0);
        }
        if (request->cover && request->soft) {
            if (heckbert) {
                RUN(KM_COVER_HIST, samples, 128, -1, 0, 0);
            }
            RUN(KM_COVER_GAPS, 4096, 128, -1, samples, 0);
        }
        if (request->cover) {
            RUN(KM_COVER, 256, 256, -1, 0, 0);
        }
#undef RUN
        lookup = (sixel_lookup_6bit_metal_8bit_resident_t){
            rgb_input, buffers[KM_PALETTE], buffers[KM_PARAMS],
            buffers[KM_LUT_MASKS],
            buffers[KM_TABLE], buffers[KM_INDICES],
            offsetof(sixel_km_metal_params_t, centers), pixels,
            !heckbert && geometry.colors <= 32 && !request->cover
        };
        if (request->lookup_policy != SIXEL_LUT_POLICY_6BIT ||
                request->position != NULL)
            status = sixel_gpu_metal_record_rgb8_point(command, rgb_input,
                buffers[KM_PALETTE], buffers[KM_PARAMS],
                offsetof(sixel_km_metal_params_t, centers),
                buffers[KM_INDICES], grid->width, grid->height,
                request->lookup_policy, !request->cover ? request->colors :
                    SIXEL_PALETTE_MAX, request->position);
        else
            status = sixel_lookup_6bit_metal_8bit_record(command,
                sixel_km_resident_lookup, &lookup);
        if (status != SIXEL_OK)
            goto end;
        status = SIXEL_RUNTIME_ERROR;
        if (body != NULL) {
            body_palette = (sixel_body_metal_palette_t){
                buffers[KM_PALETTE], buffers[KM_PARAMS],
                buffers[SIXEL_KM_STATE],
                offsetof(sixel_km_metal_params_t, centers),
                offsetof(sixel_km_metal_state_t, failed), nil, 0
            };
            status = sixel_body_metal_record(sixel_km_resident_body,
                command, buffers[KM_INDICES], &body_palette, grid->width,
                grid->height, request->cover ? SIXEL_PALETTE_MAX :
                    request->colors, request->body_gri_limit);
            if (status != SIXEL_OK)
                goto end;
            status = SIXEL_RUNTIME_ERROR;
        } else {
            /* Publish only after the entire indexed result is ready. */
            blit = [command blitCommandEncoder];
            if (blit == nil)
                goto end;
            [blit copyFromBuffer:buffers[KM_PALETTE] sourceOffset:0
                        toBuffer:buffers[KM_RESULT]
                destinationOffset:8 size:768];
            [blit copyFromBuffer:buffers[KM_PARAMS] sourceOffset:4
                        toBuffer:buffers[KM_RESULT] destinationOffset:0 size:4];
            [blit copyFromBuffer:buffers[SIXEL_KM_STATE] sourceOffset:8
                        toBuffer:buffers[KM_RESULT] destinationOffset:4 size:4];
            [blit endEncoding];
        }
        submitted = trace ? sixel_timer_monotonic() : 0.0;
        [command commit];
        [command waitUntilCompleted];
        waited = trace ? sixel_timer_monotonic() - submitted : 0.0;
        sixel_gpu_statistics_record_metal(command);
        if (command.status != MTLCommandBufferStatusCompleted)
            goto end;
        readback = trace ? sixel_timer_monotonic() : 0.0;
        if (body != NULL) {
            status = sixel_body_metal_copy(sixel_km_resident_body,
                &body->bytes, &body->size);
            if (status != SIXEL_OK)
                goto end;
            result_bytes = (size_t)body->size;
        } else {
            result = buffers[KM_RESULT].contents;
            if (result[1] || result[0] == 0 || result[0] > 256) {
                if (ward)
                    status = SIXEL_FALSE;
                goto end;
            }
            /* The automatic positional amplitude uses the final palette
             * size. A changed count needs the ordinary resolver. */
            if (request->position != NULL && result[0] != request->colors) {
                status = SIXEL_FALSE;
                goto end;
            }
            *colors = result[0];
            memcpy(palette, result+2, 3*result[0]);
            memcpy(indices, buffers[KM_INDICES].contents, pixels);
            result_bytes = (size_t)pixels + 3U * result[0];
        }
        if (trace) {
            sixel_trace_topic_message("palette_resident",
                "LSXMETALRESIDENT1|output=%s|upload_bytes=%" SIXEL_PRI_SIZE
                "|output_copy_bytes=%" SIXEL_PRI_SIZE
                "|upload_ms=%.4f|submit_to_complete_ms=%.4f|gpu_ms=%.4f"
                "|output_copy_ms=%.4f|submissions=1|completion_waits=1"
                "|intermediate_readbacks=0",
                body != NULL ? "body" : "indexed", upload_bytes,
                result_bytes, 1000.0 * uploaded, 1000.0 * waited,
                1000.0 * (command.GPUEndTime - command.GPUStartTime),
                1000.0 * (sixel_timer_monotonic() - readback));
        }
        status = SIXEL_OK;
end:
        pthread_mutex_unlock(&sixel_km_resident_lock);
    }
    return status;
}
#endif /* HAVE_METAL */
