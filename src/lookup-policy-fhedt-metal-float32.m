/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <dispatch/dispatch.h>

#include <float.h>
#include <math.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bluenoise_64x64.h"
#include "compat_stub.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "lookup-policy-fhedt-metal-float32-record.h"
#include "lookup-policy-fhedt-metal-float32.h"

enum { fhedt_f32_repair_limit = 4096 };

typedef struct fhedt_f32_params {
    uint32_t colors, pixels, input_tail, output_tail, axis, dist2;
    uint32_t planes;
    uint32_t mode, width, phase_x, phase_y, channel_rgb;
    uint32_t gradient_width, gradient_height, gradient_size;
    float strength;
} fhedt_f32_params_t;

static pthread_mutex_t fhedt_f32_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> fhedt_f32_device;
static id<MTLCommandQueue> fhedt_f32_queue;
static id<MTLComputePipelineState> fhedt_f32_pipelines[3][2][4][7];
static id<MTLBuffer> fhedt_f32_grid_a, fhedt_f32_grid_b, fhedt_f32_table;
static id<MTLBuffer> fhedt_f32_input, fhedt_f32_output, fhedt_f32_repairs;
static id<MTLBuffer> fhedt_f32_noise, fhedt_f32_gradient;
static id<MTLBuffer> fhedt_f32_exterior_cells;
static unsigned char fhedt_f32_cached_seeds[3 * SIXEL_PALETTE_MAX];
static int fhedt_f32_cached_colors, fhedt_f32_cached_resolution;
static int fhedt_f32_cached_refine;
static pthread_mutex_t fhedt_f32_oklab_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLComputePipelineState> fhedt_f32_oklab_seeds;
static id<MTLComputePipelineState> fhedt_f32_oklab_builder;
static int fhedt_f32_workspace;

static char const *const fhedt_f32_source[] = {
#include <generated-metal/lookup-policy-fhedt-metal-float32-shader.inc.h>
    NULL
};

void
sixel_lookup_fhedt_metal_float32_workspace(
    int space, sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    static char const *const source[] = {
        "#define SIXEL_FHEDT_OKLAB_DELTA 1\n",
#include <generated-metal/lookup-policy-fhedt-metal-float32-shader.inc.h>
    };
    memset(view, 0, sizeof(*view));
    view->logical_name = "fhedt";
    switch (space) {
    case SIXEL_COLORSPACE_LAB_D65:
        view->source_prefix = "#define SIXEL_FHEDT_NATIVE_GRID 1\n"
            "#define SIXEL_FHEDT_CHROMA_MIN -1.5f\n"
            "#define SIXEL_FHEDT_CHROMA_SPAN 3.0f\n"
            "#define SIXEL_FHEDT_LUMA_WEIGHT 9u\n";
        break;
    case SIXEL_COLORSPACE_DIN99D:
        view->source_prefix = "#define SIXEL_FHEDT_NATIVE_GRID 1\n"
            "#define SIXEL_FHEDT_CHROMA_MIN -1.0f\n"
            "#define SIXEL_FHEDT_CHROMA_SPAN 2.0f\n"
            "#define SIXEL_FHEDT_LUMA_WEIGHT 4u\n";
        break;
    case SIXEL_COLORSPACE_SRGB_LINEAR:
        view->source_prefix = "#define SIXEL_FHEDT_NATIVE_GRID 1\n"
            "#define SIXEL_FHEDT_CHROMA_MIN 0.0f\n"
            "#define SIXEL_FHEDT_CHROMA_SPAN 1.0f\n"
            "#define SIXEL_FHEDT_LUMA_WEIGHT 1u\n";
        break;
    default:
        view->source_prefix = "#define SIXEL_OKLAB_WORKSPACE 1\n";
        break;
    }
    view->chunks = source;
    view->chunk_count = sizeof(source) / sizeof(*source);
    view->workspace_size = 64U * 64U * 64U + 5U * SIXEL_PALETTE_MAX + 4U;
    view->build_entry = "fhedt_oklab_build";
    view->build_threads = 128U;
    view->build_groups = 64U * 64U * 64U / 128U;
}

/* The caller serializes use of its workspace through command completion. */
SIXELSTATUS
sixel_lookup_fhedt_metal_float32_record_workspace(
    id<MTLCommandBuffer> command, id<MTLBuffer> palette, uint32_t colors,
    id<MTLBuffer> failure, id<MTLBuffer> *workspace, int space)
{
    sixel_gpu_lookup_rgbf32_program_view_t view;
    id<MTLDevice> device;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    id<MTLComputePipelineState> seeds, builder;
    id<MTLComputeCommandEncoder> compute;
    NSMutableString *source;
    MTLCompileOptions *options;
    uint32_t counts[2];
    size_t i;

    sixel_lookup_fhedt_metal_float32_workspace(space, &view);
    device = command.device;
    if (device == nil) return SIXEL_RUNTIME_ERROR;
    if ([*workspace device] != device) {
        [*workspace release];
        *workspace = [device newBufferWithLength:view.workspace_size
            options:MTLResourceStorageModePrivate];
        if (*workspace == nil) return SIXEL_BAD_ALLOCATION;
    }

    (void)pthread_mutex_lock(&fhedt_f32_oklab_lock);
    if (fhedt_f32_oklab_builder.device != device ||
            fhedt_f32_workspace != space) {
        source = [NSMutableString stringWithUTF8String:view.source_prefix];
        for (i = 0; i < view.chunk_count; ++i)
            [source appendString:
                [NSString stringWithUTF8String:view.chunks[i]]];
        options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        options.fastMathEnabled = NO;
#pragma clang diagnostic pop
        library = [device newLibraryWithSource:source options:options
            error:NULL];
        [options release];
        function = [library newFunctionWithName:@"fhedt_oklab_seeds"];
        seeds = function == nil ? nil :
            [device newComputePipelineStateWithFunction:function error:NULL];
        [function release];
        function = [library newFunctionWithName:
            [NSString stringWithUTF8String:view.build_entry]];
        builder = function == nil ? nil :
            [device newComputePipelineStateWithFunction:function error:NULL];
        [function release];
        [library release];
        [fhedt_f32_oklab_seeds release];
        [fhedt_f32_oklab_builder release];
        fhedt_f32_oklab_seeds = seeds;
        fhedt_f32_oklab_builder = builder;
        fhedt_f32_workspace = space;
        if (seeds == nil) {
            [builder release];
            fhedt_f32_oklab_builder = nil;
        }
    }
    seeds = [fhedt_f32_oklab_seeds retain];
    builder = [fhedt_f32_oklab_builder retain];
    (void)pthread_mutex_unlock(&fhedt_f32_oklab_lock);
    compute = builder != nil &&
        view.build_threads <= builder.maxTotalThreadsPerThreadgroup
        ? [command computeCommandEncoder] : nil;
    if (compute != nil) {
        counts[0] = 0;
        counts[1] = colors;
        [compute setBuffer:palette offset:0 atIndex:0];
        [compute setBytes:counts length:sizeof(counts) atIndex:1];
        [compute setBuffer:*workspace offset:0 atIndex:2];
        [compute setBuffer:*workspace offset:view.workspace_size -
            SIXEL_PALETTE_MAX * sizeof(uint32_t) atIndex:3];
        [compute setBuffer:failure offset:0 atIndex:9];
        [compute setComputePipelineState:seeds];
        [compute dispatchThreads:MTLSizeMake(colors, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(seeds.threadExecutionWidth,
                                             1, 1)];
        [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
        [compute setComputePipelineState:builder];
        [compute dispatchThreadgroups:MTLSizeMake(view.build_groups, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(view.build_threads, 1, 1)];
        [compute endEncoding];
    }
    [builder release];
    [seeds release];
    return compute == nil ? SIXEL_FEATURE_ERROR : SIXEL_OK;
}

/* Pointer identity distinguishes compiled grid geometry in the solver. */
#define FHEDT_FEEDBACK_CHUNKS(r, f, s) \
    "#define FHEDT_FEEDBACK 1\n#define R " #r "\n#define REFINE " #f "\n" \
    "#define FHEDT_SPARSE_XY " #s "\n"
static char const *const fhedt_f32_feedback_prefix[3][2] = {
    { FHEDT_FEEDBACK_CHUNKS(64, 0, 0), FHEDT_FEEDBACK_CHUNKS(64, 1, 0) },
    { FHEDT_FEEDBACK_CHUNKS(128, 0, 0), FHEDT_FEEDBACK_CHUNKS(128, 1, 0) },
    { FHEDT_FEEDBACK_CHUNKS(256, 0, 1), FHEDT_FEEDBACK_CHUNKS(256, 1, 1) }
};
static char const *const fhedt_f32_small_feedback_prefix[2] = {
    FHEDT_FEEDBACK_CHUNKS(256, 0, 0), FHEDT_FEEDBACK_CHUNKS(256, 1, 0)
};
#undef FHEDT_FEEDBACK_CHUNKS

static int
fhedt_f32_seed_order(void const *left, void const *right)
{
    uint32_t a, b;

    a = *(uint32_t const *)left;
    b = *(uint32_t const *)right;
    return (a > b) - (a < b);
}

static size_t
fhedt_f32_feedback_workspace(unsigned int side, unsigned int planes,
    int refine, int packed_boundary, int sparse_xy)
{
    size_t area, grid, xy, compact, labels, boundary;

    area = (size_t)side * side;
    grid = area * side;
    xy = area * planes * sizeof(uint32_t);
    compact = refine && side < 256U ? grid * sizeof(uint16_t) : 0U;
    if (!sparse_xy && xy > compact) compact = xy;
    labels = refine && side < 256U ? grid * sizeof(uint32_t) : grid;
    boundary = packed_boundary ? grid / 4U : 0U;
    return xy + compact + labels + boundary +
        6U * 20U * 20U * (sizeof(uint16_t) + SIXEL_PALETTE_MAX);
}

size_t
sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(int resolution,
    int refine, int colors)
{
    /* Prepare only the large sparse builders that benefit from residency. */
    if (resolution != 256 || colors <= 32 || colors > SIXEL_PALETTE_MAX)
        return 0U;
    return fhedt_f32_feedback_workspace(256U, (unsigned int)colors,
        refine, refine && colors >= 128, 1);
}

SIXELSTATUS
sixel_lookup_fhedt_metal_float32_feedback(float const *palette, int colors,
    int resolution, int refine, int dist2,
    sixel_fhedt_feedback_program_t *feedback,
    sixel_gpu_lookup_rgbf32_program_view_t *view)
{
    sixel_fhedt_feedback_configuration_t *config;
    uint32_t ordered[SIXEL_PALETTE_MAX];
    unsigned int lanes[7], threads, p, side, area, grid;
    int c, d, z, previous, sparse_xy;
    float value;

    if ((resolution != 64 && resolution != 128 && resolution != 256) ||
            (refine != 0 && refine != 1) || (dist2 != 0 && dist2 != 1))
        return SIXEL_BAD_ARGUMENT;
    memset(view, 0, sizeof(*view));
    view->logical_name = "fhedt";
    view->chunks = fhedt_f32_source;
    view->chunk_count = sizeof(fhedt_f32_source) / sizeof(*fhedt_f32_source)
        - 1U;
    /* Small R256 palettes measured lower first application with the
     * separate passes. Their extra scratch is limited to a few Z planes. */
    sparse_xy = resolution == 256 && colors > 32;
    view->source_prefix = resolution == 256 && !sparse_xy
        ? fhedt_f32_small_feedback_prefix[refine]
        : fhedt_f32_feedback_prefix[resolution == 64 ? 0 :
            resolution == 128 ? 1 : 2][refine];
    view->build_entry = "fhedt_f32_feedback_build";
    view->build_pass_count = 7U;
    if (palette == NULL) return SIXEL_OK; /* Pipeline precompilation. */
    if (colors < 1 || colors > SIXEL_PALETTE_MAX) return SIXEL_BAD_ARGUMENT;
    memset(feedback, 0, sizeof(*feedback));
    config = &feedback->configuration;
    config->dist2 = (uint32_t)dist2;
    config->packed_boundary = refine && resolution == 256 && colors >= 128;
    for (c = 0; c < colors; ++c) {
        for (d = 0; d < 3; ++d) {
            value = palette[c * 3 + d];
            if (!isfinite(value) || value < 0.0f || value > 1.0f) {
                sixel_helper_set_additional_message(
                    "Metal FP32 FHEDT requires a unit-cube palette.");
                return SIXEL_FEATURE_ERROR;
            }
            config->seeds[c * 3 + d] =
                (unsigned char)((double)value * (resolution - 1) + 0.5);
        }
        ordered[c] = ((uint32_t)config->seeds[c * 3 + 2] << 24) |
                     ((uint32_t)config->seeds[c * 3 + 1] << 16) |
                     ((uint32_t)config->seeds[c * 3] << 8) |
                     (uint32_t)(255 - c);
        for (previous = c - 1; previous >= 0; --previous)
            if (memcmp(config->seeds + c * 3,
                    config->seeds + previous * 3, 3) == 0) break;
        config->next[c] = (int16_t)previous;
    }
    /* Each plane lists nonempty rows in ascending Y. Within a row the
     * original X tie selects smaller X, then the last duplicate label. */
    qsort(ordered, (size_t)colors, sizeof(*ordered), fhedt_f32_seed_order);
    previous = -1;
    for (c = 0; c < colors; ++c) {
        z = (int)(ordered[c] >> 24);
        if (z != previous) {
            config->plane_offsets[config->planes] = (uint16_t)c;
            config->z_to_plane[z] = (unsigned char)config->planes;
            config->plane_to_z[config->planes++] = (unsigned char)z;
            previous = z;
        }
        config->ordered_labels[c] = (unsigned char)(255U - (ordered[c] & 255U));
    }
    config->plane_offsets[config->planes] = (uint16_t)colors;
    side = (unsigned int)resolution;
    area = side * side;
    grid = area * side;
    lanes[0] = sparse_xy ? 0U : side * config->planes;
    lanes[1] = sparse_xy ? 0U : (unsigned int)colors;
    lanes[2] = sparse_xy ? 0U : area * config->planes;
    lanes[3] = side * config->planes;
    lanes[4] = area;
    lanes[5] = refine && side < 256U ? grid :
        config->packed_boundary ? grid / 4U : 0U;
    /* Six 20 by 20 faces in the feedback shader's dyadic shell. */
    lanes[6] = 6U * 20U * 20U;
    for (p = 0; p < view->build_pass_count; ++p) {
        threads = p == 0 || p == 2 || p == 5 ? 128U : 32U;
        feedback->passes[p].groups = (lanes[p] + threads - 1U) / threads;
        feedback->passes[p].threads = threads;
    }
    view->workspace_size = fhedt_f32_feedback_workspace(side, config->planes,
        refine, config->packed_boundary != 0U, sparse_xy);
    view->build_passes = feedback->passes;
    view->configuration = config;
    view->configuration_size = sparse_xy ? sizeof(*config) :
        offsetof(sixel_fhedt_feedback_configuration_t, ordered_labels);
    return SIXEL_OK;
}

static int
fhedt_f32_mode(int method)
{
    switch (method) {
    case SIXEL_DIFFUSE_NONE: return 0;
    case SIXEL_DIFFUSE_A_DITHER: return 1;
    case SIXEL_DIFFUSE_X_DITHER: return 2;
    case SIXEL_DIFFUSE_BLUENOISE_DITHER: return 3;
    default: return -1;
    }
}

static int
fhedt_f32_prepare(int resolution, int refine, int positional,
    id<MTLComputePipelineState> *pipelines, int report)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSArray *names;
    NSError *error;
    size_t i;
    volatile float probe, rounded_shift;

    if (pipelines[5] != nil && (!positional || pipelines[6] != nil)) return 1;
    if (fhedt_f32_device == nil)
        fhedt_f32_device = MTLCreateSystemDefaultDevice();
    if (fhedt_f32_queue == nil)
        fhedt_f32_queue = [fhedt_f32_device newCommandQueue];
    source = [NSMutableString stringWithFormat:@"#define R %d\n"
        "#define REFINE %d\n#define POSITIONAL %d\n", resolution, refine,
        positional];
    /* Match the host compiler's contraction of the CPU dither expression.
     * With separate operations the rounded product cancels exactly. */
    probe = 0.2f;
    rounded_shift = probe * (32.0f / 255.0f);
    if (-rounded_shift + probe * (32.0f / 255.0f) != 0.0f)
        [source appendString:@"#define FUSED_QUERY 1\n"];
    for (i = 0; fhedt_f32_source[i] != NULL; ++i)
        [source appendString:@(fhedt_f32_source[i])];
    options = [MTLCompileOptions new];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [fhedt_f32_device newLibraryWithSource:source
        options:options error:&error];
    [options release];
    names = @[@"fhedt_f32_clear_grid", @"fhedt_f32_seed_grid",
              @"fhedt_f32_sweep_x",
        @"fhedt_f32_sweep_axis", @"fhedt_f32_pack_grid",
        @"sixel_gpu_palette_rgbf32_fhedt", @"fhedt_f32_exterior_grid"];
    for (i = 0; i < [names count]; ++i) {
        if (i == 4 && (!refine || resolution == 256)) continue;
        if (i == 6 && !positional) continue;
        function = [library newFunctionWithName:names[i]];
        if (function != nil) {
            pipelines[i] = [fhedt_f32_device
                newComputePipelineStateWithFunction:function error:&error];
            [function release];
        }
        if (pipelines[i] == nil) break;
    }
    [library release];
    if (fhedt_f32_queue != nil && pipelines[5] != nil &&
            (!positional || pipelines[6] != nil)) return 1;
    for (i = 0; i < [names count]; ++i) {
        [pipelines[i] release];
        pipelines[i] = nil;
    }
    if (report)
        sixel_helper_set_additional_message(error == nil
            ? "GPU palette apply: Metal FP32 FHEDT unavailable."
            : [[error localizedDescription] UTF8String]);
    return 0;
}

/* Compile the exact grid shape while the loader is reading the image. */
void
sixel_lookup_policy_fhedt_metal_float32_prepare_async(int resolution,
    int refine, int method)
{
    static dispatch_once_t submitted[3][2][4];
    int index, positional;

    if ((resolution != 64 && resolution != 128 && resolution != 256) ||
            (refine != 0 && refine != 1)) return;
    index = resolution == 64 ? 0 : resolution == 128 ? 1 : 2;
    positional = fhedt_f32_mode(method);
    if (positional < 0) return;
    dispatch_once(&submitted[index][refine][positional], ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    (void)pthread_mutex_lock(&fhedt_f32_lock);
                    (void)fhedt_f32_prepare(resolution, refine, positional,
                        fhedt_f32_pipelines[index][refine][positional], 0);
                    (void)pthread_mutex_unlock(&fhedt_f32_lock);
                }
            });
    });
}

static int
fhedt_f32_reserve(id<MTLBuffer> *slot, size_t length,
    MTLResourceOptions options)
{
    id<MTLBuffer> buffer;

    if (length == 0 || [*slot length] >= length) return 1;
    buffer = [fhedt_f32_device newBufferWithLength:length options:options];
    if (buffer == nil) return 0;
    [*slot release];
    *slot = buffer;
    return 1;
}

static unsigned int
fhedt_f32_cell(void const *table, size_t index, int entry_bytes)
{
    switch (entry_bytes) {
    case 4: return ((uint32_t const *)table)[index];
    case 2: return ((uint16_t const *)table)[index];
    default: return ((uint8_t const *)table)[index];
    }
}

/* Build the phase tables with the CPU's rounding, including the two
 * blue-noise taps and its optional gradient attenuation. */
static int
fhedt_f32_noise_tables(sixel_gpu_fhedt_positional_rgbf32_t const *positional,
    fhedt_f32_params_t *p, float *noise, float *weights, size_t *length)
{
    sixel_dither_policy_options_t const *options;
    unsigned int i, j;
    float strength, tap0, tap1;

    p->mode = p->gradient_size = 0U;
    if (positional == NULL) return 1;
    if (positional->width <= 0) return 0;
    p->width = (uint32_t)positional->width;
    strength = positional->strength;
    switch (positional->method) {
    case SIXEL_DIFFUSE_A_DITHER:
        p->mode = 1U;
        break;
    case SIXEL_DIFFUSE_X_DITHER:
        p->mode = 2U;
        break;
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        options = positional->options;
        if (options == NULL || options->bluenoise_size != SIXEL_BN_W ||
                !isfinite(options->bluenoise_gradient_factor)) return 0;
        strength = options->bluenoise_strength;
        p->mode = 3U;
        p->phase_x = (uint32_t)options->bluenoise_phase_x & 63U;
        p->phase_y = (uint32_t)options->bluenoise_phase_y & 63U;
        p->channel_rgb = options->bluenoise_channel_rgb != 0;
        *length = SIXEL_BN_W * SIXEL_BN_H;
        if (options->bluenoise_gradient_factor > 0.0f &&
                positional->gradient != NULL &&
                positional->gradient_width > 0 &&
                positional->gradient_height > 0) {
            if (positional->gradient_size > UINT32_MAX) return 0;
            p->gradient_width = (uint32_t)positional->gradient_width;
            p->gradient_height = (uint32_t)positional->gradient_height;
            p->gradient_size = (uint32_t)positional->gradient_size;
            for (i = 0; i < 256U; ++i)
                weights[i] = 1.0f - powf((float)i / 255.0f,
                    options->bluenoise_gradient_factor);
        }
        break;
    default:
        return 0;
    }
    if (!isfinite(strength)) return 0;
    if (p->mode != 3U) {
        p->strength = strength;
        return 1;
    }
    for (i = 0; i < *length; ++i) {
        j = ((i / SIXEL_BN_W + 29U) & 63U) * SIXEL_BN_W +
            ((i % SIXEL_BN_W + 13U) & 63U);
        tap0 = (float)sixel_bn64[i] / 127.5f - 1.0f;
        tap1 = (float)sixel_bn64[j] / 127.5f - 1.0f;
        tap0 = (tap0 + 1.0f) * 0.5f;
        tap1 = (tap1 + 1.0f) * 0.5f;
        noise[i] = ((tap0 + tap1) - 1.0f) * strength;
    }
    return 1;
}

static void
fhedt_f32_repair_query(float *query, float const *pixel, size_t i,
    fhedt_f32_params_t const *p, float const *noise, float const *weights,
    unsigned char const *gradient)
{
    uint32_t x, y, c, phase, offset_x, offset_y;
    size_t offset;
    float weight, shift;

    x = (uint32_t)(i % p->width);
    y = (uint32_t)(i / p->width);
    weight = 1.0f;
    offset = (size_t)y * p->gradient_width + x;
    if (x < p->gradient_width && y < p->gradient_height &&
            offset < p->gradient_size) weight = weights[gradient[offset]];
    for (c = 0; c < 3U; ++c) {
        if (p->mode == 1U) {
            phase = ((x + y * 236U) * 119U + c * 37U) & 255U;
            shift = ((float)phase / 128.0f - 1.0f) * p->strength;
        } else if (p->mode == 2U) {
            phase = (((x + c * 29U) ^ (y * 149U)) * 1234U) & 511U;
            shift = ((float)phase / 256.0f - 1.0f) * p->strength;
        } else {
            offset_x = p->phase_x + p->channel_rgb * (c + 1U) * 17U;
            offset_y = p->phase_y + p->channel_rgb * (c + 1U) * 31U;
            phase = ((x + offset_x) & 63U) + 64U * ((y + offset_y) & 63U);
            shift = noise[phase] * weight;
        }
        query[c] = pixel[c] + shift * (32.0f / 255.0f);
    }
}

static double
fhedt_f32_distance(float const *pixel, float const *color)
{
    double x, y, z;

    x = (double)pixel[0] - color[0];
    y = (double)pixel[1] - color[1];
    z = (double)pixel[2] - color[2];
    return (x * x + y * y) + z * z;
}

static int
fhedt_f32_repair(float const *pixel, float const *palette, int colors,
    int resolution, int refine, int dist2,
    int16_t const *next, unsigned char const *seeds, void const *table,
    int entry_bytes)
{
    unsigned int lower[3], at[3], coord[3], label;
    size_t stride[3], index, corner_index;
    int ch, candidate, best, corner, outside, boundary, zero;
    double scaled, distance, minimum;

    outside = 0;
    for (ch = 0; ch < 3; ++ch) {
        if (!isfinite(pixel[ch])) return -1;
        outside |= pixel[ch] < 0.0f || pixel[ch] > 1.0f;
    }
    best = 0;
    minimum = DBL_MAX;
    if (outside) {
        for (candidate = 0; candidate < colors; ++candidate) {
            distance = fhedt_f32_distance(pixel, palette + 3 * candidate);
            if (distance < minimum) {
                minimum = distance;
                best = candidate;
            }
        }
        return best;
    }
    stride[0] = 1;
    stride[1] = (size_t)resolution;
    stride[2] = stride[1] * stride[1];
    index = 0;
    for (ch = 0; ch < 3; ++ch) {
        scaled = (double)pixel[ch] * (resolution - 1);
        lower[ch] = (unsigned int)scaled;
        at[ch] = (unsigned int)(scaled + 0.5);
        index += at[ch] * stride[ch];
    }
    label = fhedt_f32_cell(table, index, entry_bytes) & 255U;
    if (!refine) return (int)label;
    if (next[label] < 0) {
        if (dist2) {
            zero = entry_bytes > 1
                ? (fhedt_f32_cell(table, index, entry_bytes) & 256U) != 0 :
                at[0] == seeds[3U * label] &&
                at[1] == seeds[3U * label + 1U] &&
                at[2] == seeds[3U * label + 2U];
            if (zero) return (int)label;
        }
        boundary = 0;
        for (ch = 0; ch < 3; ++ch) {
            boundary |= (at[ch] != 0 &&
                (fhedt_f32_cell(table, index - stride[ch], entry_bytes) &
                    255U) != label) ||
                (at[ch] + 1U < (unsigned int)resolution &&
                (fhedt_f32_cell(table, index + stride[ch], entry_bytes) &
                    255U) != label);
        }
        if (!boundary) return (int)label;
    }
    /* Visit the same Z/Y/X corners and newest-first seed chains as CPU
     * FHEDT. Repeated candidates cannot replace a strict minimum. */
    for (corner = 0; corner < 8; ++corner) {
        corner_index = 0;
        for (ch = 0; ch < 3; ++ch) {
            coord[ch] = lower[ch] + ((corner >> ch) & 1);
            if (coord[ch] == (unsigned int)resolution) --coord[ch];
            corner_index += coord[ch] * stride[ch];
        }
        candidate = (int)(fhedt_f32_cell(table, corner_index, entry_bytes) &
                           255U);
        do {
            distance = fhedt_f32_distance(pixel, palette + 3 * candidate);
            if (distance < minimum) {
                minimum = distance;
                best = candidate;
            }
            candidate = next[candidate];
        } while (candidate >= 0);
    }
    return best;
}

static void
fhedt_f32_dispatch(id<MTLComputeCommandEncoder> encoder,
    id<MTLComputePipelineState> pipeline, size_t count, NSUInteger group)
{
    if (group > [pipeline maxTotalThreadsPerThreadgroup])
        group = [pipeline threadExecutionWidth];
    [encoder dispatchThreadgroups:MTLSizeMake((count - 1U) / group + 1U, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
}

static SIXELSTATUS
fhedt_f32_map(sixel_gpu_fhedt_rgbf32_interface_t *self,
    float const *pixels, size_t count, float const *palette, int colors,
    int resolution, int refine, int dist2,
    sixel_gpu_fhedt_positional_rgbf32_t const *positional, sixel_index_t *dest,
    int scratch, void *metal_input)
{
    id<MTLComputePipelineState> *pipelines;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> encoder;
    id<MTLBuffer> source, direct;
    fhedt_f32_params_t p;
    uint32_t *repairs;
    sixel_index_t *staged;
    uintptr_t input_address, output_address;
    unsigned char seeds[3 * SIXEL_PALETTE_MAX];
    unsigned char occupied[256], plane_to_z[256], z_to_plane[256];
    int16_t next[SIXEL_PALETTE_MAX];
    float noise[SIXEL_BN_W * SIXEL_BN_H], weights[256] = {0}, query[3];
    float const *repair_pixel;
    size_t noise_length;
    size_t bytes, borrowed, direct_bytes, grid, table_bytes, span, i, first;
    size_t pass, work, slot, active_bytes, second_bytes;
    uint32_t planes;
    int c, previous, rebuild, chosen, trace_wait, entry_bytes;
    uint64_t submitted, entered, finished;
    mach_timebase_info_data_t timebase;
    double ms_per_tick;
    SIXELSTATUS status;

    (void)self;
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    entered = trace_wait ? sixel_gpu_metal_host_tick() : 0U;
    if (pixels == NULL || palette == NULL || dest == NULL || count == 0 ||
            count > UINT32_MAX || count > SIZE_MAX / (3U * sizeof(float)) ||
            colors < 1 || colors > SIXEL_PALETTE_MAX ||
            (resolution != 64 && resolution != 128 && resolution != 256) ||
            (refine != 0 && refine != 1) || (dist2 != 0 && dist2 != 1))
        return SIXEL_BAD_ARGUMENT;
    for (i = 0; i < (size_t)colors * 3U; ++i) {
        if (!isfinite(palette[i]) || palette[i] < 0.0f || palette[i] > 1.0f) {
            sixel_helper_set_additional_message(
                "Metal FP32 FHEDT requires a unit-cube palette.");
            return SIXEL_FEATURE_ERROR;
        }
        seeds[i] = (unsigned char)((double)palette[i] * (resolution - 1)
                                   + 0.5);
    }
    for (c = 0; c < colors; ++c) {
        for (previous = c - 1; previous >= 0; --previous) {
            if (memcmp(seeds + c * 3, seeds + previous * 3, 3) == 0) break;
        }
        next[c] = (int16_t)previous;
    }
    bytes = count * 3U * sizeof(float);
    span = (size_t)resolution * (size_t)resolution;
    grid = span * (size_t)resolution;
    memset(&p, 0, sizeof(p));
    noise_length = 0U;
    if (!fhedt_f32_noise_tables(positional, &p, noise, weights, &noise_length))
        return SIXEL_BAD_ARGUMENT;
    if (p.mode != 0U && count % p.width != 0U) return SIXEL_BAD_ARGUMENT;
    entry_bytes = refine && resolution < 256 ? (p.mode != 0U ? 4 : 2) : 1;
    table_bytes = grid * (size_t)entry_bytes;
    pipelines = fhedt_f32_pipelines[resolution == 64 ? 0 :
        resolution == 128 ? 1 : 2][refine][p.mode];
    (void)pthread_mutex_lock(&fhedt_f32_lock);
    @autoreleasepool {
        source = direct = nil;
        status = SIXEL_FEATURE_ERROR;
        if (!fhedt_f32_prepare(resolution, refine, (int)p.mode, pipelines, 1))
            goto end;
        rebuild = colors != fhedt_f32_cached_colors ||
            resolution != fhedt_f32_cached_resolution ||
            (refine | (entry_bytes << 1)) != fhedt_f32_cached_refine ||
            memcmp(fhedt_f32_cached_seeds, seeds, (size_t)colors * 3U);
        planes = 0;
        if (rebuild) {
            /* Keep the original Z coordinates for the final sweep. */
            memset(occupied, 0, sizeof(occupied));
            memset(z_to_plane, 0, sizeof(z_to_plane));
            for (c = 0; c < colors; ++c) occupied[seeds[c * 3 + 2]] = 1;
            for (c = 0; c < resolution; ++c) {
                if (!occupied[c]) continue;
                z_to_plane[c] = (unsigned char)planes;
                plane_to_z[planes++] = (unsigned char)c;
            }
        }
        active_bytes = span * planes * sizeof(uint32_t);
        second_bytes = refine && resolution < 256 && grid * 2U > active_bytes
            ? grid * 2U : active_bytes;
        borrowed = direct_bytes = 0;
        source = (id<MTLBuffer>)metal_input;
        if (source != nil && [source device] == fhedt_f32_device &&
                [source contents] == pixels && [source length] >= bytes) {
            [source retain];
            borrowed = bytes;
        } else {
            source = sixel_gpu_metal_borrow_pages(fhedt_f32_device, pixels,
                bytes, 3U * sizeof(float), &borrowed);
        }
        input_address = (uintptr_t)pixels;
        output_address = (uintptr_t)dest;
        if (scratch && (output_address >= input_address
                ? output_address - input_address >= bytes
                : input_address - output_address >= count))
            direct = sixel_gpu_metal_borrow_pages(fhedt_f32_device, dest,
                count, sizeof(*dest), &direct_bytes);
        status = SIXEL_BAD_ALLOCATION;
        if (!fhedt_f32_reserve(&fhedt_f32_input, bytes - borrowed,
                MTLResourceStorageModeShared) ||
            !fhedt_f32_reserve(&fhedt_f32_output, count - direct_bytes,
                MTLResourceStorageModeShared) ||
            !fhedt_f32_reserve(&fhedt_f32_repairs,
                (fhedt_f32_repair_limit + 1U) * sizeof(*repairs),
                MTLResourceStorageModeShared) ||
            !fhedt_f32_reserve(&fhedt_f32_grid_a, active_bytes,
                MTLResourceStorageModePrivate) ||
            !fhedt_f32_reserve(&fhedt_f32_grid_b, second_bytes,
                MTLResourceStorageModePrivate) ||
            !fhedt_f32_reserve(&fhedt_f32_noise, noise_length * sizeof(float),
                MTLResourceStorageModeShared) ||
            !fhedt_f32_reserve(&fhedt_f32_gradient, p.gradient_size,
                MTLResourceStorageModeShared) ||
            !fhedt_f32_reserve(&fhedt_f32_exterior_cells,
                p.mode != 0U ? 600U * (sizeof(uint16_t) + SIXEL_PALETTE_MAX)
                             : 0U, MTLResourceStorageModePrivate) ||
            !fhedt_f32_reserve(&fhedt_f32_table, table_bytes,
                MTLResourceStorageModeShared))
            goto end;
        if (noise_length != 0U)
            memcpy([fhedt_f32_noise contents], noise,
                noise_length * sizeof(float));
        if (p.gradient_size != 0U)
            memcpy([fhedt_f32_gradient contents], positional->gradient,
                p.gradient_size);
        if (borrowed != bytes)
            memcpy([fhedt_f32_input contents],
                (unsigned char const *)pixels + borrowed, bytes - borrowed);
        repairs = [fhedt_f32_repairs contents];
        repairs[0] = 0;
        p.colors = (uint32_t)colors;
        p.pixels = (uint32_t)count;
        p.input_tail = source == nil ? (uint32_t)count :
            (uint32_t)(borrowed / (3U * sizeof(float)));
        p.output_tail = direct == nil ? (uint32_t)count :
            (uint32_t)direct_bytes;
        p.axis = 0;
        p.dist2 = (uint32_t)dist2;
        p.planes = planes;

        status = SIXEL_RUNTIME_ERROR;
        command = [fhedt_f32_queue commandBuffer];
        encoder = [command computeCommandEncoder];
        if (encoder == nil) goto end;
        if (rebuild) {
            fhedt_f32_cached_colors = 0;
            for (pass = 0; pass < (refine && resolution < 256 ? 6U : 5U);
                    ++pass) {
                p.axis = pass < 3 ? 0U : (uint32_t)(pass - 2U);
                slot = pass == 5 ? 4 : pass == 4 ? 3 : pass;
                [encoder setComputePipelineState:pipelines[slot]];
                [encoder setBuffer:pass == 3 || pass == 5 ? fhedt_f32_grid_b :
                    fhedt_f32_grid_a offset:0 atIndex:0];
                [encoder setBuffer:pass == 3 ? fhedt_f32_grid_a :
                    fhedt_f32_grid_b offset:0 atIndex:1];
                [encoder setBytes:seeds length:(size_t)colors * 3U atIndex:2];
                [encoder setBuffer:fhedt_f32_table offset:0 atIndex:3];
                [encoder setBytes:&p length:sizeof(p) atIndex:6];
                [encoder setBytes:z_to_plane length:resolution atIndex:7];
                [encoder setBytes:plane_to_z length:planes atIndex:8];
                work = pass == 1 ? (size_t)colors :
                    pass == 2 ? span * planes : pass == 5 ? grid :
                    pass == 4 ? span : (size_t)resolution * planes;
                fhedt_f32_dispatch(encoder, pipelines[slot], work,
                    pass == 1 || pass == 3 || pass == 4 ? 32U : 128U);
            }
        }
        [encoder setBytes:palette length:(size_t)colors * 3U * sizeof(float)
                   atIndex:1];
        [encoder setBytes:&p length:sizeof(p) atIndex:6];
        if (p.mode != 0U) {
            [encoder setBuffer:fhedt_f32_exterior_cells offset:0 atIndex:14];
            [encoder setComputePipelineState:pipelines[6]];
            fhedt_f32_dispatch(encoder, pipelines[6], 600U, 32U);
        }
        [encoder setComputePipelineState:pipelines[5]];
        [encoder setBuffer:source == nil ? fhedt_f32_input : source
                    offset:0 atIndex:0];
        [encoder setBuffer:fhedt_f32_table offset:0 atIndex:2];
        [encoder setBuffer:direct == nil ? fhedt_f32_output : direct
                    offset:0 atIndex:3];
        [encoder setBuffer:borrowed == bytes ? source : fhedt_f32_input
                    offset:0 atIndex:4];
        [encoder setBuffer:direct_bytes == count ? direct : fhedt_f32_output
                    offset:0 atIndex:5];
        [encoder setBytes:next length:(size_t)colors * sizeof(*next) atIndex:7];
        [encoder setBuffer:fhedt_f32_repairs offset:0 atIndex:8];
        [encoder setBuffer:fhedt_f32_repairs offset:sizeof(*repairs) atIndex:9];
        [encoder setBytes:seeds length:(size_t)colors * 3U atIndex:10];
        if (p.mode != 0U) {
            [encoder setBuffer:noise_length != 0U ? fhedt_f32_noise :
                fhedt_f32_table offset:0 atIndex:11];
            if (p.gradient_size != 0U) {
                [encoder setBuffer:fhedt_f32_gradient offset:0 atIndex:12];
                [encoder setBytes:weights length:sizeof(weights) atIndex:13];
            } else {
                [encoder setBuffer:fhedt_f32_table offset:0 atIndex:12];
                [encoder setBuffer:fhedt_f32_table offset:0 atIndex:13];
            }
        }
        if (p.mode != 0U) {
            [encoder dispatchThreads:MTLSizeMake(p.width, count / p.width, 1U)
                threadsPerThreadgroup:MTLSizeMake(128U, 1U, 1U)];
        } else {
            fhedt_f32_dispatch(encoder, pipelines[5], count, 128U);
        }
        [encoder endEncoding];
        submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0U;
        [command commit];
        [command waitUntilCompleted];
        finished = trace_wait ? sixel_gpu_metal_host_tick() : 0U;
        if (trace_wait)
            sixel_gpu_metal_trace_wait(command, "fhedt.float32", submitted,
                finished);
        if ([command status] != MTLCommandBufferStatusCompleted) goto end;
        if (rebuild) {
            memcpy(fhedt_f32_cached_seeds, seeds, (size_t)colors * 3U);
            fhedt_f32_cached_colors = colors;
            fhedt_f32_cached_resolution = resolution;
            fhedt_f32_cached_refine = refine | (entry_bytes << 1);
        }
        staged = [fhedt_f32_output contents];
        work = repairs[0] > fhedt_f32_repair_limit ? count : repairs[0];
        for (i = 0; i < work; ++i) {
            first = repairs[0] > fhedt_f32_repair_limit ? i : repairs[i + 1U];
            repair_pixel = pixels + first * 3U;
            if (p.mode != 0U) {
                fhedt_f32_repair_query(query, repair_pixel, first, &p,
                    noise, weights, positional->gradient);
                repair_pixel = query;
            }
            chosen = fhedt_f32_repair(repair_pixel, palette, colors,
                resolution, refine, dist2, next, seeds,
                [fhedt_f32_table contents], entry_bytes);
            if (chosen < 0) {
                status = SIXEL_BAD_INPUT;
                goto end;
            }
            if (first < direct_bytes) dest[first] = (sixel_index_t)chosen;
            else staged[first - direct_bytes] = (sixel_index_t)chosen;
        }
        if (direct_bytes < count)
            memcpy(dest + direct_bytes, staged, count - direct_bytes);
        if (trace_wait && mach_timebase_info(&timebase) == KERN_SUCCESS) {
            ms_per_tick = 1.0e-6 * (double)timebase.numer / timebase.denom;
            fprintf(stderr, "LSXFHDGPU|setup_ms=%.4f|publish_ms=%.4f|"
                "index_copy_bytes=%" SIXEL_PRI_SIZE "|native_input=%d\n",
                (double)(submitted - entered) * ms_per_tick,
                (double)(sixel_gpu_metal_host_tick() - finished) * ms_per_tick,
                SIXEL_PRINTF_SIZE(count - direct_bytes),
                source != nil && source == (id<MTLBuffer>)metal_input);
        }
        if (sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr, "LSXGPU2|consumer=palette-apply|"
                "kernel=sixel_gpu_palette_rgbf32_fhedt|lookup=fhedt|"
                "resolution=%d|refine=%d|dist2=%d|rebuild=%d|seed_planes=%u|"
                "upload_bytes=%" SIXEL_PRI_SIZE "|cpu_rechecks=%u\n",
                resolution, refine, dist2, rebuild, (unsigned int)planes,
                SIXEL_PRINTF_SIZE(bytes - borrowed), repairs[0]);
        }
        status = SIXEL_OK;
    end:
        [direct release];
        [source release];
        (void)pthread_mutex_unlock(&fhedt_f32_lock);
    }
    return status;
}

static void
fhedt_f32_ref(sixel_gpu_fhedt_rgbf32_interface_t *self)
{
    (void)self;
}

static sixel_gpu_fhedt_rgbf32_vtbl_t const fhedt_f32_vtbl = {
    fhedt_f32_ref, fhedt_f32_ref, fhedt_f32_map
};

static sixel_gpu_fhedt_rgbf32_interface_t fhedt_f32_instance = {
    &fhedt_f32_vtbl
};

SIXELSTATUS
sixel_lookup_policy_fhedt_metal_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = &fhedt_f32_instance;
    return SIXEL_OK;
}
#endif
