/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "compat_stub.h"
#include "dither-policy-atkinson-metal-float32.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "bluenoise_64x64.h"

typedef struct sixel_atkinson_rgbf32_params {
    uint32_t width, height, colors, serpentine;
    uint32_t step, tiles_x, clamp_policy, source_tail;
    float margin, deadzone_squared;
    uint32_t index_tail, capture_query;
} sixel_atkinson_rgbf32_params_t;

static pthread_mutex_t g_atkinson_rgbf32_lock = PTHREAD_MUTEX_INITIALIZER;
/* Cell executions hold the workspace until GPU completion. The pipeline
 * lock never takes the workspace lock. */
static pthread_mutex_t g_atkinson_rgbf32_cells_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLBuffer> g_atkinson_rgbf32_cells_workspace;
static id<MTLBuffer> g_atkinson_rgbf32_cells_a, g_atkinson_rgbf32_cells_b;
static char const *const *g_atkinson_rgbf32_cells_key_chunks;
static char const *g_atkinson_rgbf32_cells_key_prefix;
static size_t g_atkinson_rgbf32_cells_key_size;
static uint32_t g_atkinson_rgbf32_cells_key_counts[2];
static float g_atkinson_rgbf32_cells_key_palette[3 * SIXEL_PALETTE_MAX];
static id<MTLDevice> g_atkinson_rgbf32_device;
static id<MTLCommandQueue> g_atkinson_rgbf32_queue;
static id<MTLComputePipelineState> g_atkinson_rgbf32_pipeline[2];
static id<MTLComputePipelineState> g_atkinson_rgbf32_lookup_pipeline;
static id<MTLComputePipelineState> g_atkinson_rgbf32_lookup_builder;
static id<MTLComputePipelineState> g_atkinson_rgbf32_tile_pipeline[2];
static char const *const *g_atkinson_rgbf32_tile_chunks[2];
static char const *const *g_atkinson_rgbf32_lookup_chunks;
static char const *g_atkinson_rgbf32_lookup_entry;
static char const *g_atkinson_rgbf32_lookup_prefix;
static int g_atkinson_rgbf32_lookup_packed;
static id<MTLBuffer> g_atkinson_rgbf32_phase;
static id<MTLBuffer> g_atkinson_rgbf32_positions;
static id<MTLBuffer> g_atkinson_rgbf32_tile_positions;
static id<MTLBuffer> g_atkinson_rgbf32_feedback_positions;
#if __has_include(<Metal/MTLResidencySet.h>)
static id<MTLResidencySet> g_atkinson_rgbf32_residency;
#endif
static char const *const atkinson_rgbf32_source[] = {
#include <generated-metal/dither-policy-atkinson-metal-float32-shader.inc.h>
    NULL
};

/* Match the translated rank tile used by the byte solver. Each phase needs
 * exactly one quarter of its positions to cover every pixel once per cycle. */
static int
sixel_atkinson_rgbf32_make_phases(unsigned char *phase, uint32_t *positions)
{
    uint32_t counts[4] = { 0 };
    size_t x, y;
    unsigned int bucket;

    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            bucket = sixel_bn64[((y + 7) & 63u) * 64u +
                                ((x + 43) & 63u)] / 64u;
            if (counts[bucket] >= 1024u) {
                return 0;
            }
            phase[y * 64u + x] = (unsigned char)bucket;
            positions[bucket * 1024u + counts[bucket]++] =
                (uint32_t)(y * 64u + x);
        }
    }
    return 1;
}

static int
sixel_atkinson_rgbf32_prepare_device(void)
{
    unsigned char phase[4096];
    uint32_t positions[4096];

    if (g_atkinson_rgbf32_queue != nil) return 1;
    if (!sixel_atkinson_rgbf32_make_phases(phase, positions)) return 0;
    if (g_atkinson_rgbf32_device == nil) {
        g_atkinson_rgbf32_device = MTLCreateSystemDefaultDevice();
    }
    g_atkinson_rgbf32_queue = [g_atkinson_rgbf32_device newCommandQueue];
    g_atkinson_rgbf32_phase = [g_atkinson_rgbf32_device
        newBufferWithBytes:phase
        length:sizeof(phase) options:MTLResourceStorageModeShared];
    g_atkinson_rgbf32_positions = [g_atkinson_rgbf32_device
        newBufferWithBytes:positions
        length:sizeof(positions) options:MTLResourceStorageModeShared];
    if (g_atkinson_rgbf32_queue == nil || g_atkinson_rgbf32_phase == nil ||
            g_atkinson_rgbf32_positions == nil) {
        [g_atkinson_rgbf32_positions release];
        [g_atkinson_rgbf32_phase release];
        [g_atkinson_rgbf32_queue release];
        g_atkinson_rgbf32_queue = nil;
        return 0;
    }
    return 1;
}

static int
sixel_atkinson_rgbf32_prepare_tile_positions(void)
{
    unsigned char const *phase;
    uint32_t tile_positions[4096];
    uint32_t counts[4] = { 0 };
    uint32_t tile, x, y, position, bucket;
    uint32_t tile_x, tile_y;

    if (g_atkinson_rgbf32_tile_positions != nil) return 1;
    phase = [g_atkinson_rgbf32_phase contents];
    /* Reorder only within each phase. Morton-ordered 8x8 blocks keep each
     * collective's corrected samples spatially close while its neighbors
     * retain exactly the same residual generation. */
    for (tile = 0; tile < 64u; ++tile) {
        tile_x = (tile & 1u) | ((tile >> 1u) & 2u) | ((tile >> 2u) & 4u);
        tile_y = ((tile >> 1u) & 1u) | ((tile >> 2u) & 2u) |
                 ((tile >> 3u) & 4u);
        for (y = 0; y < 8u; ++y) {
            for (x = 0; x < 8u; ++x) {
                position = (tile_y * 8u + y) * 64u + tile_x * 8u + x;
                bucket = phase[position];
                tile_positions[bucket * 1024u + counts[bucket]++] = position;
            }
        }
    }
    g_atkinson_rgbf32_tile_positions = [g_atkinson_rgbf32_device
        newBufferWithBytes:tile_positions length:sizeof(tile_positions)
        options:MTLResourceStorageModeShared];
    return g_atkinson_rgbf32_tile_positions != nil;
}

static int
sixel_atkinson_rgbf32_prepare_feedback_positions(void)
{
    /* Keep these sender offsets in the shader's accumulation order. */
    static int const offsets[][2] = {
        { 1, 0 }, { 2, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 }, { 0, 2 }
    };
    unsigned char const *phase;
    uint32_t feedback_positions[4096][2];
    uint32_t counts[4] = { 0 };
    uint32_t tile, x, y, position, bucket, tile_x, tile_y, tap;
    uint32_t entry, packed, scan;
    int sx, sy, direction;

    if (g_atkinson_rgbf32_feedback_positions != nil) return 1;
    phase = [g_atkinson_rgbf32_phase contents];
    /* Morton order keeps the collective's samples close. The 64-pixel
     * rank tile also repeats the sender phases and serpentine row parity. */
    for (tile = 0; tile < 64u; ++tile) {
        tile_x = (tile & 1u) | ((tile >> 1u) & 2u) | ((tile >> 2u) & 4u);
        tile_y = ((tile >> 1u) & 1u) | ((tile >> 2u) & 2u) |
                 ((tile >> 3u) & 4u);
        for (y = 0; y < 8u; ++y) {
            for (x = 0; x < 8u; ++x) {
                position = (tile_y * 8u + y) * 64u + tile_x * 8u + x;
                bucket = phase[position];
                entry = bucket * 1024u + counts[bucket]++;
                for (scan = 0; scan < 2u; ++scan) {
                    packed = position;
                    for (tap = 0;
                            tap < sizeof(offsets) / sizeof(*offsets); ++tap) {
                        sy = (int)(position / 64u) - offsets[tap][1];
                        direction = scan && (sy & 1) ? -1 : 1;
                        sx = (int)(position % 64u) -
                            direction * offsets[tap][0];
                        if (phase[((unsigned int)sy & 63u) * 64u +
                                  ((unsigned int)sx & 63u)] < bucket) {
                            packed |= 1u << (12u + tap);
                        }
                    }
                    feedback_positions[entry][scan] = packed;
                }
            }
        }
    }
    g_atkinson_rgbf32_feedback_positions = [g_atkinson_rgbf32_device
        newBufferWithBytes:feedback_positions length:sizeof(feedback_positions)
        options:MTLResourceStorageModeShared];
    return g_atkinson_rgbf32_feedback_positions != nil;
}

/* Source chunks identify an immutable lookup program. Retain the selected
 * pipelines for this call before permitting replacement of the cached pair. */
static int
sixel_atkinson_rgbf32_prepare(
    sixel_gpu_lookup_rgbf32_program_view_t const *program, int packed,
    id<MTLComputePipelineState> *pipeline,
    id<MTLComputePipelineState> *builder)
{
    NSMutableString *source;
    NSString *chunk;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    id<MTLComputePipelineState> compiled, build;
    NSError *error;
    char const *detail;
    size_t i;

    error = nil;
    *pipeline = nil;
    *builder = nil;
    (void)pthread_mutex_lock(&g_atkinson_rgbf32_lock);
    if (!sixel_atkinson_rgbf32_prepare_device()) goto end;
    if (program != NULL && program->tile_edge != 0 &&
            !sixel_atkinson_rgbf32_prepare_tile_positions()) goto end;
    if ((packed || (program != NULL && program->source_prefix != NULL)) &&
            !sixel_atkinson_rgbf32_prepare_feedback_positions()) goto end;
    if (program == NULL && g_atkinson_rgbf32_pipeline[packed] != nil) {
        *pipeline = [g_atkinson_rgbf32_pipeline[packed] retain];
        goto end;
    }
    if (program != NULL && program->tile_edge != 0 &&
            program->chunks == g_atkinson_rgbf32_tile_chunks[packed]) {
        *pipeline = [g_atkinson_rgbf32_tile_pipeline[packed] retain];
        goto end;
    }
    if (program != NULL && program->chunks == g_atkinson_rgbf32_lookup_chunks &&
            program->build_entry == g_atkinson_rgbf32_lookup_entry &&
            program->source_prefix == g_atkinson_rgbf32_lookup_prefix &&
            packed == g_atkinson_rgbf32_lookup_packed) {
        *pipeline = [g_atkinson_rgbf32_lookup_pipeline retain];
        *builder = [g_atkinson_rgbf32_lookup_builder retain];
        goto end;
    }

    source = [NSMutableString string];
    if (packed) {
        [source appendString:@"#define SIXEL_RGBF32_FEEDBACK_LOOKUP 1\n"
                              "#define SIXEL_RGBF32_FEEDBACK_RGB_ORDER 1\n"];
        [source appendString:@"#define ATKINSON_FP32_PACKED_PHASES 1\n"];
    }
    if (program != NULL) {
        [source appendString:@"#define ATKINSON_FP32_LOOKUP_PROGRAM 1\n"];
        if (program->source_prefix != NULL) {
            [source appendString:
                [NSString stringWithUTF8String:program->source_prefix]];
        }
        for (i = 0; i < program->chunk_count; ++i) {
            if (program->chunks[i] == NULL) goto end;
            chunk = [NSString stringWithUTF8String:program->chunks[i]];
            if (chunk == nil) goto end;
            [source appendString:chunk];
        }
    }
    for (i = 0; atkinson_rgbf32_source[i] != NULL; ++i) {
        [source appendString:
            [NSString stringWithUTF8String:atkinson_rgbf32_source[i]]];
    }
    options = [[[MTLCompileOptions alloc] init] autorelease];
    /* Keep separate FP32 operations and retain nonfinite checks.
     * The legacy property also works on SDKs before mathMode. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    library = [g_atkinson_rgbf32_device newLibraryWithSource:source
        options:options error:&error];
    function = [library
        newFunctionWithName:@"sixel_gpu_palette_rgbf32_atkinson"];
    compiled = function != nil ? [g_atkinson_rgbf32_device
        newComputePipelineStateWithFunction:function error:&error] : nil;
    [function release];
    build = nil;
    if (compiled != nil && program != NULL && program->build_entry != NULL) {
        function = [library newFunctionWithName:
            [NSString stringWithUTF8String:program->build_entry]];
        if (function != nil) {
            build = [g_atkinson_rgbf32_device
                newComputePipelineStateWithFunction:function error:&error];
        }
        [function release];
    }
    [library release];
    if (compiled == nil || (program != NULL &&
            program->build_entry != NULL && build == nil)) {
        [compiled release];
        goto end;
    }
    if (program == NULL) {
        g_atkinson_rgbf32_pipeline[packed] = compiled;
    } else if (program->tile_edge != 0) {
        [g_atkinson_rgbf32_tile_pipeline[packed] release];
        g_atkinson_rgbf32_tile_chunks[packed] = program->chunks;
        g_atkinson_rgbf32_tile_pipeline[packed] = compiled;
    } else {
        [g_atkinson_rgbf32_lookup_builder release];
        [g_atkinson_rgbf32_lookup_pipeline release];
        g_atkinson_rgbf32_lookup_chunks = program->chunks;
        g_atkinson_rgbf32_lookup_entry = program->build_entry;
        g_atkinson_rgbf32_lookup_prefix = program->source_prefix;
        g_atkinson_rgbf32_lookup_packed = packed;
        g_atkinson_rgbf32_lookup_pipeline = compiled;
        g_atkinson_rgbf32_lookup_builder = build;
    }
    *pipeline = [compiled retain];
    *builder = [build retain];

end:
    (void)pthread_mutex_unlock(&g_atkinson_rgbf32_lock);
    if (*pipeline == nil) {
        detail = [[error localizedDescription] UTF8String];
        sixel_helper_set_additional_message(detail != NULL ? detail :
            "gpu palette apply: Metal FP32 atkinson is unavailable.");
    }
    return *pipeline != nil;
}

static void
sixel_atkinson_rgbf32_precompile(
    sixel_gpu_lookup_rgbf32_program_view_t const *program, int cell)
{
    id<MTLComputePipelineState> pipeline, builder;

    @autoreleasepool {
        (void)sixel_atkinson_rgbf32_prepare(program, cell, &pipeline, &builder);
        [builder release];
        [pipeline release];
    }
}

void
sixel_atkinson_rgbf32_prepare_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *program)
{
    sixel_atkinson_rgbf32_precompile(program, 0);
}

void
sixel_atkinson_rgbf32_prepare_cell_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *program)
{
    sixel_atkinson_rgbf32_precompile(program, 1);
}

static id<MTLBuffer>
sixel_atkinson_rgbf32_lookup(float const *palette, unsigned int colors)
{
    float groups[SIXEL_PALETTE_MAX * 3];
    unsigned int padded, i, channel;

    /* The distance shader loads each channel for four colors together. */
    padded = (colors + 3u) & ~3u;
    for (i = 0; i < padded; ++i) {
        for (channel = 0; channel < 3; ++channel) {
            groups[(i / 4u) * 12u + channel * 4u + i % 4u] =
                i < colors ? palette[i * 3u + channel] : INFINITY;
        }
    }
    return [g_atkinson_rgbf32_device newBufferWithBytes:groups
        length:(size_t)padded * 3u * sizeof(float)
        options:MTLResourceStorageModeShared];
}

/* The caller holds the cell workspace lock for a cached generation.
 * Initialization rewrites every subsequently readable residual. */
static id<MTLBuffer>
sixel_atkinson_rgbf32_residual(id<MTLBuffer> *idle, size_t bytes)
{
    id<MTLBuffer> buffer;

    if (idle != NULL && [*idle length] >= bytes) {
        (void)[*idle setPurgeableState:MTLPurgeableStateNonVolatile];
        return [*idle retain];
    }
    buffer = [g_atkinson_rgbf32_device newBufferWithLength:bytes
        options:MTLResourceStorageModePrivate];
    if (idle != NULL && buffer != nil) {
        [*idle release];
        *idle = [buffer retain];
    }
    return buffer;
}

/* Bring the first bounded residual allocation onto the device while the
 * palette is constructed. The owning frame releases the lease on all exits. */
int
sixel_atkinson_rgbf32_prepare_residuals(int width, int height,
                                       size_t workspace_bytes)
{
#if __has_include(<Metal/MTLResidencySet.h>)
    size_t count, bytes;
    int ready;
    id<MTLDevice> device;
    id<MTLBuffer> a, b, table;

    if (@available(macOS 15.0, iOS 18.0, *)) {
        if (width < 1 || height < 1 || (size_t)width >
                (64u * 1024u * 1024u) / (24u * (size_t)height))
            return 0;
        count = (size_t)width * (size_t)height;
        bytes = count * 12u;
        ready = 0;
        (void)pthread_mutex_lock(&g_atkinson_rgbf32_cells_lock);
        if (g_atkinson_rgbf32_residency == nil &&
                ([g_atkinson_rgbf32_cells_a length] < bytes ||
                 [g_atkinson_rgbf32_cells_b length] < bytes)) {
            device = MTLCreateSystemDefaultDevice();
            a = [device newBufferWithLength:bytes
                options:MTLResourceStorageModePrivate];
            b = [device newBufferWithLength:bytes
                options:MTLResourceStorageModePrivate];
            table = nil;
            if (workspace_bytes != 0u &&
                    ([g_atkinson_rgbf32_cells_workspace length] <
                        workspace_bytes ||
                     [g_atkinson_rgbf32_cells_workspace storageMode] !=
                        MTLStorageModeShared)) {
                /* Reserve the table during palette work. The exact occupied
                 * planes and table contents are resolved during application. */
                table = [device newBufferWithLength:workspace_bytes
                    options:MTLResourceStorageModeShared];
            }
            if (a != nil && b != nil) {
                g_atkinson_rgbf32_residency =
                    sixel_gpu_metal_new_residency_set(device);
                if (g_atkinson_rgbf32_residency != nil) {
                    [g_atkinson_rgbf32_residency addAllocation:a];
                    [g_atkinson_rgbf32_residency addAllocation:b];
                    if (table != nil) {
                        [g_atkinson_rgbf32_residency addAllocation:table];
                        [g_atkinson_rgbf32_cells_workspace release];
                        g_atkinson_rgbf32_cells_workspace = [table retain];
                        g_atkinson_rgbf32_cells_key_chunks = NULL;
                    }
                    [g_atkinson_rgbf32_residency commit];
                    [g_atkinson_rgbf32_residency requestResidency];
                    [g_atkinson_rgbf32_cells_a release];
                    [g_atkinson_rgbf32_cells_b release];
                    g_atkinson_rgbf32_cells_a = [a retain];
                    g_atkinson_rgbf32_cells_b = [b retain];
                    ready = 1;
                }
            }
            [table release];
            [b release];
            [a release];
            [device release];
        }
        (void)pthread_mutex_unlock(&g_atkinson_rgbf32_cells_lock);
        return ready;
    }
#else
    (void)width;
    (void)height;
    (void)workspace_bytes;
#endif
    return 0;
}

void
sixel_atkinson_rgbf32_release_residuals(void)
{
#if __has_include(<Metal/MTLResidencySet.h>)
    if (@available(macOS 15.0, iOS 18.0, *)) {
        (void)pthread_mutex_lock(&g_atkinson_rgbf32_cells_lock);
        [g_atkinson_rgbf32_residency endResidency];
        [g_atkinson_rgbf32_residency release];
        g_atkinson_rgbf32_residency = nil;
        (void)pthread_mutex_unlock(&g_atkinson_rgbf32_cells_lock);
    }
#endif
}

static void
sixel_atkinson_rgbf32_record_phases(id<MTLComputeCommandEncoder> compute,
    sixel_atkinson_rgbf32_params_t *params, NSUInteger initial_lanes,
    NSUInteger group_width)
{
    NSUInteger pass, lanes, groups, phase_lanes;

    phase_lanes = (NSUInteger)params->tiles_x *
        ((params->height + 63u) / 64u) * 1024u;
    for (pass = 0; pass < 9; ++pass) {
        params->step = pass == 0 ? 8u : (uint32_t)(pass - 1u);
        lanes = pass == 0 ? initial_lanes : phase_lanes;
        groups = (lanes + group_width - 1u) / group_width;
        [compute setBytes:params length:sizeof(*params) atIndex:7];
        [compute dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(group_width, 1, 1)];
    }
}

/* Both callers record the same ordered palette builder passes. */
static int
sixel_atkinson_rgbf32_record_build(id<MTLCommandBuffer> command,
    id<MTLComputePipelineState> builder, id<MTLBuffer> palette,
    id<MTLBuffer> lookup,
    sixel_gpu_lookup_rgbf32_program_view_t const *program,
    uint32_t const counts[2])
{
    id<MTLComputeCommandEncoder> compute;
    sixel_gpu_lookup_rgbf32_build_pass_t const *build_pass;
    uint32_t stage;

    compute = [command computeCommandEncoder];
    if (compute == nil) return 0;
    [compute setComputePipelineState:builder];
    [compute setBuffer:palette offset:0 atIndex:0];
    [compute setBytes:counts length:2u * sizeof(*counts) atIndex:1];
    [compute setBuffer:lookup offset:0 atIndex:2];
    if (program->build_passes == NULL) {
        if (program->build_threads >
                [builder maxTotalThreadsPerThreadgroup]) {
            [compute endEncoding];
            return 0;
        }
        [compute dispatchThreadgroups:
            MTLSizeMake(program->build_groups, 1, 1)
            threadsPerThreadgroup:
                MTLSizeMake(program->build_threads, 1, 1)];
    } else {
        [compute setBytes:program->configuration
                   length:program->configuration_size atIndex:3];
        for (stage = 0; stage < program->build_pass_count; ++stage) {
            build_pass = &program->build_passes[stage];
            if (build_pass->groups == 0u) continue;
            if (build_pass->threads == 0u || build_pass->threads >
                    [builder maxTotalThreadsPerThreadgroup]) {
                [compute endEncoding];
                return 0;
            }
            [compute setBytes:&stage length:sizeof(stage) atIndex:4];
            [compute dispatchThreadgroups:
                MTLSizeMake(build_pass->groups, 1, 1)
                threadsPerThreadgroup:
                    MTLSizeMake(build_pass->threads, 1, 1)];
        }
    }
    [compute endEncoding];
    return 1;
}

/* The retained owner serializes this scratch until the command completes.
 * It supplies shared output planes and appends the comparison dispatch. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_atkinson_metal_float32_record_retained(
    sixel_metal_float32_diffusion_record_t const *r,
    sixel_metal_float32_diffusion_scratch_t *scratch)
{
    id<MTLComputePipelineState> pipeline, builder;
    id<MTLComputeCommandEncoder> compute;
    id<MTLBuffer> a, b, lookup;
    sixel_atkinson_rgbf32_params_t params;
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    uint32_t counts[2];
    size_t pixels, bytes;
    float deadzone;
    SIXELSTATUS status;
    NSUInteger initial_lanes, group_width;
    int cache, tiled;

    program = r->lookup;
    tiled = program != NULL && program->tile_edge != 0u;
    if (!sixel_atkinson_rgbf32_prepare(program, 1, &pipeline, &builder))
        return SIXEL_FEATURE_ERROR;
    pixels = (size_t)r->width * r->height;
    bytes = pixels * 3u * sizeof(float);
    cache = bytes <= 32u * 1024u * 1024u;
    a = sixel_atkinson_rgbf32_residual(cache ? &scratch->a : NULL, bytes);
    b = sixel_atkinson_rgbf32_residual(cache ? &scratch->b : NULL, bytes);
    lookup = r->lookup_workspace != nil ? [r->lookup_workspace retain]
        : program == NULL
        ? sixel_atkinson_rgbf32_lookup([r->palette contents], r->colors)
        : tiled ? nil : sixel_atkinson_rgbf32_residual(&scratch->workspace,
            program->workspace_size);
    status = SIXEL_BAD_ALLOCATION;
    if (a == nil || b == nil || (!tiled && lookup == nil))
        goto end;
    status = SIXEL_FEATURE_ERROR;
    if (r->command.device != g_atkinson_rgbf32_device ||
            (program != NULL && !tiled && builder == nil &&
             r->lookup_workspace == nil))
        goto end;

    counts[0] = (uint32_t)pixels;
    counts[1] = r->colors;
    if (builder != nil && r->lookup_workspace == nil &&
            !sixel_atkinson_rgbf32_record_build(r->command,
                builder, r->palette, lookup, program, counts))
        goto end;

    initial_lanes = pixels;
    group_width = pipeline.threadExecutionWidth * 4u;
    if (tiled) {
        /* The tile collective needs four complete SIMD groups per dispatch. */
        if (!sixel_gpu_metal_blockcull_width(group_width / 4u) ||
                group_width > pipeline.maxTotalThreadsPerThreadgroup)
            goto end;
        if (r->colors > 32u)
            initial_lanes = ((r->width + 7u) / 8u) *
                (NSUInteger)((r->height + 3u) / 4u) * 32u;
    }

    deadzone = (float)(r->options.diffusion_deadzone / 255.0);
    params = (sixel_atkinson_rgbf32_params_t){
        r->width, r->height, r->colors, r->scan == SIXEL_SCAN_SERPENTINE,
        0, (r->width + 63u) / 64u, (uint32_t)r->options.clamp_policy,
        (uint32_t)pixels, (float)(r->options.clamp_threshold - 1.0),
        deadzone * deadzone, (uint32_t)pixels, r->queries != nil
    };
    compute = [r->command computeCommandEncoder];
    if (compute == nil) goto end;
    [compute setComputePipelineState:pipeline];
    [compute setBuffer:r->pixels offset:0 atIndex:0];
    [compute setBuffer:r->palette offset:0 atIndex:1];
    [compute setBuffer:a offset:0 atIndex:2];
    [compute setBuffer:b offset:0 atIndex:3];
    [compute setBuffer:r->indexes offset:0 atIndex:4];
    [compute setBuffer:g_atkinson_rgbf32_phase offset:0 atIndex:5];
    [compute setBuffer:g_atkinson_rgbf32_feedback_positions
                  offset:0 atIndex:6];
    [compute setBuffer:r->failure offset:0 atIndex:8];
    if (tiled) {
        [compute setBuffer:r->pixels offset:0 atIndex:10];
    } else {
        [compute setBuffer:lookup offset:0 atIndex:10];
        [compute setBuffer:r->pixels offset:0 atIndex:11];
        [compute setBuffer:r->indexes offset:0 atIndex:12];
        if (program != NULL && program->configuration != NULL)
            [compute setBytes:program->configuration
                       length:program->configuration_size atIndex:13];
    }
    [compute setBuffer:r->queries != nil ? r->queries : r->pixels
                  offset:0 atIndex:14];
    sixel_atkinson_rgbf32_record_phases(compute, &params, initial_lanes,
        group_width);
    [compute endEncoding];
    sixel_trace_topic_message("palette_resident",
        "LSXMETALRECORD1|precision=float32|dither=atkinson|lookup=%s|phases=8",
        program == NULL ? "none" : program->logical_name);
    status = SIXEL_OK;
end:
    [lookup release];
    [b release];
    [a release];
    [builder release];
    [pipeline release];
    return status;
}

/* Encode both cycles in one command buffer. Serial dispatches publish each
 * phase's residuals before another phase reads the updated generation. */
static SIXELSTATUS
sixel_atkinson_rgbf32_run(sixel_gpu_atkinson_rgbf32_request_t const *r,
    sixel_index_t *dest, sixel_atkinson_rgbf32_params_t *params, size_t count,
    int cell, void *metal_input, int scratch)
{
    id<MTLBuffer> pixels, borrowed, upload, palette, result, positions;
    id<MTLBuffer> direct, a, b, invalid, lookup;
    id<MTLComputePipelineState> pipeline, builder;
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    uint32_t counts[2];
    uint64_t submitted;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger group_width, initial_lanes;
    size_t bytes, borrowed_bytes, palette_bytes, direct_bytes;
    SIXELSTATUS status;
    int tiled, rebuild, trace_wait, cache_scratch;

    program = r->lookup_program;
    if (!sixel_atkinson_rgbf32_prepare(program, cell, &pipeline, &builder)) {
        return SIXEL_FEATURE_ERROR;
    }
    tiled = program != NULL && program->tile_edge != 0;
    if (cell) (void)pthread_mutex_lock(&g_atkinson_rgbf32_cells_lock);
    bytes = count * 3u * sizeof(float);
    palette_bytes = (size_t)r->ncolors * 3u * sizeof(float);
    borrowed_bytes = 0;
    borrowed = (id<MTLBuffer>)metal_input;
    if (borrowed != nil && [borrowed device] == g_atkinson_rgbf32_device &&
            [borrowed contents] == r->pixels && [borrowed length] >= bytes) {
        [borrowed retain];
        borrowed_bytes = bytes;
    } else {
        borrowed = tiled || cell
            ? sixel_gpu_metal_borrow_pages(g_atkinson_rgbf32_device,
                r->pixels, bytes, 3u * sizeof(float), &borrowed_bytes)
            : nil;
    }
    upload = borrowed_bytes < bytes ? [g_atkinson_rgbf32_device
        newBufferWithBytes:(unsigned char const *)r->pixels + borrowed_bytes
        length:bytes - borrowed_bytes options:MTLResourceStorageModeShared]
        : nil;
    pixels = borrowed == nil ? upload : borrowed;
    params->source_tail = borrowed != nil && upload != nil
        ? (uint32_t)(borrowed_bytes / (3u * sizeof(float))) : (uint32_t)count;
    palette = [g_atkinson_rgbf32_device newBufferWithBytes:r->palette
        length:palette_bytes
        options:MTLResourceStorageModeShared];
    /* Borrow complete pages of private encoder scratch. */
    direct_bytes = 0;
    direct = cell && scratch ? sixel_gpu_metal_borrow_pages(
        g_atkinson_rgbf32_device, dest, count, sizeof(*dest),
        &direct_bytes) : nil;
    result = direct_bytes < count ? [g_atkinson_rgbf32_device
        newBufferWithLength:count - direct_bytes
        options:MTLResourceStorageModeShared] : nil;
    params->index_tail = (uint32_t)direct_bytes;
    /* Bound cached state to two 32 MiB planes per dither. An idle
     * allocation can be reclaimed by the driver under memory pressure. */
    cache_scratch = cell && bytes <= (32u * 1024u * 1024u);
    a = sixel_atkinson_rgbf32_residual(
        cache_scratch ? &g_atkinson_rgbf32_cells_a : NULL, bytes);
    b = sixel_atkinson_rgbf32_residual(
        cache_scratch ? &g_atkinson_rgbf32_cells_b : NULL, bytes);
    invalid = [g_atkinson_rgbf32_device newBufferWithLength:sizeof(uint32_t)
        options:MTLResourceStorageModeShared];
    rebuild = builder != nil;
    counts[0] = (uint32_t)count;
    counts[1] = params->colors;
    if (cell) {
        rebuild = program->chunks != g_atkinson_rgbf32_cells_key_chunks ||
            program->source_prefix != g_atkinson_rgbf32_cells_key_prefix ||
            program->workspace_size != g_atkinson_rgbf32_cells_key_size ||
            memcmp(counts, g_atkinson_rgbf32_cells_key_counts,
                   sizeof(counts)) ||
            memcmp(r->palette, g_atkinson_rgbf32_cells_key_palette,
                   palette_bytes);
        if (rebuild) g_atkinson_rgbf32_cells_key_chunks = NULL;
        if ([g_atkinson_rgbf32_cells_workspace length] <
                program->workspace_size ||
                [g_atkinson_rgbf32_cells_workspace storageMode] !=
                    (program->build_passes == NULL ? MTLStorageModePrivate
                                                   : MTLStorageModeShared)) {
            rebuild = 1;
            g_atkinson_rgbf32_cells_key_chunks = NULL;
            [g_atkinson_rgbf32_cells_workspace release];
            g_atkinson_rgbf32_cells_workspace = [g_atkinson_rgbf32_device
                newBufferWithLength:program->workspace_size
                options:program->build_passes == NULL
                    ? MTLResourceStorageModePrivate
                    : MTLResourceStorageModeShared];
        }
        lookup = [g_atkinson_rgbf32_cells_workspace retain];
    } else {
        lookup = program == NULL
            ? sixel_atkinson_rgbf32_lookup(r->palette, params->colors)
            : tiled ? nil : [g_atkinson_rgbf32_device
                newBufferWithLength:program->workspace_size
                options:MTLResourceStorageModePrivate];
    }
    status = SIXEL_BAD_ALLOCATION;
    if (pixels == nil || palette == nil || invalid == nil ||
            (direct_bytes < count && result == nil) ||
            (!tiled && lookup == nil) ||
            (borrowed_bytes < bytes && upload == nil) ||
            a == nil || b == nil) {
        goto end;
    }
    *(uint32_t *)[invalid contents] = 0;
    status = SIXEL_FEATURE_ERROR;
    command = [g_atkinson_rgbf32_queue commandBuffer];
    if (rebuild && !sixel_atkinson_rgbf32_record_build(command, builder,
            palette, lookup, program, counts))
        goto end;
    group_width = [pipeline threadExecutionWidth] * 4u;
    if (tiled && (!sixel_gpu_metal_blockcull_width(group_width / 4u) ||
                  [pipeline maxTotalThreadsPerThreadgroup] < group_width)) {
        sixel_helper_set_additional_message(
            "gpu palette apply: Metal FP32 atkinson tile dispatch "
            "unavailable.");
        goto end;
    }
    initial_lanes = count;
    positions = cell || (program != NULL && program->source_prefix != NULL)
        ? g_atkinson_rgbf32_feedback_positions : g_atkinson_rgbf32_positions;
    if (tiled && params->colors > 32u) {
        positions = g_atkinson_rgbf32_tile_positions;
        initial_lanes = ((params->width + 7u) / 8u) *
            (NSUInteger)((params->height + 3u) / 4u) * 32u;
    }
    /* A serial encoder orders the phases and retains invariant bindings.
     * Only the pass parameters change between dispatches. */
    compute = [command computeCommandEncoder];
    if (compute == nil) goto end;
    [compute setComputePipelineState:pipeline];
    [compute setBuffer:pixels offset:0 atIndex:0];
    [compute setBuffer:palette offset:0 atIndex:1];
    [compute setBuffer:a offset:0 atIndex:2];
    [compute setBuffer:b offset:0 atIndex:3];
    [compute setBuffer:direct == nil ? result : direct
                offset:0 atIndex:4];
    [compute setBuffer:g_atkinson_rgbf32_phase offset:0 atIndex:5];
    [compute setBuffer:positions offset:0 atIndex:6];
    [compute setBuffer:invalid offset:0 atIndex:8];
    [compute setBuffer:pixels offset:0 atIndex:14];
    if (tiled) {
        [compute setBuffer:upload == nil ? pixels : upload
                    offset:0 atIndex:10];
    } else {
        [compute setBuffer:lookup offset:0 atIndex:10];
        if (cell) {
            [compute setBuffer:upload == nil ? pixels : upload
                        offset:0 atIndex:11];
            [compute setBuffer:result == nil ? direct : result
                        offset:0 atIndex:12];
            if (program->configuration != NULL) {
                [compute setBytes:program->configuration
                           length:program->configuration_size atIndex:13];
            }
        }
    }
    sixel_atkinson_rgbf32_record_phases(compute, params, initial_lanes,
        group_width);
    [compute endEncoding];
    trace_wait = cell && sixel_trace_topic_is_enabled("gpu_wait");
    submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0u;
    [command commit];
    [command waitUntilCompleted];
    if (trace_wait) {
        sixel_gpu_metal_trace_wait(command, "atkinson.float32", submitted,
                                   sixel_gpu_metal_host_tick());
    }
    if ([command status] != MTLCommandBufferStatusCompleted) {
        sixel_helper_set_additional_message(
            "gpu palette apply: Metal FP32 atkinson command failed.");
        goto end;
    }
    if (*(uint32_t *)[invalid contents] != 0) {
        status = SIXEL_BAD_INPUT;
        sixel_helper_set_additional_message("Diffusion: nonfinite sample.");
        goto end;
    }
    if (cell && rebuild) {
        g_atkinson_rgbf32_cells_key_chunks = program->chunks;
        g_atkinson_rgbf32_cells_key_prefix = program->source_prefix;
        g_atkinson_rgbf32_cells_key_size = program->workspace_size;
        memcpy(g_atkinson_rgbf32_cells_key_counts, counts, sizeof(counts));
        memcpy(g_atkinson_rgbf32_cells_key_palette, r->palette, palette_bytes);
    }
    if (direct_bytes < count) {
        memcpy(dest + direct_bytes, [result contents], count - direct_bytes);
    }
    if (sixel_trace_topic_is_enabled("gpu_contract")) {
        fprintf(stderr, "LSXGPU2|consumer=palette-apply|"
            "kernel=sixel_gpu_palette_rgbf32_atkinson|pixels=%" SIXEL_PRI_SIZE
            "|phases=8|scan=%s|lookup=%s", SIXEL_PRINTF_SIZE(count),
            params->serpentine ? "serpentine" : "raster",
            program == NULL ? "none" : program->logical_name);
        if (cell) {
            fprintf(stderr, "|rebuild=%d|upload_bytes=%" SIXEL_PRI_SIZE,
                rebuild, SIXEL_PRINTF_SIZE(bytes - borrowed_bytes));
        }
        fputc('\n', stderr);
    }
    status = SIXEL_OK;

end:
    [builder release];
    [pipeline release];
    [lookup release];
    [invalid release];
    if (cache_scratch) {
        (void)[a setPurgeableState:MTLPurgeableStateVolatile];
        (void)[b setPurgeableState:MTLPurgeableStateVolatile];
    }
    [b release];
    [a release];
    [result release];
    [direct release];
    [palette release];
    [upload release];
    [borrowed release];
    if (cell) (void)pthread_mutex_unlock(&g_atkinson_rgbf32_cells_lock);
    return status;
}

static SIXELSTATUS
sixel_atkinson_rgbf32_apply_to(sixel_gpu_atkinson_rgbf32_request_t const *r,
    int cell, void *metal_input, int scratch, sixel_index_t *dest)
{
    sixel_atkinson_rgbf32_params_t params;
    size_t count, i;
    int clamp;
    float deadzone;

    if (r == NULL || dest == NULL || r->pixels == NULL || r->palette == NULL ||
            r->options == NULL || r->width <= 0 || r->height <= 0 ||
            r->ncolors <= 0 || r->ncolors > SIXEL_PALETTE_MAX ||
            (r->scan != SIXEL_SCAN_RASTER &&
                r->scan != SIXEL_SCAN_SERPENTINE) ||
            (size_t)r->width > SIZE_MAX / (3u * sizeof(float)) /
                (size_t)r->height ||
            (uint32_t)r->width > UINT32_MAX / (uint32_t)r->height) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (cell && (r->lookup_program == NULL || r->lookup_program->tile_edge))
        return SIXEL_BAD_ARGUMENT;
    if (r->lookup_program != NULL &&
            (r->lookup_program->logical_name == NULL ||
             r->lookup_program->chunks == NULL ||
             r->lookup_program->chunk_count == 0 ||
             (r->lookup_program->tile_edge == 0 &&
              (r->lookup_program->workspace_size == 0 ||
               r->lookup_program->build_entry == NULL ||
               (r->lookup_program->build_passes == NULL &&
                (r->lookup_program->build_groups == 0 ||
                 r->lookup_program->build_threads == 0)))) ||
             (r->lookup_program->tile_edge != 0 &&
              (r->lookup_program->tile_edge != 8u ||
               r->lookup_program->build_entry != NULL)))) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (r->lookup_program != NULL && r->lookup_program->build_passes != NULL &&
            (!cell || r->lookup_program->build_pass_count == 0 ||
             r->lookup_program->configuration == NULL ||
             r->lookup_program->configuration_size == 0 ||
             r->lookup_program->configuration_size > 4096u)) {
        return SIXEL_BAD_ARGUMENT;
    }
    clamp = r->options->clamp_policy;
    if (clamp < SIXEL_DITHER_CLAMP_AUTO || clamp > SIXEL_DITHER_CLAMP_NONE ||
            !isfinite(r->options->clamp_threshold) ||
            r->options->clamp_threshold < 1.0 ||
            r->options->clamp_threshold > 16.0) {
        return SIXEL_BAD_ARGUMENT;
    }
    for (i = 0; i < (size_t)r->ncolors * 3u; ++i) {
        if (!isfinite(r->palette[i])) {
            return SIXEL_BAD_INPUT;
        }
    }
    count = (size_t)r->width * (size_t)r->height;
    params.capture_query = 0;
    params.width = (uint32_t)r->width;
    params.height = (uint32_t)r->height;
    params.colors = (uint32_t)r->ncolors;
    params.serpentine = r->scan == SIXEL_SCAN_SERPENTINE;
    params.tiles_x = (params.width + 63u) / 64u;
    params.clamp_policy = (uint32_t)clamp;
    params.margin = (float)(r->options->clamp_threshold - 1.0);
    deadzone = (float)(r->options->diffusion_deadzone / 255.0);
    params.deadzone_squared = deadzone * deadzone;
    @autoreleasepool {
        return sixel_atkinson_rgbf32_run(r, dest, &params, count,
                                     cell, metal_input, scratch);
    }
}

static SIXELSTATUS
sixel_atkinson_rgbf32_apply(sixel_gpu_atkinson_dither_rgbf32_interface_t *self,
    sixel_gpu_atkinson_rgbf32_request_t const *r, sixel_index_t *dest)
{
    (void)self;
    return sixel_atkinson_rgbf32_apply_to(r, 0, NULL, 0, dest);
}

static SIXELSTATUS
sixel_atkinson_rgbf32_apply_cells(
    sixel_gpu_atkinson_dither_rgbf32_interface_t *self,
    sixel_gpu_atkinson_rgbf32_request_t const *r, void *metal_input,
    int scratch, sixel_index_t *dest)
{
    (void)self;
    return sixel_atkinson_rgbf32_apply_to(r, 1, metal_input, scratch, dest);
}

static void
sixel_atkinson_rgbf32_ref(sixel_gpu_atkinson_dither_rgbf32_interface_t *self)
{
    (void)self;
}

/* The device context retains the completed cell table. */
static sixel_gpu_atkinson_dither_rgbf32_vtbl_t const
sixel_atkinson_rgbf32_vtbl = {
    sixel_atkinson_rgbf32_ref,
    sixel_atkinson_rgbf32_ref,
    sixel_atkinson_rgbf32_apply,
    sixel_atkinson_rgbf32_apply_cells
};

static sixel_gpu_atkinson_dither_rgbf32_interface_t
sixel_atkinson_rgbf32_singleton = {
    &sixel_atkinson_rgbf32_vtbl
};

SIXELSTATUS
sixel_dither_policy_atkinson_metal_float32_new(sixel_allocator_t *allocator,
                                        void **result)
{
    if (allocator == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = &sixel_atkinson_rgbf32_singleton;
    return SIXEL_OK;
}

#endif /* HAVE_METAL */
