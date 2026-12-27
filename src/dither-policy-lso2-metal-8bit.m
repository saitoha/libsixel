/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <limits.h>
#include "frame.h"
#include "gpu-palette.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "dither-policy-lso2-metal-8bit.h"
#include "dither-carry.h"
#include "dither-common-pipeline.h"
#include "dither-cost.h"
#include "gpu-lookup-metal.h"
#include "gpu-runtime-metal.h"
#include "encode-result.h"
#include "compat_stub.h"
#include "palette.h"
#include "sixel_atomic.h"
#include "delta-residual.h"
#include "bluenoise_64x64.h"
#include "lso2-device-coefficients.h"
#include "gpu-statistics.h"
#include "loader-common.h"

static char const * const lso2_gpu_chunks[] = {
#include <generated-metal/dither-policy-lso2-metal-8bit-shader.inc.h>
};

static char const * const lso2_gpu_cost_chunks[] = {
#include <generated-metal/dither-cost-metal-8bit-shader.inc.h>
};

typedef struct lso2_gpu_params {
    uint32_t width, height, ncolors, step;
    uint32_t tiles_x, keycolor, delta, threshold;
    uint32_t metric, columns, rows, tiled, selected_threshold;
    uint32_t selection[128];
    uint32_t batch_stage;
    uint32_t variable, fused_output, opaque, source_split;
    /* Retained pixel of output pixel i, row-major in a plane this wide. */
    uint32_t retained_stride, retained_x, retained_y;
} lso2_gpu_params_t;

typedef struct lso2_gpu_cost_params {
    uint32_t width, height, ncolors, keycolor;
    uint32_t delta, diffuse_kept, weight, opaque;
    uint32_t source_split, retained_stride, retained_x, retained_y;
    uint32_t segments, gate, clamp_policy;
    float deadzone, clamp_lower, clamp_upper;
    uint32_t perturb_seed, perturb_amp[2];
} lso2_gpu_cost_params_t;

typedef struct lso2_gpu_plan {
    sixel_gpu_dither_plan_interface_t iface;
    sixel_gpu_dither_deferred_interface_t deferred;
    sixel_gpu_dither_solution_interface_t solution;
    sixel_atomic_u32_t solution_ref;
    sixel_atomic_u32_t consumed;
    sixel_atomic_u32_t ref;
    sixel_atomic_u32_t busy;
    sixel_allocator_t *allocator;
    sixel_gpu_device_interface_t *device;
    sixel_gpu_lookup_plan_interface_t *lookup;
    sixel_gpu_lookup_program_view_t view;
    int inline_lookup;
    /* Nonzero selects the single-pass cost kernel, which serves every
     * error diffusion. COST holds the settings a run does not change. */
    uint32_t byte_weight;
    lso2_gpu_cost_params_t cost;
    sixel_indexed_frame_description_t output;
    id<MTLCommandQueue> queue;
    NSArray *pipelines;
    id<MTLBuffer> buffers[19];
#if __has_include(<Metal/MTLResidencySet.h>)
    id<MTLResidencySet> residual_residency;
#endif
    lso2_gpu_params_t params;
} lso2_gpu_plan_t;

/* Idle storage is local to this dither, never shared by live plans. Reuse
 * avoids the first-touch cost of two large state planes on every frame.
 * Two bundles, each at most 128 MiB, bound retained memory. Initialization
 * rewrites every readable state value before use; no error crosses images.
 * The residency of the state planes stays with them, because requesting it
 * for every frame costs measurable CPU time. */
typedef struct lso2_gpu_idle {
    id<MTLCommandQueue> queue;
    id<MTLBuffer> buffers[19];
#if __has_include(<Metal/MTLResidencySet.h>)
    id<MTLResidencySet> residency;
#endif
} lso2_gpu_idle_t;

static pthread_mutex_t lso2_gpu_scratch_gate = PTHREAD_MUTEX_INITIALIZER;
static lso2_gpu_idle_t lso2_gpu_idle[2];
static unsigned int lso2_gpu_idle_next;

#if __has_include(<Metal/MTLResidencySet.h>)
static id<MTLBuffer> lso2_gpu_first_state[2];
static id<MTLResidencySet> lso2_gpu_first_residency;
static int lso2_gpu_first_owner;

/* End and release an owned set; nil is a no-op. */
static void
lso2_gpu_drop_residency(id<MTLResidencySet> residency)
{
    if (@available(macOS 15.0, iOS 18.0, *)) {
        [residency endResidency];
        [residency release];
    }
}
#endif

static sixel_atomic_u32_t lso2_gpu_residency_requests;

unsigned int
sixel_lso2_metal_8bit_residency_requests(void)
{
    return sixel_atomic_fetch_add_u32(&lso2_gpu_residency_requests, 0);
}

/* Bring the first bounded state planes onto the device during palette
 * construction. The plan takes the pair and its residency request together. */
int
sixel_lso2_metal_8bit_prepare_residuals(int width, int height)
{
#if __has_include(<Metal/MTLResidencySet.h>)
    id<MTLDevice> device;
    size_t bytes;
    int ready;

    if (@available(macOS 15.0, iOS 18.0, *)) {
        if (width < 1 || height < 1 || (size_t)width >
                (80u * 1024u * 1024u) / (32u * (size_t)height))
            return 0;
        bytes = (size_t)width * (size_t)height * 16u;
        ready = 0;
        (void)pthread_mutex_lock(&lso2_gpu_scratch_gate);
        if (!lso2_gpu_first_owner &&
                [lso2_gpu_idle[0].buffers[2] length] < bytes &&
                [lso2_gpu_idle[1].buffers[2] length] < bytes) {
            device = MTLCreateSystemDefaultDevice();
            lso2_gpu_first_state[0] = [device newBufferWithLength:bytes
                options:MTLResourceStorageModeShared];
            lso2_gpu_first_state[1] = [device newBufferWithLength:bytes
                options:MTLResourceStorageModeShared];
            if (lso2_gpu_first_state[0] != nil &&
                    lso2_gpu_first_state[1] != nil) {
                lso2_gpu_first_residency =
                    sixel_gpu_metal_new_residency_set(device);
                [lso2_gpu_first_residency
                    addAllocation:lso2_gpu_first_state[0]];
                [lso2_gpu_first_residency
                    addAllocation:lso2_gpu_first_state[1]];
                [lso2_gpu_first_residency commit];
                [lso2_gpu_first_residency requestResidency];
                ready = lso2_gpu_first_residency != nil;
                lso2_gpu_first_owner = ready;
            }
            if (!ready) {
                [lso2_gpu_first_state[0] release];
                [lso2_gpu_first_state[1] release];
                lso2_gpu_first_state[0] = lso2_gpu_first_state[1] = nil;
            }
            [device release];
        }
        (void)pthread_mutex_unlock(&lso2_gpu_scratch_gate);
        return ready;
    }
#else
    (void)width;
    (void)height;
#endif
    return 0;
}

void
sixel_lso2_metal_8bit_release_residuals(void)
{
#if __has_include(<Metal/MTLResidencySet.h>)
    if (@available(macOS 15.0, iOS 18.0, *)) {
        (void)pthread_mutex_lock(&lso2_gpu_scratch_gate);
        [lso2_gpu_first_residency endResidency];
        [lso2_gpu_first_residency release];
        [lso2_gpu_first_state[0] release];
        [lso2_gpu_first_state[1] release];
        lso2_gpu_first_residency = nil;
        lso2_gpu_first_owner = 0;
        lso2_gpu_first_state[0] = lso2_gpu_first_state[1] = nil;
        (void)pthread_mutex_unlock(&lso2_gpu_scratch_gate);
    }
#endif
}

static void
lso2_gpu_recycle(lso2_gpu_plan_t *plan)
{
    lso2_gpu_idle_t old;
    size_t i, bytes;
    unsigned int slot;

    bytes = 0;
    for (i = 0; i < 19; ++i) bytes += [plan->buffers[i] length];
    if (plan->queue == nil || bytes > 128u*1024u*1024u) return;
    (void)pthread_mutex_lock(&lso2_gpu_scratch_gate);
    /* Fill an empty slot first. Replacing a held bundle while another slot
     * is empty frees memory that the next plan would allocate again. */
    for (slot = 0; slot < 2; ++slot) {
        if (lso2_gpu_idle[slot].queue == nil) {
            break;
        }
    }
    if (slot == 2) {
        slot = lso2_gpu_idle_next++ % 2;
    }
    old = lso2_gpu_idle[slot];
    lso2_gpu_idle[slot].queue = plan->queue;
    plan->queue = nil;
    for (i = 0; i < 19; ++i) {
        lso2_gpu_idle[slot].buffers[i] = plan->buffers[i];
        plan->buffers[i] = nil;
    }
#if __has_include(<Metal/MTLResidencySet.h>)
    lso2_gpu_idle[slot].residency = plan->residual_residency;
    plan->residual_residency = nil;
#endif
    (void)pthread_mutex_unlock(&lso2_gpu_scratch_gate);
#if __has_include(<Metal/MTLResidencySet.h>)
    lso2_gpu_drop_residency(old.residency);
#endif
    for (i = 0; i < 19; ++i) [old.buffers[i] release];
    [old.queue release];
}

static void
lso2_gpu_borrow(lso2_gpu_plan_t *plan, id<MTLDevice> device,
    size_t const *lengths)
{
    size_t i, slot;
    int fits;

    (void)pthread_mutex_lock(&lso2_gpu_scratch_gate);
    for (slot = 0; slot < 2; ++slot) {
        fits = lso2_gpu_idle[slot].queue != nil &&
            [lso2_gpu_idle[slot].queue device] == device;
        for (i = 0; fits && i < 19; ++i)
            fits = [lso2_gpu_idle[slot].buffers[i] length] >= lengths[i];
        if (!fits) continue;
        plan->queue = lso2_gpu_idle[slot].queue;
        lso2_gpu_idle[slot].queue = nil;
        for (i = 0; i < 19; ++i) {
            plan->buffers[i] = lso2_gpu_idle[slot].buffers[i];
            lso2_gpu_idle[slot].buffers[i] = nil;
        }
#if __has_include(<Metal/MTLResidencySet.h>)
        plan->residual_residency = lso2_gpu_idle[slot].residency;
        lso2_gpu_idle[slot].residency = nil;
#endif
        break;
    }
#if __has_include(<Metal/MTLResidencySet.h>)
    if (plan->buffers[2] == nil && plan->buffers[3] == nil &&
            [lso2_gpu_first_state[0] length] >= lengths[2] &&
            [lso2_gpu_first_state[0] device] == device) {
        plan->buffers[2] = lso2_gpu_first_state[0];
        plan->buffers[3] = lso2_gpu_first_state[1];
        lso2_gpu_first_state[0] = lso2_gpu_first_state[1] = nil;
        plan->residual_residency = lso2_gpu_first_residency;
        lso2_gpu_first_residency = nil;
    }
#endif
    (void)pthread_mutex_unlock(&lso2_gpu_scratch_gate);
}

/* Code is cached independently of palettes and scratch. A bounded cache
 * avoids recompiling the same injected lookup on every video frame. Live
 * plans retain their pipeline array even when a cache entry is evicted. */
static pthread_mutex_t lso2_gpu_code_gate = PTHREAD_MUTEX_INITIALIZER;
static NSMutableDictionary *lso2_gpu_code_cache;

/* Name the taps of METHOD for a cost kernel. */
SIXELSTATUS
sixel_dither_cost_metal_append_taps(void *target, int method, int perturb)
{
    static sixel_dither_carry_kernel_t const lso2 = {
        1, 3, 6, {{1,0,0}, {2,0,0}, {-1,1,0}, {0,1,0}, {1,1,0}, {0,2,0}}
    };
    sixel_dither_carry_kernel_t const *kernel;
    NSMutableString *source;
    int n;

    source = (NSMutableString *)target;
    kernel = method == SIXEL_DIFFUSE_LSO2 ? &lso2
        : sixel_dither_carry_kernel(method);
    if (kernel == NULL) return SIXEL_FEATURE_ERROR;
    [source appendFormat:@"#define DITHER_COST_SEGMENT %u\n"
                          "#define DITHER_COST_LSO2 %d\n"
                          "#define DITHER_COST_PERTURB %d\n"
                          "#define DITHER_COST_TAPS %du\n"
                          "constant int2 dither_cost_taps[] = {",
                         SIXEL_COST_METAL_SEGMENT, method == SIXEL_DIFFUSE_LSO2,
                         perturb, kernel->count];
    for (n = 0; n < kernel->count; ++n)
        [source appendFormat:@"int2(%d,%d),", kernel->taps[n].dx,
                             kernel->taps[n].dy];
    [source appendString:@"};\n"];
    if (method == SIXEL_DIFFUSE_LSO2) return SIXEL_OK;
    [source appendString:@"constant float dither_cost_weights[] = {"];
    for (n = 0; n < kernel->count; ++n)
        [source appendFormat:@"%d.f/%d.f,", kernel->taps[n].weight,
                             kernel->denominator];
    [source appendString:@"};\n"];
    return SIXEL_OK;
}

static SIXELSTATUS
lso2_gpu_compile(id<MTLDevice> device,
    sixel_gpu_lookup_program_view_t const *view, int inline_lookup,
    int cost, int method, int perturb, NSArray **result)
{
    NSMutableString *source, *key;
    NSMutableArray *pipelines;
    NSString *entry;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    id<MTLComputePipelineState> pipeline;
    MTLCompileOptions *options;
    MTLFunctionConstantValues *constants;
    unsigned char opaque;
    NSError *error;
    MTLSize limits;
    size_t i, j, threads, count;
    SIXELSTATUS status;

    *result = nil;
    source = [NSMutableString string];
    key = [NSMutableString string];
    pipelines = nil;
    library = nil;
    options = nil;
    constants = nil;
    error = nil;
    status = SIXEL_FEATURE_ERROR;
    [source appendFormat:@"#define LSO2_GPU_BATCH %d\n",
                         view->batch != NULL];
    [source appendFormat:@"#define SIXEL_GPU_INLINE_LOOKUP %d\n",
                         inline_lookup];
    if (view->batch != NULL && (view->batch->entry_point == NULL ||
            view->batch->tile[0] == 0 || view->batch->tile[1] == 0 ||
            view->batch->tile[0] > UINT32_MAX ||
            view->batch->tile[1] > UINT32_MAX)) return SIXEL_BAD_ARGUMENT;
    for (i = 0; i < view->chunk_count; ++i) {
        if (view->chunks[i] == NULL) return SIXEL_BAD_ARGUMENT;
        [source appendString:@(view->chunks[i])];
    }
    if (cost) {
        status = sixel_dither_cost_metal_append_taps(source, method, perturb);
        if (status != SIXEL_OK) return status;
        status = SIXEL_FEATURE_ERROR;
    }
    count = cost ? sizeof(lso2_gpu_cost_chunks)/sizeof(*lso2_gpu_cost_chunks)
        : sizeof(lso2_gpu_chunks)/sizeof(*lso2_gpu_chunks);
    for (i = 0; i < count; ++i) {
        [source appendString:@(cost ? lso2_gpu_cost_chunks[i]
                                    : lso2_gpu_chunks[i])];
    }
    /* Pipelines that follow the lookup builders. */
    count = cost ? 1u : view->batch != NULL ? 6u : 7u;
    [key appendFormat:@"%p:%@", (void *)device, source];
    for (i = 0; i < view->build_pass_count; ++i) {
        if (view->build_passes[i].entry_point == NULL)
            return SIXEL_BAD_ARGUMENT;
        [key appendFormat:@"|%s", view->build_passes[i].entry_point];
    }
    if (view->batch != NULL)
        [key appendFormat:@"|batch:%s", view->batch->entry_point];
    (void)pthread_mutex_lock(&lso2_gpu_code_gate);
    if (lso2_gpu_code_cache == nil) {
        lso2_gpu_code_cache = [[NSMutableDictionary alloc] init];
    }
    pipelines = lso2_gpu_code_cache[key];
    if (pipelines == nil) {
        options = [[MTLCompileOptions alloc] init];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        options.fastMathEnabled = NO;
#pragma clang diagnostic pop
        library = [device newLibraryWithSource:source options:options
            error:&error];
        if (library == nil) {
            sixel_helper_set_additional_message(error != nil
                ? [[error localizedDescription] UTF8String]
                : "lso2 gpu: shader compilation failed");
            goto end;
        }
        pipelines = [NSMutableArray array];
        constants = [MTLFunctionConstantValues new];
        for (i = 0; i < view->build_pass_count + count; ++i) {
            opaque = view->batch == NULL &&
                i >= view->build_pass_count + 5u;
            entry = opaque
                ? @[@"lso2_gpu_initialize", @"lso2_gpu_iterate"][
                    i - view->build_pass_count - 5u]
                : i == view->build_pass_count + 5u
                ? @(view->batch->entry_point)
                : i < view->build_pass_count
                ? @(view->build_passes[i].entry_point)
                : cost ? @"dither_gpu_cost"
                : @[@"lso2_gpu_initialize", @"lso2_gpu_iterate",
                    @"lso2_gpu_finish", @"lso2_gpu_solve_tail",
                    @"lso2_gpu_resolve"][i-view->build_pass_count];
            if (!cost && (i == view->build_pass_count ||
                    i == view->build_pass_count + 1u || opaque)) {
                [constants setConstantValue:&opaque type:MTLDataTypeBool
                                    atIndex:0];
                function = [library newFunctionWithName:entry
                    constantValues:constants error:&error];
            } else {
                function = [library newFunctionWithName:entry];
            }
            if (function == nil) {
                if (opaque) break;
                goto end;
            }
            pipeline = [device newComputePipelineStateWithFunction:function
                error:&error];
            [function release];
            if (pipeline == nil) {
                if (opaque) break;
                goto end;
            }
            if (inline_lookup && i >= view->build_pass_count &&
                    (i < view->build_pass_count + 2u || opaque) &&
                    [pipeline maxTotalThreadsPerThreadgroup] < 32u) {
                [pipeline release];
                if (opaque) break;
                goto end;
            }
            [pipelines addObject:pipeline];
            [pipeline release];
        }
        if ([lso2_gpu_code_cache count] >= 8)
            [lso2_gpu_code_cache removeAllObjects];
        lso2_gpu_code_cache[key] = pipelines;
    }
    limits = [device maxThreadsPerThreadgroup];
    for (i = 0; i < view->build_pass_count; ++i) {
        threads = 1;
        for (j = 0; j < 3; ++j) {
            if (view->build_passes[i].threads[j] == 0 ||
                    view->build_passes[i].groups[j] == 0 ||
                    view->build_passes[i].threads[j] > SIZE_MAX/threads)
                goto end;
            threads *= view->build_passes[i].threads[j];
        }
        pipeline = pipelines[i];
        if (threads > [pipeline maxTotalThreadsPerThreadgroup] ||
                view->build_passes[i].threads[0] > limits.width ||
                view->build_passes[i].threads[1] > limits.height ||
                view->build_passes[i].threads[2] > limits.depth) goto end;
    }
    if (view->batch != NULL) {
        threads = 1;
        for (j = 0; j < 3; ++j) {
            if (view->batch->threads[j] == 0 ||
                    view->batch->threads[j] > SIZE_MAX/threads) goto end;
            threads *= view->batch->threads[j];
        }
        pipeline = pipelines[view->build_pass_count+5];
        if (threads > [pipeline maxTotalThreadsPerThreadgroup] ||
                view->batch->threads[0] > limits.width ||
                view->batch->threads[1] > limits.height ||
                view->batch->threads[2] > limits.depth) goto end;
    }
    *result = [pipelines retain];
    status = SIXEL_OK;
end:
    [constants release];
    [options release];
    [library release];
    (void)pthread_mutex_unlock(&lso2_gpu_code_gate);
    return status;
}

static void
lso2_gpu_plan_ref(sixel_gpu_dither_plan_interface_t *self)
{
    lso2_gpu_plan_t *plan;

    plan = (lso2_gpu_plan_t *)self;
    (void)sixel_atomic_fetch_add_u32(&plan->ref, 1);
}

static void
lso2_gpu_plan_unref(sixel_gpu_dither_plan_interface_t *self)
{
    lso2_gpu_plan_t *plan;
    sixel_allocator_t *allocator;
    size_t i;

    plan = (lso2_gpu_plan_t *)self;
    if (sixel_atomic_fetch_sub_u32(&plan->ref, 1) != 1) return;
    allocator = plan->allocator;
    if (plan->lookup != NULL) plan->lookup->vtbl->unref(plan->lookup);
    if (plan->device != NULL) plan->device->vtbl->unref(plan->device);
    if (plan->output.palette != NULL)
        sixel_wire_palette_unref(plan->output.palette);
    lso2_gpu_recycle(plan);
    /* A plan too large for the idle pool still owns its residency. */
#if __has_include(<Metal/MTLResidencySet.h>)
    lso2_gpu_drop_residency(plan->residual_residency);
#endif
    for (i = 0; i < 19; ++i) [plan->buffers[i] release];
    [plan->pipelines release];
    [plan->queue release];
    sixel_allocator_free(allocator, plan);
    sixel_allocator_unref(allocator);
}

/* Validate without touching scratch so bad arguments do not consume a
 * ready solution. The caller must keep the borrowed request stable. */
static SIXELSTATUS
lso2_gpu_validate(lso2_gpu_plan_t *plan,
    sixel_gpu_dither_run_request_t const *request, lso2_gpu_params_t *resolved)
{
    lso2_gpu_params_t params;
    sixel_retained_read_view_t baseline;
    size_t cells;
    SIXELSTATUS status;

    if (request == NULL || request->result == NULL)
        return SIXEL_BAD_ARGUMENT;
    if (sixel_indexed_frame_get_state(request->result) !=
            SIXEL_INDEXED_BUILDING ||
            request->result->description.width !=
                plan->output.width ||
            request->result->description.height !=
                plan->output.height ||
            request->result->description.palette !=
                plan->output.palette ||
            request->result->description.keycolor !=
                plan->output.keycolor ||
            request->result->description.keycolor_reserved !=
                plan->output.keycolor_reserved ||
            request->result->description.transparent_background !=
                plan->output.transparent_background ||
            request->result->description.encoded_x !=
                plan->output.encoded_x ||
            request->result->description.encoded_y !=
                plan->output.encoded_y ||
            request->result->description.encoded_width !=
                plan->output.encoded_width ||
            request->result->description.encoded_height !=
                plan->output.encoded_height ||
            request->result->description.origin_x !=
                plan->output.origin_x ||
            request->result->description.origin_y !=
                plan->output.origin_y ||
            request->result->description.plane_width !=
                plan->output.plane_width ||
            request->result->description.plane_height !=
                plan->output.plane_height)
        return SIXEL_BAD_ARGUMENT;
    params = plan->params;
    params.delta = request->delta.enabled && request->baseline != NULL;
    params.threshold = request->delta.threshold;
    params.metric = request->delta.metric;
    if (params.delta && (params.threshold > 255 ||
            (params.metric != SIXEL_DELTA_METRIC_MAX &&
             params.metric != SIXEL_DELTA_METRIC_RGB241)))
        return SIXEL_BAD_ARGUMENT;
    cells = (size_t)request->delta.selection.columns*
        request->delta.selection.rows;
    if ((request->delta.selection.cell_thresholds != NULL &&
            request->delta.selection.cell_threshold_count < cells) ||
        request->delta.selection.columns > 64 ||
            request->delta.selection.rows > 64 ||
            ((request->delta.selection.columns == 0) !=
             (request->delta.selection.rows == 0)) ||
            (cells != 0 && (request->delta.selection.words == NULL ||
             request->delta.selection.word_count < (cells+31)/32)))
        return SIXEL_BAD_ARGUMENT;
    if (cells != 0) {
        params.columns = request->delta.selection.columns;
        params.rows = request->delta.selection.rows;
        params.tiled = request->delta.selection.tiled;
        params.selected_threshold = request->delta.selection.selected_threshold;
        memcpy(params.selection, request->delta.selection.words,
            ((cells+31)/32)*sizeof(uint32_t));
        params.variable = request->delta.selection.cell_thresholds != NULL;
    }
    if ((params.columns == 0) != (params.rows == 0) ||
            (params.tiled && (params.columns != 64 || params.rows != 64)))
        return SIXEL_BAD_ARGUMENT;
    if (params.delta) {
        status = sixel_retained_read_get_view(request->baseline, &baseline);
        if (status != SIXEL_OK) return status;
        if (baseline.rgb == NULL || baseline.valid == NULL ||
                baseline.rgb_stride < (size_t)baseline.description.width*3 ||
                baseline.valid_stride < (size_t)baseline.description.width ||
                request->result->identity.stream != baseline.stream ||
                request->result->identity.epoch != baseline.epoch ||
                request->result->identity.base_sequence != baseline.sequence ||
                plan->output.plane_width != baseline.description.width ||
                plan->output.plane_height != baseline.description.height ||
                plan->output.origin_x < 0 || plan->output.origin_y < 0 ||
                plan->output.origin_x > baseline.description.width ||
                plan->output.origin_y > baseline.description.height ||
                plan->output.width > baseline.description.width-
                    plan->output.origin_x ||
                plan->output.height > baseline.description.height-
                    plan->output.origin_y || plan->output.keycolor < 0)
            return SIXEL_BAD_ARGUMENT;
    }
    *resolved = params;
    return SIXEL_OK;
}

/* A batch lookup borrows only corrected queries and its output indexes.
 * Separate encoders order query writes, collective lookup and state writes;
 * the point path continues to use a single fused dispatch per subpass. */
static SIXELSTATUS
lso2_gpu_encode_batch(lso2_gpu_plan_t *plan, id<MTLCommandBuffer> commands,
    id<MTLBuffer> workspace)
{
    sixel_gpu_lookup_batch_dispatch_t const *batch;
    id<MTLComputeCommandEncoder> encoder;
    uint32_t extent[2], count;

    batch = plan->view.batch;
    count = plan->params.ncolors;
    extent[0] = plan->params.width; extent[1] = plan->params.height;
    encoder = [commands computeCommandEncoder];
    if (encoder == nil) return SIXEL_BAD_ALLOCATION;
    [encoder setComputePipelineState:
        plan->pipelines[plan->view.build_pass_count+5]];
    [encoder setBuffer:plan->buffers[1] offset:0 atIndex:0];
    [encoder setBytes:&count length:sizeof(count) atIndex:1];
    [encoder setBuffer:plan->buffers[12] offset:0 atIndex:2];
    [encoder setBuffer:workspace offset:0 atIndex:3];
    [encoder setBuffer:plan->buffers[16] offset:0 atIndex:4];
    [encoder setBuffer:plan->buffers[17] offset:0 atIndex:5];
    [encoder setBytes:extent length:sizeof(extent) atIndex:6];
    [encoder dispatchThreadgroups:MTLSizeMake(
        1+((size_t)extent[0]-1)/batch->tile[0],
        1+((size_t)extent[1]-1)/batch->tile[1],1)
        threadsPerThreadgroup:MTLSizeMake(batch->threads[0],
            batch->threads[1],batch->threads[2])];
    [encoder endEncoding];
    return SIXEL_OK;
}

/* Both deferred calls drain their commands. Only solve owns a lookup
 * lease; resolve uses the completed private planes and current history. */
static SIXELSTATUS
lso2_gpu_run_impl(lso2_gpu_plan_t *plan,
    sixel_gpu_dither_run_request_t const *request, int mode)
{
    sixel_frame_pixels_view_t source;
    sixel_frame_transparency_t transparency;
    sixel_retained_read_view_t baseline;
    sixel_retained_gpu_read_view_t retained;
    id<MTLBuffer> retained_rgb;
    id<MTLBuffer> retained_valid;
    id<MTLBuffer> frame_indexes;
    id<MTLBuffer> frame_skip;
    int direct;
    int in_place;
    sixel_gpu_lookup_binding_interface_t *binding;
    sixel_gpu_lookup_binding_view_t binding_view;
    sixel_gpu_lookup_build_pass_t const *pass;
    id<MTLBuffer> workspace, prefix;
    id<MTLCommandBuffer> commands;
    id<MTLComputeCommandEncoder> encoder;
    id<MTLComputePipelineState> pipeline;
    lso2_gpu_params_t params;
    lso2_gpu_cost_params_t cost;
    size_t pixels, i, y, offset, count, threads, stage, stages;
    size_t borrowed, input_bytes;
    uint32_t ncolors, zero;
    uint64_t submitted;
    int trace_wait;
    char const *wait_path;
    SIXELSTATUS status, finish;

    if (request == NULL || (mode != 2 && request->source == NULL))
        return SIXEL_BAD_ARGUMENT;
    params = plan->params;
    if (mode != 1) {
        status = lso2_gpu_validate(plan, request, &params);
        if (status != SIXEL_OK) return status;
    }
    if (request->cancel != NULL && request->cancel(request->cancel_context))
        return SIXEL_INTERRUPTED;
    /* Ordinary output writes its final planes in the second cycle. */
    params.fused_output = mode == 0 && !params.delta &&
        plan->byte_weight == 0u;
    /* Only finish and resolve read the threshold tile. Both complete
     * before this plan's scratch storage can be reused. */
    if (params.variable)
        sixel_delta_pack_levels([plan->buffers[18] contents],
            request->delta.selection.cell_thresholds,
            (size_t)params.columns * params.rows);
    pixels = (size_t)params.width*params.height;
    prefix = nil;
    input_bytes = 0u;
    params.source_split = (uint32_t)pixels;
    if (mode != 2) {
        status = sixel_frame_get_work_pixels(request->source, &source);
        if (status != SIXEL_OK) return status;
        if (source.pixels == NULL || source.width != (int)params.width ||
                source.height != (int)params.height ||
                source.pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
                source.colorspace != SIXEL_COLORSPACE_SRGB)
            return SIXEL_BAD_ARGUMENT;
        status = request->source->vtbl->get_transparency(request->source,
            &transparency);
        if (status != SIXEL_OK) return status;
        if (transparency.transparent_mask != NULL &&
                (transparency.transparent_mask_size < pixels ||
                 plan->output.keycolor < 0)) return SIXEL_BAD_ARGUMENT;
        /* Retained passes still use the materialized transparency plane. */
        params.opaque = (params.fused_output || plan->byte_weight != 0u) &&
            transparency.transparent_mask == NULL;
        if (transparency.transparent_mask != NULL) {
            memcpy([plan->buffers[8] contents], transparency.transparent_mask,
                pixels);
        } else if (!params.opaque) {
            memset([plan->buffers[8] contents], 0, pixels);
        }
    }
    retained_rgb = plan->buffers[9];
    retained_valid = plan->buffers[10];
    params.retained_stride = params.width;
    params.retained_x = params.retained_y = 0;
    in_place = 0;
    if (params.delta) {
        status = sixel_retained_read_get_view(request->baseline, &baseline);
        if (status != SIXEL_OK) return status;
        /* A retained plane on this device is read in place; the live read
         * excludes its commit until this run has completed. */
        status = sixel_retained_read_get_gpu_view(request->baseline,
            plan->device, &retained);
        if (status == SIXEL_OK) {
            retained_rgb = sixel_gpu_metal_buffer(plan->device, retained.rgb);
            retained_valid = sixel_gpu_metal_buffer(plan->device,
                retained.valid);
            if (retained_rgb == nil || retained_valid == nil)
                return SIXEL_RUNTIME_ERROR;
            params.retained_stride = (uint32_t)retained.valid_stride;
            params.retained_x = (uint32_t)plan->output.origin_x;
            params.retained_y = (uint32_t)plan->output.origin_y;
            in_place = 1;
        } else if (status != SIXEL_FEATURE_ERROR) {
            return status;
        }
        for (y = 0; !in_place && y < params.height; ++y) {
            offset = y + (size_t)plan->output.origin_y;
            memcpy((unsigned char *)[plan->buffers[9] contents]
                    +y*params.width*3,
                baseline.rgb+offset*baseline.rgb_stride+
                    (size_t)plan->output.origin_x*3, params.width*3);
            memcpy((unsigned char *)[plan->buffers[10] contents]+y*params.width,
                baseline.valid+offset*baseline.valid_stride+
                    plan->output.origin_x, params.width);
        }
    }
    zero = 0;
    memcpy([plan->buffers[14] contents], &zero, sizeof(zero));
    binding = NULL;
    commands = nil;
    workspace = nil;
    memset(&binding_view, 0, sizeof(binding_view));
    if (mode != 2) {
        status = plan->lookup->vtbl->begin(plan->lookup, &binding);
        if (status != SIXEL_OK) return status;
        if (binding == NULL) return SIXEL_LOGIC_ERROR;
        status = binding->vtbl->get_view(binding, &binding_view);
        if (status != SIXEL_OK) goto end;
        workspace = sixel_gpu_metal_buffer(plan->device,
            binding_view.workspace);
        if (workspace == nil ||
                [workspace length] < plan->view.workspace_size) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
    }
    /* Frames in shared storage of this device receive the final planes in
     * place; both kernels overwrite every pixel of the result and skip. */
    frame_indexes = nil;
    frame_skip = nil;
    if (mode != 1) {
        frame_indexes = sixel_gpu_metal_buffer(plan->device,
            request->result->gpu_indexes);
        frame_skip = sixel_gpu_metal_buffer(plan->device,
            request->result->gpu_skip);
    }
    direct = frame_indexes != nil && frame_skip != nil &&
        [frame_indexes length] >= pixels && [frame_skip length] >= pixels;
    commands = [plan->queue commandBuffer];
    if (commands == nil) { status = SIXEL_BAD_ALLOCATION; goto end; }
    if (mode != 2) {
        borrowed = 0u;
        /* The deferred solve only reads source pixels in this command.
         * Resolve consumes the solved state without accessing the source. */
        if (transparency.transparent_mask == NULL) {
            prefix = sixel_frame_get_metal_input(request->source,
                                                  source.pixels);
            if (prefix != nil && [prefix device] == [commands device] &&
                    [prefix length] >= pixels * 3u) {
                [prefix retain];
                borrowed = pixels * 3u;
            } else {
                /* Borrow complete pages when the frame has no Metal buffer. */
                prefix = sixel_gpu_metal_borrow_pages([commands device],
                    source.pixels, pixels * 3u, 3u, &borrowed);
            }
            if (prefix != nil) params.source_split = (uint32_t)(borrowed / 3u);
        }
        input_bytes = pixels * 3u - borrowed;
        if (input_bytes != 0u) {
            memcpy([plan->buffers[0] contents], source.pixels + borrowed,
                   input_bytes);
        }
    }
    ncolors = params.ncolors;
    if (binding_view.needs_build && plan->view.build_pass_count != 0u) {
        encoder = [commands computeCommandEncoder];
        if (encoder == nil) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        /* All builder stages use one tracked workspace. Serial compute
         * dispatches preserve its producer/consumer order. */
        [encoder setBuffer:plan->buffers[1] offset:0 atIndex:0];
        [encoder setBytes:&ncolors length:sizeof(ncolors) atIndex:1];
        [encoder setBuffer:plan->buffers[12] offset:0 atIndex:2];
        [encoder setBuffer:workspace offset:0 atIndex:3];
        for (i = 0; i < plan->view.build_pass_count; ++i) {
            pass = &plan->view.build_passes[i];
            [encoder setComputePipelineState:plan->pipelines[i]];
            [encoder
                 dispatchThreadgroups:MTLSizeMake(pass->groups[0],
                     pass->groups[1], pass->groups[2])
                threadsPerThreadgroup:MTLSizeMake(pass->threads[0],
                     pass->threads[1], pass->threads[2])];
        }
        [encoder endEncoding];
    }
    /* Point dispatches share a serial encoder. Batch lookup still
     * ends each stage before handing the query plane to another encoder. */
    encoder = nil;
    for (i = mode == 2 || plan->byte_weight != 0u ? 9 : 0;
            i < (params.fused_output ? 9u : 10u); ++i) {
        pipeline = plan->pipelines[plan->view.build_pass_count+
            (i == 0 || plan->byte_weight != 0u ? 0 : i == 9 ? (mode == 0 ? 2 :
                mode == 1 ? 3 : 4) : 1)];
        if (i < 9u && params.fused_output && params.opaque &&
                params.source_split == pixels && plan->view.batch == NULL &&
                [plan->pipelines count] == plan->view.build_pass_count + 7u) {
            pipeline = plan->pipelines[plan->view.build_pass_count +
                                       (i == 0 ? 5u : 6u)];
        }
        params.step = i == 0 ? 0 : (uint32_t)(i-1);
        stages = plan->view.batch != NULL && mode != 2 ? 2 : 1;
        for (stage = 0; stage < stages; ++stage) {
            params.batch_stage = stages == 2 ? (uint32_t)stage+1 : 0;
            if (encoder == nil) {
                encoder = [commands computeCommandEncoder];
                if (encoder == nil) {
                    status = SIXEL_BAD_ALLOCATION;
                    goto end;
                }
                for (y = 0; y < 19; ++y) {
                    if (y == 4) continue;
                    if (y == 0 && prefix != nil) {
                        [encoder setBuffer:prefix offset:0 atIndex:0];
                    } else if (y == 13) {
                        [encoder setBuffer:workspace offset:0 atIndex:y];
                    } else if (y == 9 || y == 10) {
                        [encoder setBuffer:y == 9
                            ? retained_rgb : retained_valid offset:0 atIndex:y];
                    } else if ((y == 11 || y == 15) && direct) {
                        [encoder setBuffer:y == 11
                            ? frame_indexes : frame_skip offset:0 atIndex:y];
                    } else {
                        [encoder setBuffer:plan->buffers[y] offset:0 atIndex:y];
                    }
                }
                if (i < 9u || plan->byte_weight != 0u)
                    [encoder setBuffer:plan->buffers[0] offset:0 atIndex:19];
            }
            [encoder setComputePipelineState:pipeline];
            if (plan->byte_weight != 0u) {
                cost = plan->cost;
                cost.width = params.width;
                cost.height = params.height;
                cost.ncolors = params.ncolors;
                cost.keycolor = params.keycolor;
                cost.delta = params.delta;
                cost.diffuse_kept = request->delta.error_mode ==
                    SIXEL_6DELTA_ERROR_DIFFUSE;
                cost.weight = plan->byte_weight;
                cost.opaque = params.opaque;
                cost.source_split = params.source_split;
                cost.retained_stride = params.retained_stride;
                cost.retained_x = params.retained_x;
                cost.retained_y = params.retained_y;
                /* Staggered bands need one more segment on the right. */
                cost.segments = (params.width - 1u) / SIXEL_COST_METAL_SEGMENT +
                    2u;
                cost.gate = params.threshold != 0u;
                [encoder setBytes:&cost length:sizeof(cost) atIndex:4];
                [encoder setBytes:&params length:sizeof(params) atIndex:5];
                /* These threads run long. Small groups reach every core. */
                [encoder dispatchThreads:MTLSizeMake((size_t)cost.segments *
                        ((params.height - 1u) / 6u + 1u), 1, 1)
                    threadsPerThreadgroup:MTLSizeMake(
                        [pipeline threadExecutionWidth], 1, 1)];
                continue;
            }
            [encoder setBytes:&params length:sizeof(params) atIndex:4];
            count = i == 0 || i == 9 || plan->view.batch != NULL ? pixels
                : (size_t)params.tiles_x*((params.height+63)/64)*1024;
            threads = [pipeline maxTotalThreadsPerThreadgroup];
            if (threads > 128) threads = 128;
            if (plan->inline_lookup && i < 9) {
                /* Full SIMD groups participate even at the image edge. */
                threads -= threads % 32u;
                [encoder dispatchThreadgroups:
                    MTLSizeMake((count - 1u) / threads + 1u, 1, 1)
                    threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
            } else {
                [encoder dispatchThreads:MTLSizeMake(count, 1, 1)
                    threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
            }
            if (stages == 2) {
                [encoder endEncoding];
                encoder = nil;
            }
            if (stages == 2 && stage == 0) {
                status = lso2_gpu_encode_batch(plan, commands, workspace);
                if (status != SIXEL_OK) goto end;
            }
        }
    }
    [encoder endEncoding];
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0u;
    [commands commit];
    [commands waitUntilCompleted];
    if (trace_wait) {
        wait_path = "lso2.8bit.resolve";
        if (mode != 2) {
            wait_path = binding_view.needs_build
                ? "lso2.8bit.rebuild" : "lso2.8bit.reuse";
        }
        sixel_gpu_metal_trace_wait(commands, wait_path, submitted,
                                   sixel_gpu_metal_host_tick());
        fprintf(stderr, "LSXGPU3|dither=lso2|input_copy_bytes=%"
            SIXEL_PRI_SIZE "|inline_lookup=%d\n",
            SIXEL_PRINTF_SIZE(input_bytes), plan->inline_lookup);
    }
    sixel_gpu_statistics_record_metal(commands);
    status = [commands status] == MTLCommandBufferStatusCompleted
        ? SIXEL_OK : SIXEL_RUNTIME_ERROR;
    if (status == SIXEL_OK && *(uint32_t *)[plan->buffers[14] contents])
        status = SIXEL_BAD_ARGUMENT;
    if (status == SIXEL_OK && request->cancel != NULL &&
            request->cancel(request->cancel_context))
        status = SIXEL_INTERRUPTED;
    if (status == SIXEL_OK && mode != 1 && !direct) {
        memcpy(request->result->indexes, [plan->buffers[11] contents], pixels);
        memcpy(request->result->skip, [plan->buffers[15] contents], pixels);
    }
end:
    [prefix release];
    /* Uncommitted command buffers have no GPU work to drain. Submitted work
     * is always drained above before releasing the exclusive lookup lease. */
    finish = SIXEL_OK;
    if (binding != NULL) {
        finish = binding->vtbl->finish(binding, status);
        binding->vtbl->unref(binding);
    }
    return status != SIXEL_OK ? status : finish;
}

static SIXELSTATUS
lso2_gpu_run(sixel_gpu_dither_plan_interface_t *self,
    sixel_gpu_dither_run_request_t const *request)
{
    lso2_gpu_plan_t *plan;
    SIXELSTATUS status;

    plan = (lso2_gpu_plan_t *)self;
    if (sixel_atomic_fetch_add_u32(&plan->busy, 1) != 0) {
        (void)sixel_atomic_fetch_sub_u32(&plan->busy, 1);
        return SIXEL_LOGIC_ERROR;
    }
    @autoreleasepool { status = lso2_gpu_run_impl(plan, request, 0); }
    (void)sixel_atomic_fetch_sub_u32(&plan->busy, 1);
    return status;
}

/* Facets share the frozen plan but have independent reference ownership.
 * A live solution holds busy until its final release, even after resolve. */
static lso2_gpu_plan_t *
lso2_gpu_from_deferred(sixel_gpu_dither_deferred_interface_t const *self)
{
    return (lso2_gpu_plan_t *)((char *)self - offsetof(lso2_gpu_plan_t, deferred));
}

static lso2_gpu_plan_t *
lso2_gpu_from_solution(sixel_gpu_dither_solution_interface_t const *self)
{
    return (lso2_gpu_plan_t *)((char *)self - offsetof(lso2_gpu_plan_t, solution));
}

static void
lso2_gpu_deferred_ref(sixel_gpu_dither_deferred_interface_t *self)
{
    lso2_gpu_plan_ref(&lso2_gpu_from_deferred(self)->iface);
}

static void
lso2_gpu_deferred_unref(sixel_gpu_dither_deferred_interface_t *self)
{
    lso2_gpu_plan_unref(&lso2_gpu_from_deferred(self)->iface);
}

static void
lso2_gpu_solution_ref(sixel_gpu_dither_solution_interface_t *self)
{
    (void)sixel_atomic_fetch_add_u32(&lso2_gpu_from_solution(self)->solution_ref,
        1);
}

static void
lso2_gpu_solution_unref(sixel_gpu_dither_solution_interface_t *self)
{
    lso2_gpu_plan_t *plan;

    plan = lso2_gpu_from_solution(self);
    if (sixel_atomic_fetch_sub_u32(&plan->solution_ref, 1) != 1) return;
    (void)sixel_atomic_fetch_sub_u32(&plan->busy, 1);
    lso2_gpu_plan_unref(&plan->iface);
}

static SIXELSTATUS
lso2_gpu_solution_description(sixel_gpu_dither_solution_interface_t const *self,
    sixel_indexed_frame_description_t *description)
{
    if (self == NULL || description == NULL) return SIXEL_BAD_ARGUMENT;
    *description = lso2_gpu_from_solution(self)->output;
    return SIXEL_OK;
}

static SIXELSTATUS
lso2_gpu_solve(sixel_gpu_dither_deferred_interface_t *self,
    sixel_gpu_dither_solve_request_t const *request,
    sixel_gpu_dither_solution_interface_t **solution)
{
    lso2_gpu_plan_t *plan;
    sixel_gpu_dither_run_request_t run;
    SIXELSTATUS status;

    if (self == NULL || request == NULL || solution == NULL)
        return SIXEL_BAD_ARGUMENT;
    *solution = NULL;
    plan = lso2_gpu_from_deferred(self);
    if (sixel_atomic_fetch_add_u32(&plan->busy, 1) != 0) {
        (void)sixel_atomic_fetch_sub_u32(&plan->busy, 1);
        return SIXEL_LOGIC_ERROR;
    }
    memset(&run, 0, sizeof(run));
    run.source = request->source;
    run.logger = request->logger;
    run.cancel = request->cancel;
    run.cancel_context = request->cancel_context;
    @autoreleasepool { status = lso2_gpu_run_impl(plan, &run, 1); }
    if (status == SIXEL_OK) {
        plan->solution_ref = 1;
        plan->consumed = 0;
        lso2_gpu_plan_ref(&plan->iface);
        *solution = &plan->solution;
    } else {
        (void)sixel_atomic_fetch_sub_u32(&plan->busy, 1);
    }
    return status;
}

static SIXELSTATUS
lso2_gpu_resolve(sixel_gpu_dither_solution_interface_t *self,
    sixel_gpu_dither_resolve_request_t const *request)
{
    lso2_gpu_plan_t *plan;
    sixel_gpu_dither_run_request_t run;
    lso2_gpu_params_t params;
    SIXELSTATUS status;

    if (self == NULL || request == NULL) return SIXEL_BAD_ARGUMENT;
    plan = lso2_gpu_from_solution(self);
    if (sixel_atomic_fetch_add_u32(&plan->consumed, 0) != 0)
        return SIXEL_LOGIC_ERROR;
    memset(&run, 0, sizeof(run));
    run.result = request->result;
    run.baseline = request->baseline;
    run.delta = request->delta;
    run.logger = request->logger;
    run.cancel = request->cancel;
    run.cancel_context = request->cancel_context;
    status = lso2_gpu_validate(plan, &run, &params);
    if (status != SIXEL_OK) return status;
    if (sixel_atomic_fetch_add_u32(&plan->consumed, 1) != 0) {
        (void)sixel_atomic_fetch_sub_u32(&plan->consumed, 1);
        return SIXEL_LOGIC_ERROR;
    }
    @autoreleasepool { status = lso2_gpu_run_impl(plan, &run, 2); }
    return status;
}

static SIXELSTATUS
lso2_gpu_get_deferred(sixel_gpu_dither_plan_interface_t const *self,
    sixel_gpu_dither_deferred_interface_t **deferred)
{
    lso2_gpu_plan_t *plan;

    if (self == NULL || deferred == NULL) return SIXEL_BAD_ARGUMENT;
    plan = (lso2_gpu_plan_t *)self;
    /* Every byte-cost choice depends on the retained color. */
    if (plan->byte_weight != 0u) return SIXEL_FEATURE_ERROR;
    lso2_gpu_plan_ref(&plan->iface);
    *deferred = &plan->deferred;
    return SIXEL_OK;
}

static sixel_gpu_dither_deferred_vtbl_t const lso2_gpu_deferred_vtbl = {
    lso2_gpu_deferred_ref, lso2_gpu_deferred_unref, lso2_gpu_solve
};

static sixel_gpu_dither_solution_vtbl_t const lso2_gpu_solution_vtbl = {
    lso2_gpu_solution_ref, lso2_gpu_solution_unref, lso2_gpu_solution_description,
    lso2_gpu_resolve
};

static sixel_gpu_dither_plan_vtbl_t const lso2_gpu_plan_vtbl = {
    lso2_gpu_plan_ref, lso2_gpu_plan_unref, lso2_gpu_run, lso2_gpu_get_deferred
};

static SIXELSTATUS
lso2_gpu_prepare_impl(sixel_allocator_t *allocator,
    sixel_dither_policy_prepare_request_t const *configuration,
    sixel_gpu_dither_prepare_request_t const *request,
    uint32_t byte_weight, sixel_gpu_dither_plan_interface_t **result)
{
    lso2_gpu_plan_t *plan;
    sixel_dither_perturb_t perturb;
    double margin;
    sixel_palette_t *palette;
    sixel_palette_entries_request_t entries;
    sixel_wire_palette_view_t wire;
    sixel_lookup_execution_request_t lookup_request;
    sixel_gpu_lookup_binding_interface_t *warm_binding;
    id<MTLDevice> device;
    /* Order matches the six sends in the iterate kernel. */
    static int const offsets[][2] = {
        { 1, 0 }, { 4, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 }, { 0, 4 }
    };
    int sx, sy, direction;
    unsigned int packed, tap, sender_bucket;
    unsigned char colors[768], phase[4096];
    uint32_t positions[4096], counts[4];
    float weights[6 * 256], ratio;
    double gain;
    size_t lengths[19], pixels, i, j, k, x, y, bucket, tile, tile_x, tile_y;
    SIXELSTATUS status;

    if (request->device == NULL || request->lookup == NULL ||
            request->output.palette == NULL || request->output.width < 1 ||
            request->output.height < 1 || request->working_palette == NULL)
        return SIXEL_BAD_ARGUMENT;
    if (request->pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            request->colorspace != SIXEL_COLORSPACE_SRGB ||
            /* The cost kernel has one scan of its own. */
            (request->scan != SIXEL_SCAN_SERPENTINE && byte_weight == 0u))
        return SIXEL_FEATURE_ERROR;
    device = sixel_gpu_metal_device(request->device);
    if (device == nil) return SIXEL_FEATURE_ERROR;
    pixels = (size_t)request->output.width*request->output.height;
    if (pixels > UINT32_MAX || pixels > SIZE_MAX/16 ||
            pixels*16 > [device maxBufferLength]) return SIXEL_BAD_ARGUMENT;
    status = sixel_wire_palette_get_view(request->output.palette, &wire);
    if (status != SIXEL_OK) return status;
    if (wire.count != (size_t)configuration->options.ncolors || wire.count > 256
            || wire.count <= (size_t)request->output.keycolor_reserved ||
            request->output.keycolor_reserved !=
                configuration->options.keycolor_reserved ||
            (request->output.keycolor_reserved &&
                request->output.keycolor != (int)wire.count-1))
        return SIXEL_BAD_ARGUMENT;
    for (i = 0; i < wire.count; ++i)
        memcpy(colors+3*i, wire.colors[i].emitted_rgb, 3);
    plan = sixel_allocator_calloc(allocator, 1, sizeof(*plan));
    if (plan == NULL) return SIXEL_BAD_ALLOCATION;
    plan->iface.vtbl = &lso2_gpu_plan_vtbl;
    plan->deferred.vtbl = &lso2_gpu_deferred_vtbl;
    plan->solution.vtbl = &lso2_gpu_solution_vtbl;
    plan->ref = 1;
    plan->allocator = allocator;
    sixel_allocator_ref(allocator);
    plan->device = request->device;
    plan->device->vtbl->ref(plan->device);
    plan->byte_weight = byte_weight;
    plan->output = request->output;
    sixel_wire_palette_ref(plan->output.palette);
    palette = NULL;
    status = sixel_palette_factory_new(allocator, (void **)&palette);
    if (status != SIXEL_OK) goto end;
    entries.entries = colors;
    entries.colors = (unsigned int)wire.count;
    entries.depth = 3;
    status = palette->vtbl->init_entries(palette, &entries);
    if (status != SIXEL_OK) goto end;
    memset(&lookup_request, 0, sizeof(lookup_request));
    lookup_request.working_palette = palette;
    lookup_request.ncolors = (unsigned int)wire.count-
        (request->output.keycolor_reserved != 0);
    lookup_request.pixelformat = request->pixelformat;
    lookup_request.colorspace = request->colorspace;
    lookup_request.query_kind = SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL;
    /* The cost kernel queries one color at a time. */
    lookup_request.allow_batch = plan->byte_weight == 0u;
    status = request->lookup->vtbl->prepare(request->lookup, &lookup_request,
        request->device, &plan->lookup);
    if (status == SIXEL_FEATURE_ERROR && !lookup_request.allow_batch) {
        /* An inline batch program also carries the point query. */
        lookup_request.allow_batch = 1;
        status = request->lookup->vtbl->prepare(request->lookup,
            &lookup_request, request->device, &plan->lookup);
    }
    if (status != SIXEL_OK) goto end;
    if (plan->lookup == NULL) { status = SIXEL_LOGIC_ERROR; goto end; }
    status = plan->lookup->vtbl->describe(plan->lookup, &plan->view);
    if (status != SIXEL_OK) goto end;
    if (plan->view.program_format == NULL ||
            strcmp(plan->view.program_format, "metal.lookup-rgb8.v1") ||
            plan->view.query_kind != SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL) {
        status = SIXEL_FEATURE_ERROR;
        goto end;
    }
    if (plan->view.chunks == NULL || plan->view.chunk_count == 0 ||
            plan->view.ncolors != lookup_request.ncolors ||
            plan->view.palette_size < lookup_request.ncolors*3 ||
            plan->view.palette == NULL || plan->view.workspace_size == 0 ||
            plan->view.palette_size > [device maxBufferLength] ||
            plan->view.workspace_size > [device maxBufferLength] ||
            plan->view.constants_size > [device maxBufferLength] ||
            (plan->view.constants_size && plan->view.constants == NULL) ||
            (plan->view.build_pass_count && plan->view.build_passes == NULL)) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    if (memcmp(plan->view.palette, colors, lookup_request.ncolors*3) != 0) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    plan->inline_lookup = plan->view.batch != NULL &&
        plan->view.chunks[0] != NULL &&
        strcmp(plan->view.chunks[0],
               SIXEL_METAL_LOOKUP_INLINE_V1) == 0;
    if (plan->inline_lookup) plan->view.batch = NULL;
    if (plan->byte_weight != 0u && plan->view.batch != NULL) {
        status = SIXEL_FEATURE_ERROR;
        goto end;
    }
    sixel_dither_perturb_init(&perturb,
        configuration->options.method_for_diffuse == SIXEL_DIFFUSE_FS
            ? configuration->options.diffusion_perturb : 0.0f,
        configuration->options.diffusion_perturb_seed);
    margin = (configuration->options.clamp_threshold - 1.0) * 255.0;
    plan->cost.clamp_policy = (uint32_t)configuration->options.clamp_policy;
    plan->cost.deadzone = (float)configuration->options.diffusion_deadzone;
    plan->cost.clamp_lower = (float)-margin;
    plan->cost.clamp_upper = (float)(255.0 + margin);
    plan->cost.perturb_seed = perturb.seed;
    plan->cost.perturb_amp[0] = (uint32_t)perturb.amp[0];
    plan->cost.perturb_amp[1] = (uint32_t)perturb.amp[1];
    status = lso2_gpu_compile(device, &plan->view, plan->inline_lookup,
        plan->byte_weight != 0u, configuration->options.method_for_diffuse,
        perturb.enabled != 0, &plan->pipelines);
    if (status != SIXEL_OK) goto end;
    /* Reserve lookup capacity during preparation. No builder is submitted,
     * so an unbuilt cache must not be marked valid by this temporary lease. */
    warm_binding = NULL;
    status = plan->lookup->vtbl->begin(plan->lookup, &warm_binding);
    if (status != SIXEL_OK) goto end;
    if (warm_binding == NULL) { status = SIXEL_LOGIC_ERROR; goto end; }
    status = warm_binding->vtbl->finish(warm_binding, SIXEL_INTERRUPTED);
    warm_binding->vtbl->unref(warm_binding);
    if (status != SIXEL_OK) goto end;
    memset(lengths, 0, sizeof(lengths));
    lengths[0] = pixels*3; lengths[1] = plan->view.palette_size;
    if (plan->byte_weight == 0u)
        lengths[2] = lengths[3] = pixels * 4u * sizeof(uint32_t);
    lengths[18] = 1024 * sizeof(uint32_t);
    lengths[5] = sizeof(phase); lengths[6] = sizeof(positions);
    lengths[7] = sizeof(weights); lengths[8] = pixels;
    lengths[9] = pixels*3; lengths[10] = lengths[11] = pixels;
    lengths[12] = plan->view.constants_size ? plan->view.constants_size : 1;
    lengths[14] = 4; lengths[15] = pixels;
    if (plan->view.batch != NULL) {
        lengths[16] = pixels*16;
        lengths[17] = pixels*4;
    }
    lso2_gpu_borrow(plan, device, lengths);
    if (plan->queue == nil) plan->queue = [device newCommandQueue];
    for (i = 0; i < 19; ++i) {
        if (lengths[i] == 0 || plan->buffers[i] != nil) continue;
        plan->buffers[i] = [device newBufferWithLength:lengths[i]
            options:MTLResourceStorageModeShared];
        if (plan->buffers[i] == nil) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
    }
    if (plan->queue == nil) { status = SIXEL_BAD_ALLOCATION; goto end; }
#if __has_include(<Metal/MTLResidencySet.h>)
    if (@available(macOS 15.0, iOS 18.0, *)) {
        if (plan->residual_residency == nil && plan->byte_weight == 0u &&
                [plan->buffers[2] length] <= 40u * 1024u * 1024u &&
                [plan->buffers[3] length] <= 40u * 1024u * 1024u) {
            /* Request residency while the indexed plan is being prepared. */
            plan->residual_residency =
                sixel_gpu_metal_new_residency_set(device);
            /* Paravirtual devices can run the kernel without a set.
             * A message to nil would count a request that never ran. */
            if (plan->residual_residency != nil) {
                [plan->residual_residency addAllocation:plan->buffers[2]];
                [plan->residual_residency addAllocation:plan->buffers[3]];
                [plan->residual_residency commit];
                [plan->residual_residency requestResidency];
                (void)sixel_atomic_fetch_add_u32(
                    &lso2_gpu_residency_requests, 1);
            }
        }
    }
#endif
    memset(counts, 0, sizeof(counts));
    for (i = 0; i < 4096; ++i) {
        if (plan->view.batch == NULL && lookup_request.ncolors > 32u) {
            /* Visit Morton-ordered 8x8 tiles within each phase so the
             * lookup bounds cover nearby pixels of the same generation. */
            tile = i / 64u;
            tile_x = (tile & 1u) | ((tile >> 1u) & 2u) |
                     ((tile >> 2u) & 4u);
            tile_y = ((tile >> 1u) & 1u) | ((tile >> 2u) & 2u) |
                     ((tile >> 3u) & 4u);
            x = tile_x * 8u + i % 8u;
            y = tile_y * 8u + (i / 8u) % 8u;
        } else {
            x = i % 64u;
            y = i / 64u;
        }
        bucket = sixel_bn64[((y + 7) & 63u) * 64u + ((x + 43) & 63u)] / 64u;
        if (counts[bucket] >= 1024) {
            status = SIXEL_LOGIC_ERROR;
            goto end;
        }
        phase[y * 64u + x] = (unsigned char)bucket;
        packed = (uint32_t)(y * 64u + x);
        /* The rank tile repeats on even boundaries, so the sender
         * phase and serpentine direction depend only on this position. */
        for (tap = 0; tap < sizeof(offsets) / sizeof(*offsets); ++tap) {
            sy = (int)y - offsets[tap][1];
            direction = (sy & 1) ? -1 : 1;
            sx = (int)x - direction * offsets[tap][0];
            sender_bucket = sixel_bn64[
                ((((unsigned int)sy + 7u) & 63u) * 64u) +
                (((unsigned int)sx + 43u) & 63u)] / 64u;
            if (sender_bucket < bucket) packed |= 1u << (12u + tap);
        }
        positions[bucket * 1024u + counts[bucket]++] = packed;
    }
    memset(weights, 0, sizeof(weights));
    k = 0;
    for (i = 0; i < 256; ++i) {
        gain = 1.0;
        if (configuration->options.lso2_gain ==
                SIXEL_LSO2_GAIN_SMALL_ERROR) {
            while (k+2 < sizeof(lso2_gpu_gain_knots)/sizeof(*lso2_gpu_gain_knots)
                    && (double)i > lso2_gpu_gain_knots[k+1][0]) ++k;
            gain = lso2_gpu_gain_knots[k][1] +
                (lso2_gpu_gain_knots[k+1][1]-lso2_gpu_gain_knots[k][1]) *
                ((double)i-lso2_gpu_gain_knots[k][0]) /
                (lso2_gpu_gain_knots[k+1][0]-lso2_gpu_gain_knots[k][0]);
        }
        for (j = 0; j < 6; ++j) {
            /* Preserve the measured float ratio, then one double gain and
             * one float rounding. No coefficient row is edited by hand. */
            ratio = (float)lso2_gpu_ratios[i][j]/(float)lso2_gpu_ratios[i][6];
            weights[j * 256u + i] = (float)((double)ratio * gain);
        }
    }
    memcpy([plan->buffers[1] contents], plan->view.palette,
        plan->view.palette_size);
    memcpy([plan->buffers[5] contents], phase, sizeof(phase));
    memcpy([plan->buffers[6] contents], positions, sizeof(positions));
    memcpy([plan->buffers[7] contents], weights, sizeof(weights));
    if (plan->view.constants_size)
        memcpy([plan->buffers[12] contents], plan->view.constants,
            plan->view.constants_size);
    plan->params.width = (uint32_t)request->output.width;
    plan->params.height = (uint32_t)request->output.height;
    plan->params.ncolors = lookup_request.ncolors;
    plan->params.tiles_x = (plan->params.width+63)/64;
    plan->params.keycolor = (uint32_t)request->output.keycolor;
    *result = &plan->iface;
    status = SIXEL_OK;
end:
    if (palette != NULL) palette->vtbl->unref(palette);
    if (status != SIXEL_OK) lso2_gpu_plan_unref(&plan->iface);
    return status;
}

SIXELSTATUS
sixel_dither_cost_gpu_metal_prepare(sixel_allocator_t *allocator,
    sixel_dither_policy_prepare_request_t const *configuration,
    sixel_gpu_dither_prepare_request_t const *request,
    sixel_gpu_dither_plan_interface_t **result)
{
    SIXELSTATUS status;

    *result = NULL;
    if (configuration->options.delta_byte_weight == 0u)
        return SIXEL_FEATURE_ERROR;
    @autoreleasepool {
        status = lso2_gpu_prepare_impl(allocator, configuration, request,
            configuration->options.delta_byte_weight, result);
    }
    return status;
}

SIXELSTATUS
sixel_dither_lso2_gpu_metal_prepare(sixel_allocator_t *allocator,
    sixel_dither_policy_prepare_request_t const *configuration,
    sixel_gpu_dither_prepare_request_t const *request,
    sixel_gpu_dither_plan_interface_t **result)
{
    SIXELSTATUS status;

    @autoreleasepool {
        status = lso2_gpu_prepare_impl(allocator, configuration, request, 0u,
            result);
    }
    return status;
}

#endif /* defined(HAVE_METAL) */
