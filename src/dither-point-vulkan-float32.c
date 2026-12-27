/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_VULKAN)
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "compat_stub.h"
#include "dither-common-pipeline.h"
#include "dither-point-vulkan-float32.h"
#include "dither-policy-bluenoise-cpu-8bit.h"
#include "bluenoise_64x64.h"
#include "gpu-compute-vulkan.h"
#include "palette-resident-vulkan-8bit.h"
#include "filter-sample.h"
#include "palette-resident.h"
#include "gpu-palette-vulkan.h"
#include "lso2-device-coefficients.h"
#include "loader-common.h"
#include "options.h"
#include "pixelformat.h"

/* Each method owns its pipeline. The submission gate protects the shared
 * staging space through the fence wait and the last host read. */
typedef struct {
    uint32_t count, colors, width;
    float strength;
    uint32_t policy, edge, refine, dist2;
    uint32_t seeds[256], links[256], extended;
    float chroma, scale;
    uint32_t luma, key, queries;
} vk_point_params_t;

typedef struct {
    int method;
    char const *entry;
    sixel_vk_compute_t pipeline;
} vk_point_kernel_t;

static char const *const vk_point_source[] = {
#include "generated-vulkan/dither-map-vulkan-float32-shader.inc.h"
#include "generated-vulkan/dither-point-vulkan-float32-shader.inc.h"
};
static sixel_vk_submission_t vk_point_submission =
    SIXEL_VK_SUBMISSION_INITIALIZER;
enum {
    POINT_PIXELS, POINT_PALETTE, POINT_PARAMS, POINT_RESULT, POINT_BLUE,
    POINT_LOOKUP, POINT_DIFFUSION, POINT_A, POINT_B, POINT_BUFFERS
};
static sixel_vk_buffer_t vk_point_buffers[POINT_BUFFERS];

/* The fixed prefix matches the std430 BlueNoise block. The packed map
 * follows the weights on the GPU. The CPU reads the original map instead. */
typedef struct {
    uint32_t rgb, width, height, size;
    float tile[64 * 64], weights[256];
} vk_blue_table_t;

typedef struct {
    vk_blue_table_t table;
    unsigned char const *gradient;
} vk_blue_data_t;

static SIXELSTATUS
vk_blue_init(vk_blue_data_t *blue,
    sixel_gpu_bluenoise_rgbf32_request_t const *request)
{
    sixel_dither_policy_options_t const *options;
    vk_blue_table_t *table;
    float factor;
    int i;

    options = request->options;
    factor = options->bluenoise_gradient_factor;
    if (!isfinite(factor)) return SIXEL_BAD_ARGUMENT;
    if (options->bluenoise_size != 64) return SIXEL_FEATURE_ERROR;
    table = &blue->table;
    table->rgb = options->bluenoise_channel_rgb != 0;
    /* Fold both taps and the signed phase into one periodic tile. The
     * original float normalization must precede addition of the taps. */
    for (i = 0; i < 4096; ++i)
        table->tile[i] = sixel_bluenoise_sample(i % 64, i / 64,
            (unsigned int)options->bluenoise_phase_x,
            (unsigned int)options->bluenoise_phase_y, 0, 0);
    table->width = table->height = table->size = 0;
    if (factor <= 0.0f || !request->gradient || !request->gradient_size ||
            request->gradient_width <= 0 || request->gradient_height <= 0)
        return SIXEL_OK;
    /* The shader addresses gradient codes with a 32-bit linear index. */
    if ((uint32_t)request->gradient_width >
            UINT32_MAX / (uint32_t)request->gradient_height ||
            request->gradient_size > UINT32_MAX - sizeof(*table) - 3u)
        return SIXEL_BAD_ARGUMENT;
    table->width = (uint32_t)request->gradient_width;
    table->height = (uint32_t)request->gradient_height;
    table->size = (uint32_t)request->gradient_size;
    blue->gradient = request->gradient;
    /* Preserve CPU powf rounding without evaluating a power per pixel. */
    table->weights[0] = 1.0f;
    for (i = 1; i < 255; ++i)
        table->weights[i] = 1.0f - powf((float)i / 255.0f, factor);
    table->weights[255] = 0.0f;
    return SIXEL_OK;
}

/* Resolve only overlapping intervals or FP32 overflow. Rebuild the query
 * from the original coordinates, then follow the CPU exhaustive lookup's
 * double accumulation and strict comparison for first-register ties. */
static int
vk_point_recheck(int method, vk_point_params_t const *params, uint32_t id,
    float const *pixel, float const *palette, vk_blue_data_t const *blue)
{
    uint32_t x, y, phase, c, i, offset, channel;
    float query[3], noise, weight;
    double best, distance, gap;
    int index;

    x = id % params->width;
    y = id / params->width;
    weight = 1.0f;
    if (blue && x < blue->table.width && y < blue->table.height) {
        offset = y * blue->table.width + x;
        if (offset < blue->table.size)
            weight = blue->table.weights[blue->gradient[offset]];
    }
    for (c = 0; c < 3u; ++c) {
        noise = 0.0f;
        if (method == SIXEL_DIFFUSE_A_DITHER) {
            phase = (x + c * 67u + y * 236u) * 119u;
            noise = (float)(phase & 255u) / 128.0f - 1.0f;
        } else if (method == SIXEL_DIFFUSE_X_DITHER) {
            phase = ((x + c * 29u) ^ (y * 149u)) * 1234u;
            noise = (float)(phase & 511u) / 256.0f - 1.0f;
        } else if (blue) {
            channel = blue->table.rgb * (c + 1u);
            phase = ((y + 31u * channel) & 63u) * 64u +
                ((x + 17u * channel) & 63u);
            noise = blue->table.tile[phase];
        }
        noise = noise * params->strength * weight;
        query[c] = pixel[c] + noise * (32.0f / 255.0f);
    }
    best = DBL_MAX;
    index = -1;
    for (i = 0; i < params->colors; ++i) {
        distance = 0.0;
        for (c = 0; c < 3u; ++c) {
            gap = (double)query[c] - (double)palette[3u * i + c];
            if (c) gap *= params->scale;
            else gap *= params->luma;
            distance += gap * gap;
        }
        if (distance < best) {
            best = distance;
            index = (int)i;
        }
    }
    return index;
}

/* Keep the scalar layout identical to the shader's std430 block. */
typedef struct {
    uint32_t taps, serpentine, clamp_policy, lso;
    float margin, deadzone2, perturb;
    uint32_t seed;
    int32_t dx[12], dy[12];
    float weights[12], adaptive[6 * 256];
    uint32_t phases[4096], positions[4096];
} vk_diffusion_t;

typedef struct {
    int method, taps, denominator;
    int32_t dx[12], dy[12], numerator[12];
} vk_stencil_t;

static vk_stencil_t const vk_stencils[] = {
    { SIXEL_DIFFUSE_FS, 4, 16, {1,-1,0,1}, {0,1,1,1}, {7,3,5,1} },
    { SIXEL_DIFFUSE_ATKINSON, 6, 8,
        {1,2,-1,0,1,0}, {0,0,1,1,1,2}, {1,1,1,1,1,1} },
    { SIXEL_DIFFUSE_JAJUNI, 12, 48,
        {1,2,-2,-1,0,1,2,-2,-1,0,1,2}, {0,0,1,1,1,1,1,2,2,2,2,2},
        {7,5,3,5,7,5,3,1,3,5,3,1} },
    { SIXEL_DIFFUSE_STUCKI, 12, 42,
        {1,2,-2,-1,0,1,2,-2,-1,0,1,2}, {0,0,1,1,1,1,1,2,2,2,2,2},
        {8,4,2,4,8,4,2,1,2,4,2,1} },
    { SIXEL_DIFFUSE_BURKES, 7, 32,
        {1,2,-2,-1,0,1,2}, {0,0,1,1,1,1,1}, {8,4,2,4,8,4,2} },
    { SIXEL_DIFFUSE_SIERRA1, 3, 4, {1,-1,0}, {0,1,1}, {2,1,1} },
    { SIXEL_DIFFUSE_SIERRA2, 7, 16,
        {1,2,-2,-1,0,1,2}, {0,0,1,1,1,1,1}, {4,3,1,2,3,2,1} },
    { SIXEL_DIFFUSE_SIERRA3, 10, 32,
        {1,2,-2,-1,0,1,2,-1,0,1}, {0,0,1,1,1,1,1,2,2,2},
        {5,3,2,4,5,4,2,2,3,2} },
    { SIXEL_DIFFUSE_LSO2, 6, 1,
        {1,4,-1,0,1,0}, {0,0,1,1,1,4}, {0} }
};

static void
vk_lso_weights(float *table, int attenuate)
{
    unsigned int i, k, tap;
    double gain;
    float ratio;

    k = 0;
    for (i = 0; i < 256; ++i) {
        gain = 1.0;
        if (attenuate) {
            while (k + 2 < sizeof(lso2_gpu_gain_knots) /
                    sizeof(*lso2_gpu_gain_knots) &&
                    i > lso2_gpu_gain_knots[k + 1][0]) ++k;
            gain = lso2_gpu_gain_knots[k][1] +
                (lso2_gpu_gain_knots[k + 1][1] - lso2_gpu_gain_knots[k][1]) *
                ((double)i - lso2_gpu_gain_knots[k][0]) /
                (lso2_gpu_gain_knots[k + 1][0] - lso2_gpu_gain_knots[k][0]);
        }
        for (tap = 0; tap < 6; ++tap) {
            ratio = (float)lso2_gpu_ratios[i][tap] /
                (float)lso2_gpu_ratios[i][6];
            table[tap * 256 + i] = (float)((double)ratio * gain);
        }
    }
}

static SIXELSTATUS
vk_diffusion_prepare(vk_diffusion_t *d, sixel_gpu_palette_request_t const *r)
{
    sixel_dither_policy_options_t const *o;
    vk_stencil_t const *s;
    uint32_t i, phase, counts[4] = {0};
    int offset, scan;
    float deadzone;

    switch (r->method_for_diffuse) {
    case SIXEL_DIFFUSE_FS:
        o = r->fs_fp32_options;
        offset = r->fs_fp32_target_offset;
        break;
    case SIXEL_DIFFUSE_ATKINSON:
        o = r->atkinson_fp32_options;
        offset = r->atkinson_fp32_target_offset;
        break;
    case SIXEL_DIFFUSE_JAJUNI:
        o = r->jajuni_fp32_options;
        offset = r->jajuni_fp32_target_offset;
        break;
    case SIXEL_DIFFUSE_STUCKI:
        o = r->stucki_fp32_options;
        offset = r->stucki_fp32_target_offset;
        break;
    case SIXEL_DIFFUSE_BURKES:
        o = r->burkes_fp32_options;
        offset = r->burkes_fp32_target_offset;
        break;
    case SIXEL_DIFFUSE_SIERRA1:
        o = r->sierra1_fp32_options;
        offset = r->sierra1_fp32_target_offset;
        break;
    case SIXEL_DIFFUSE_SIERRA2:
        o = r->sierra2_fp32_options;
        offset = r->sierra2_fp32_target_offset;
        break;
    case SIXEL_DIFFUSE_SIERRA3:
        o = r->sierra3_fp32_options;
        offset = r->sierra3_fp32_target_offset;
        break;
    case SIXEL_DIFFUSE_LSO2:
        o = r->lso2_fp32_options;
        offset = r->lso2_fp32_target_offset;
        break;
    default:
        return SIXEL_FEATURE_ERROR;
    }
    if (offset || !o) return SIXEL_FEATURE_ERROR;
    if (o->clamp_policy < SIXEL_DITHER_CLAMP_AUTO ||
            o->clamp_policy > SIXEL_DITHER_CLAMP_NONE ||
            !(o->clamp_threshold >= 1.0 && o->clamp_threshold <= 16.0))
        return SIXEL_BAD_ARGUMENT;
    for (s = vk_stencils; s->method != r->method_for_diffuse; ++s) {
        if (s + 1 == vk_stencils + sizeof(vk_stencils) / sizeof(*s))
            return SIXEL_FEATURE_ERROR;
    }
    d->lso = s->method == SIXEL_DIFFUSE_LSO2;
    scan = r->method_for_scan;
    if (scan == SIXEL_SCAN_AUTO)
        scan = d->lso ? SIXEL_SCAN_SERPENTINE : SIXEL_SCAN_RASTER;
    if (scan != SIXEL_SCAN_SERPENTINE && (d->lso || scan != SIXEL_SCAN_RASTER))
        return SIXEL_FEATURE_ERROR;
    d->serpentine = scan == SIXEL_SCAN_SERPENTINE;
    d->clamp_policy = (uint32_t)o->clamp_policy;
    d->margin = (float)(o->clamp_threshold - 1.0);
    deadzone = d->lso ? 0.0f : (float)(o->diffusion_deadzone / 255.0);
    d->deadzone2 = deadzone * deadzone;
    d->perturb = s->method == SIXEL_DIFFUSE_FS ? o->diffusion_perturb : 0.0f;
    if (!(d->perturb >= 0.0f && d->perturb <= 1.0f))
        return SIXEL_BAD_ARGUMENT;
    d->seed = (uint32_t)o->diffusion_perturb_seed;
    d->taps = (uint32_t)s->taps;
    for (i = 0; i < d->taps; ++i) {
        d->dx[i] = s->dx[i];
        d->dy[i] = s->dy[i];
        d->weights[i] = (float)s->numerator[i] / (float)s->denominator;
    }
    if (d->lso) {
        if (o->lso2_gain != SIXEL_LSO2_GAIN_STANDARD &&
                o->lso2_gain != SIXEL_LSO2_GAIN_SMALL_ERROR)
            return SIXEL_BAD_ARGUMENT;
        vk_lso_weights(d->adaptive,
            o->lso2_gain == SIXEL_LSO2_GAIN_SMALL_ERROR);
    }
    /* Translate the rank tile exactly as in the byte solver. */
    for (i = 0; i < 4096; ++i) {
        phase = sixel_bn64[((i / 64 + 7) & 63) * 64 + ((i + 43) & 63)] / 64u;
        if (counts[phase] == 1024) return SIXEL_BAD_INPUT;
        d->phases[i] = phase;
        d->positions[phase * 1024 + counts[phase]++] = i;
    }
    return SIXEL_OK;
}

/* Each builder uses the same six descriptor slots as the point shaders.
 * The small host trees and large device-built tables have separate slots
 * in the buffer cache so a read-only upload never stages an EDT volume. */
typedef struct {
    uint32_t jobs, passes, words;
    int packed;
} vk_lookup_plan_t;

static SIXELSTATUS
vk_lookup_prepare(vk_lookup_plan_t *plan, vk_point_params_t *p,
    sixel_gpu_palette_request_t const *r, float const *palette)
{
    uint32_t i, j, c, site;
    double value;
    int format;
    sixel_gpu_palette_request_t uniform;

    memset(plan, 0, sizeof(*plan));
    p->policy = r ? (uint32_t)r->lut_policy : SIXEL_LUT_POLICY_NONE;
    /* Match the exact AUTO selection for native float lookups. */
    if (p->policy == SIXEL_LUT_POLICY_AUTO)
        p->policy = SIXEL_LUT_POLICY_VPTREE;
    plan->words = 1;
    format = r ? r->pixelformat : SIXEL_PIXELFORMAT_RGBFLOAT32;
    p->chroma = -sixel_pixelformat_float_channel_min(format, 1);
    p->scale = 1.0f;
    p->luma = 1u;
    if (p->policy == SIXEL_LUT_POLICY_NONE) return SIXEL_OK;
    p->scale = 1.0f / sixel_pixelformat_float_channel_range(format, 1);
    for (i = 0; palette && i < p->colors * 3u; ++i) {
        if (!isfinite(palette[i])) return SIXEL_BAD_INPUT;
        if (i % 3 && p->chroma > 0.0f) {
            if (fabsf(palette[i]) > p->chroma) p->extended = 1;
        } else if (palette[i] < 0.0f || palette[i] > 1.0f) {
            p->extended = 1;
        }
    }
    if (p->extended) {
        /* An expanded FHEDT box changes the relative grid weights.
         * Exact policies can safely scan the original sites instead. */
        if (p->policy == SIXEL_LUT_POLICY_FHEDT) {
            sixel_helper_set_additional_message(
                "Vulkan FP32 FHEDT requires in-range palette sites.");
            return SIXEL_FEATURE_ERROR;
        }
        return SIXEL_OK;
    }
    plan->passes = 1;
    switch (p->policy) {
    case SIXEL_LUT_POLICY_EYTZINGER:
    case SIXEL_LUT_POLICY_VPTREE:
    case SIXEL_LUT_POLICY_RBC:
        plan->passes = 0;
        plan->packed = 1;
        plan->words = 2 * (p->colors + 1) + 10;
        break;
    case SIXEL_LUT_POLICY_ORDERED:
        plan->words = plan->jobs = p->colors * p->colors;
        break;
    case SIXEL_LUT_POLICY_BLOCKCULL:
        plan->jobs = (p->colors + 15u) / 16u;
        plan->words = plan->jobs * 6u;
        break;
    case SIXEL_LUT_POLICY_DELAUNAY:
        plan->jobs = p->colors;
        plan->words = p->colors * 9u;
        break;
    case SIXEL_LUT_POLICY_FHEDT:
        /* Named opponent spaces use a stronger lightness coefficient.
         * The integer ratio keeps grid costs and crossings exact. */
        uniform = *r;
        if (p->chroma > 0.0f && r->fhedt_weights[1] > 0.0 &&
                r->fhedt_weights[0] != r->fhedt_weights[1]) {
            p->luma = format == SIXEL_PIXELFORMAT_DIN99DFLOAT32 ? 2u : 3u;
            if (isfinite(r->fhedt_weights[0]) &&
                    r->fhedt_weights[0] == r->fhedt_weights[1] * p->luma)
                uniform.fhedt_weights[0] = r->fhedt_weights[1];
        }
        if (!sixel_gpu_palette_fhedt_is_supported(&uniform)) {
            sixel_helper_set_additional_message(
                "Vulkan FP32 FHEDT needs default or uniform weights "
                "and cache=0.");
            return SIXEL_FEATURE_ERROR;
        }
        p->edge = (uint32_t)r->fhedt_resolution;
        p->refine = (uint32_t)r->fhedt_refine;
        p->dist2 = (uint32_t)r->fhedt_use_dist2;
        plan->passes = 3;
        plan->jobs = p->edge * p->edge;
        plan->words = plan->jobs * p->edge * 2u;
        /* The most recently placed site heads each collision chain. */
        for (i = 0; i < p->colors; ++i) {
            site = 0;
            for (c = 0; c < 3; ++c) {
                value = palette[i * 3 + c];
                if (c && p->chroma > 0.0f)
                    value = (value + p->chroma) / (2.0 * p->chroma);
                site |= (uint32_t)(value * (p->edge - 1) + 0.5) << (8 * c);
            }
            p->seeds[i] = site;
            p->links[i] = 256;
            for (j = 0; j < i; ++j)
                if (p->seeds[j] == site) p->links[i] = j;
        }
        break;
    default:
        p->edge = p->policy == SIXEL_LUT_POLICY_6BIT ? 64u :
            p->policy == SIXEL_LUT_POLICY_5BIT ? 32u : 16u;
        plan->jobs = p->edge * p->edge * p->edge;
        if (p->policy == SIXEL_LUT_POLICY_CERTLUT) plan->jobs *= 9u;
        plan->words = 9u * plan->jobs;
        break;
    }
    return SIXEL_OK;
}

#if !defined(HAVE_METAL)
/* Record into the palette producer's submission. Its gate protects these
 * descriptors until completion. Bind the same lookup and diffusion kernels
 * as the staged path, taking the final palette count from the device. */
SIXELSTATUS
sixel_vk_resident_map(sixel_vk_runtime_t *runtime, VkCommandBuffer cmd,
    sixel_resident_float32_request_t const *r,
    sixel_resident_float32_fs_t const *fs,
    sixel_vk_buffer_t const *pixels, sixel_vk_buffer_t const *palette,
    sixel_vk_buffer_t const *result, sixel_vk_buffer_t const *mapped,
    float const *noise)
{
    static char const *const entries[] = {
        "map_none", "map_a_dither", "map_x_dither", "map_bluenoise",
        "diffuse", "build_lookup", "build_packed"
    };
    static sixel_vk_compute_t stages[7];
    static sixel_vk_buffer_t buffers[POINT_BUFFERS];
    static vk_diffusion_t diffusion;
    static vk_blue_table_t blue;
    sixel_vk_buffer_t const *bound[POINT_BUFFERS];
    size_t sizes[POINT_BUFFERS] = {0};
    sixel_gpu_palette_request_t request = {0};
    sixel_dither_policy_options_t options = {0};
    vk_point_params_t p = {0};
    vk_lookup_plan_t plan;
    VkBufferCopy copy = {0, sizeof(uint32_t), sizeof(uint32_t)};
    uint32_t i, step, kind, tiles, groups, builder;
    SIXELSTATUS status;

    p.count = r->grid->width * r->grid->height;
    p.width = r->grid->width;
    p.key = 256u;
    p.strength = r->strength;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.lut_policy = r->lookup;
    request.method_for_diffuse = r->diffuse;
    /* Reserve for the maximum number of entries. The builder reads the
     * actual count written by cover, which may have grown the palette. */
    p.colors = 256u;
    status = vk_lookup_prepare(&plan, &p, &request, NULL);
    if (status != SIXEL_OK) return SIXEL_FALSE;
    builder = plan.packed ? 6u : 5u;
    if (plan.packed) {
        plan.passes = plan.jobs = 1u;
        plan.words = 4u * p.colors + 4u;
    }
    kind = fs ? 4u : r->diffuse == SIXEL_DIFFUSE_A_DITHER ? 1u :
        r->diffuse == SIXEL_DIFFUSE_X_DITHER ? 2u :
        r->diffuse == SIXEL_DIFFUSE_BLUENOISE_DITHER ? 3u : 0u;
    sizes[POINT_PARAMS] = sizeof(p);
    sizes[POINT_LOOKUP] = plan.words * sizeof(uint32_t);
    sizes[POINT_BLUE] = kind == 3 ? sizeof(blue) : 4u;
    if (kind == 3) {
        blue.rgb = r->channel_rgb;
        memcpy(blue.tile, noise, sizeof(blue.tile));
    }
    if (fs) {
        request.method_for_scan = fs->scan;
        options.clamp_policy = fs->clamp;
        options.clamp_threshold = fs->threshold;
        options.diffusion_deadzone = fs->deadzone;
        options.diffusion_perturb = fs->perturb;
        options.diffusion_perturb_seed = fs->perturb_seed;
        request.fs_fp32_options = &options;
        status = vk_diffusion_prepare(&diffusion, &request);
        if (status != SIXEL_OK) return SIXEL_FALSE;
        sizes[POINT_DIFFUSION] = sizeof(diffusion);
        sizes[POINT_A] = sizes[POINT_B] = 12u * p.count;
    }
    bound[POINT_PIXELS] = pixels;
    bound[POINT_PALETTE] = palette;
    bound[POINT_RESULT] = mapped;
    for (i = 0; i < POINT_BUFFERS; ++i) {
        if (!sizes[i]) continue;
        status = sixel_vk_buffer_reserve_device_usage(runtime, buffers + i,
            sizes[i], VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        if (status != SIXEL_OK) return status;
        bound[i] = buffers + i;
    }
    status = sixel_vk_compute_create(runtime, stages + kind, vk_point_source,
        sizeof(vk_point_source) / sizeof(*vk_point_source), entries[kind],
        fs ? POINT_BUFFERS : POINT_DIFFUSION);
    if (status != SIXEL_OK) return status;
    status = sixel_vk_compute_bind(runtime, stages + kind, bound);
    if (status != SIXEL_OK) return status;
    if (plan.passes) {
        status = sixel_vk_compute_create(runtime, stages + builder,
            vk_point_source, sizeof(vk_point_source) / sizeof(*vk_point_source),
            entries[builder], POINT_DIFFUSION);
        if (status != SIXEL_OK) return status;
        status = sixel_vk_compute_bind(runtime, stages + builder, bound);
        if (status != SIXEL_OK) return status;
    }
    /* Leave the count word untouched until its device-to-device copy. */
    sixel_vk_record_barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    vkCmdUpdateBuffer(cmd, bound[POINT_PARAMS]->buffer, 0, 4, &p.count);
    vkCmdCopyBuffer(cmd, result->buffer, bound[POINT_PARAMS]->buffer, 1, &copy);
    vkCmdUpdateBuffer(cmd, bound[POINT_PARAMS]->buffer, 8, sizeof(p)-8,
        &p.width);
    if (kind == 3)
        vkCmdUpdateBuffer(cmd, bound[POINT_BLUE]->buffer, 0, sizeof(blue),
            &blue);
    if (fs) {
        vkCmdUpdateBuffer(cmd, bound[POINT_DIFFUSION]->buffer, 0,
            sizeof(diffusion), &diffusion);
        vkCmdFillBuffer(cmd, mapped->buffer, p.count * 4u, 4, 0);
    }
    if (plan.passes) {
        sixel_vk_compute_barrier(cmd);
        sixel_vk_compute_dispatch(cmd, stages + builder,
            (plan.jobs + 127u) / 128u);
    }
    groups = (p.count + 127u) / 128u;
    tiles = ((p.width + 63u) / 64u) * ((r->grid->height + 63u) / 64u);
    for (step = 0; step <= (fs ? 8u : 0u); ++step) {
        sixel_vk_compute_barrier(cmd);
        vkCmdPushConstants(cmd, stages[kind].layout,
            VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(step), &step);
        sixel_vk_compute_dispatch(cmd, stages + kind,
            step ? tiles * 8u : groups);
    }
    return SIXEL_OK;
}
#endif

/* The runtime lock covers recording and submission, but CPU rechecks do
 * not need to block other Vulkan stages. */
static SIXELSTATUS
vk_point_submit(sixel_vk_runtime_t *runtime, vk_point_kernel_t *kernel,
    vk_point_params_t const *params, float const *pixels, float const *palette,
    vk_blue_data_t const *blue, vk_diffusion_t const *diffusion,
    vk_lookup_plan_t const *plan, unsigned char const *mask,
    sixel_vk_keep_plan_t *keep)
{
    static vk_point_kernel_t grid = { 0, "build_lookup", {0} };
    static vk_point_kernel_t edt = { 0, "build_edt", {0} };
    static sixel_vk_buffer_t packed;
    vk_point_kernel_t *builder;
    sixel_vk_buffer_t *slot;
    sixel_vk_buffer_t const *bound[POINT_BUFFERS];
    void const *inputs[POINT_PARAMS];
    size_t sizes[POINT_BUFFERS];
    VkCommandBuffer command;
    unsigned int i, bindings;
    int cost;
    uint32_t step, groups, tiles;
    unsigned char *data;
    float normalized[3 * SIXEL_PALETTE_MAX];
    SIXELSTATUS status;

    if (runtime == NULL) {
        sixel_helper_set_additional_message(
            "Vulkan FP32 palette application needs a compute device.");
        return SIXEL_FEATURE_ERROR;
    }
    cost = keep && keep->cost;
    if (cost && !diffusion) return SIXEL_BAD_ARGUMENT;
    sizes[POINT_PIXELS] = (size_t)params->count * 3u * sizeof(float);
    sizes[POINT_PALETTE] = (size_t)params->colors * 3u * sizeof(float);
    sizes[POINT_PARAMS] = sizeof(*params);
    if (mask) sizes[POINT_PARAMS] += (params->count + 3u) & ~3u;
    sizes[POINT_RESULT] = (size_t)params->count * sizeof(uint32_t);
    bindings = POINT_DIFFUSION;
    sizes[POINT_BLUE] = sizeof(uint32_t);
    sizes[POINT_LOOKUP] = plan->words * sizeof(uint32_t);
    if (diffusion) {
        bindings = cost ? POINT_A : POINT_BUFFERS;
        sizes[POINT_DIFFUSION] = sizeof(*diffusion);
        sizes[POINT_A] = sizes[POINT_B] = sizes[POINT_PIXELS];
    }
    /* Share the status word between diffusion and retained comparison.
     * The final working-space query follows it for both mapping methods. */
    if (diffusion || params->queries)
        sizes[POINT_RESULT] += sizeof(uint32_t);
    if (params->queries && !cost) {
        if (sizes[POINT_PIXELS] > SIZE_MAX - sizes[POINT_RESULT])
            return SIXEL_FEATURE_ERROR;
        sizes[POINT_RESULT] += sizes[POINT_PIXELS];
    }
    if (blue) {
        sizes[POINT_BLUE] = sizeof(blue->table) +
            ((blue->table.size + 3u) & ~3u);
    }
    /* Decline oversized buffers before allocating or reading caller data. */
    for (i = 0; i < bindings; ++i) {
        if (sizes[i] > runtime->properties.limits.maxStorageBufferRange) {
            sixel_helper_set_additional_message(
                "Vulkan FP32 palette buffer exceeds the device limit.");
            return SIXEL_FEATURE_ERROR;
        }
    }
    if (!cost) {
        status = sixel_vk_compute_create(runtime, &kernel->pipeline,
            vk_point_source, sizeof(vk_point_source) /
                sizeof(vk_point_source[0]), kernel->entry, bindings);
        if (status != SIXEL_OK) return status;
    }
    builder = params->policy == SIXEL_LUT_POLICY_FHEDT ? &edt : &grid;
    if (plan->passes) {
        status = sixel_vk_compute_create(runtime, &builder->pipeline,
            vk_point_source, sizeof(vk_point_source) /
                sizeof(vk_point_source[0]), builder->entry, POINT_DIFFUSION);
        if (status != SIXEL_OK) return status;
    }
    inputs[POINT_PIXELS] = pixels;
    inputs[POINT_PALETTE] = palette;
    for (i = 0; i < bindings; ++i) {
        slot = i == POINT_LOOKUP && plan->packed ? &packed :
            &vk_point_buffers[i];
        if (i >= POINT_A || (i == POINT_LOOKUP && !plan->packed))
            status = sixel_vk_buffer_reserve_device(runtime, slot, sizes[i]);
        else
            status = sixel_vk_buffer_reserve(runtime, slot, sizes[i],
                i != POINT_RESULT);
        if (status != SIXEL_OK) return status;
        bound[i] = slot;
        if (i < POINT_PARAMS)
            memcpy(bound[i]->mapped, inputs[i], sizes[i]);
    }
    /* Pack the optional omission bytes after the fixed scalar prefix.
     * A final partial word is zero-padded like the gradient map. */
    data = bound[POINT_PARAMS]->mapped;
    memcpy(data, params, sizeof(*params));
    if (mask) {
        data += sizeof(*params);
        memcpy(data, mask, params->count);
        memset(data + params->count, 0,
            sizes[POINT_PARAMS] - sizeof(*params) - params->count);
    }
    if (diffusion)
        memcpy(bound[POINT_DIFFUSION]->mapped, diffusion, sizeof(*diffusion));
    if (blue) {
        data = bound[POINT_BLUE]->mapped;
        memcpy(data, &blue->table, sizeof(blue->table));
        data += sizeof(blue->table);
        if (blue->table.size)
            memcpy(data, blue->gradient, blue->table.size);
        /* The last shader load can straddle the end of the map. */
        memset(data + blue->table.size, 0,
            sizes[POINT_BLUE] - sizeof(blue->table) - blue->table.size);
    }
    if (plan->packed) {
        for (i = 0; i < params->colors * 3u; ++i)
            normalized[i] = i % 3u ?
                (palette[i] + params->chroma) * params->scale : palette[i];
        sixel_gpu_vulkan_lookup_pack(packed.mapped, (int)params->policy,
            normalized, params->colors);
    }
    if (plan->passes) {
        status = sixel_vk_compute_bind(runtime, &builder->pipeline, bound);
        if (status != SIXEL_OK) return status;
    }
    if (cost) {
        /* The band scan replaces the phased dispatch and owns its residuals
         * locally. Reuse the ordinary lookup builder and option tables. */
        keep->params = bound[POINT_PARAMS];
        keep->lookup = bound[POINT_LOOKUP];
        keep->diffusion = bound[POINT_DIFFUSION];
    } else {
        status = sixel_vk_compute_bind(runtime, &kernel->pipeline, bound);
        if (status != SIXEL_OK) return status;
    }
    status = sixel_vk_submission_begin(runtime, &vk_point_submission, &command);
    if (status != SIXEL_OK) return status;
    for (i = 0; i < bindings; ++i) {
        if (i < POINT_RESULT || (i == POINT_BLUE && blue) ||
                (i == POINT_LOOKUP && plan->packed) || i == POINT_DIFFUSION)
            sixel_vk_buffer_record_upload(command, bound[i], sizes[i]);
    }
    for (step = 0; step < plan->passes; ++step) {
        sixel_vk_compute_barrier(command);
        vkCmdPushConstants(command, builder->pipeline.layout,
            VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(step), &step);
        sixel_vk_compute_dispatch(command, &builder->pipeline,
            (plan->jobs + 127u) / 128u);
    }
    groups = (params->count - 1u) / 128u + 1u;
    tiles = 0;
    if (diffusion) {
        tiles = ((params->width + 63u) / 64u) *
            ((params->count / params->width + 63u) / 64u);
    }
    if (diffusion || params->queries)
        vkCmdFillBuffer(command, bound[POINT_RESULT]->buffer,
            params->count * sizeof(uint32_t), sizeof(uint32_t), 0);
    for (step = 0; !cost && step <= (diffusion ? 8u : 0u); ++step) {
        sixel_vk_compute_barrier(command);
        if (diffusion)
            vkCmdPushConstants(command, kernel->pipeline.layout,
                VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(step), &step);
        sixel_vk_compute_dispatch(command, &kernel->pipeline,
            step == 0 ? groups : tiles * 8u);
    }
    if (keep) {
        status = sixel_vk_record_keep(runtime, command, keep,
            bound[POINT_PIXELS], bound[POINT_PALETTE], bound[POINT_RESULT],
            params->colors, params->luma, params->scale);
        if (status != SIXEL_OK) return status;
    }
    sixel_vk_compute_download_barrier(command);
    if (keep)
        sixel_vk_buffer_record_download_range(command, bound[POINT_RESULT],
            params->count * sizeof(uint32_t), sizeof(uint32_t));
    else
        sixel_vk_buffer_record_download(command, bound[POINT_RESULT],
            sizes[POINT_RESULT]);
    return sixel_vk_submission_submit_and_wait(runtime, &vk_point_submission,
        command);
}

static SIXELSTATUS
vk_point_map(vk_point_kernel_t *kernel, float const *pixels, size_t count,
    uint32_t width, float const *palette, int colors, float strength,
    sixel_gpu_bluenoise_rgbf32_request_t const *request,
    sixel_gpu_palette_request_t const *frame, sixel_index_t *dest)
{
    static vk_blue_data_t blue_data;
    static vk_diffusion_t diffusion_data;
    vk_diffusion_t *diffusion;
    vk_blue_data_t *blue;
    vk_point_params_t params = {0};
    vk_lookup_plan_t plan;
    uint32_t *indexes;
    uint32_t i, rechecks;
    int index;
    SIXELSTATUS status;

    if (!pixels || !palette || !dest || !count || count > UINT32_MAX ||
            count > SIZE_MAX / (3u * sizeof(float)) || colors < 1 ||
            colors > SIXEL_PALETTE_MAX || !isfinite(strength))
        return SIXEL_BAD_ARGUMENT;
    params.count = (uint32_t)count;
    params.colors = (uint32_t)colors;
    params.width = width;
    params.strength = strength;
    params.queries = frame && frame->vulkan_keep;
    params.key = frame && frame->transparent_mask ?
        (uint32_t)frame->transparent_keycolor : 256u;
    status = vk_lookup_prepare(&plan, &params, frame, palette);
    if (status != SIXEL_OK) return status;
    sixel_vk_submission_enter(&vk_point_submission);
    diffusion = NULL;
    if (frame && !kernel->method) {
        diffusion = &diffusion_data;
        status = vk_diffusion_prepare(diffusion, frame);
        if (status != SIXEL_OK) goto done;
    }
    blue = NULL;
    if (request) {
        blue = &blue_data;
        status = vk_blue_init(blue, request);
        if (status != SIXEL_OK) goto done;
    }
    sixel_vk_lock();
    status = vk_point_submit(sixel_vk_runtime_get_locked(), kernel, &params,
        pixels, palette, blue, diffusion, &plan,
        frame ? frame->transparent_mask : NULL,
        frame ? frame->vulkan_keep : NULL);
    sixel_vk_unlock();
    if (status != SIXEL_OK) goto done;

    /* A retained image is unpublished until the device reports success.
     * Ordinary maps can alias their input, so defer all host writes until
     * every input read and any necessary rank repair have completed. */
    indexes = vk_point_buffers[POINT_RESULT].mapped;
    if ((diffusion || params.queries) && indexes[params.count]) {
        sixel_helper_set_additional_message(
            "Vulkan FP32 mapping has no finite distance.");
        status = SIXEL_BAD_INPUT;
        goto done;
    }
    rechecks = 0;
    /* The keep dispatch already wrote the shared index and skip bytes. */
    if (params.queries) goto trace;
    for (i = 0; i < params.count; ++i) {
        if (indexes[i] < params.colors ||
                (params.key < 256u && indexes[i] == params.key)) continue;
        index = vk_point_recheck(kernel->method, &params, i, pixels + 3u * i,
            palette, blue);
        if (index < 0) {
            sixel_helper_set_additional_message(
                "Vulkan FP32 query has no finite distance.");
            status = SIXEL_BAD_INPUT;
            goto done;
        }
        indexes[i] = (uint32_t)index;
        ++rechecks;
    }
    for (i = 0; i < params.count; ++i)
        dest[i] = (sixel_index_t)indexes[i];
trace:
    if (sixel_trace_topic_is_enabled("gpu_contract"))
        fprintf(stderr, "LSXGPU2|consumer=palette-apply|backend=vulkan|"
            "precision=float32|kernel=%s|pixels=%u|cpu_rechecks=%u"
            "|gradient_bytes=%u|lookup=%u|method=%d|format=%d\n",
            params.queries && frame->vulkan_keep->cost ?
                "cost_frame" : kernel->entry,
            (unsigned int)count, (unsigned int)rechecks,
            blue ? (unsigned int)blue->table.size : 0u,
            (unsigned int)params.policy,
            frame ? frame->method_for_diffuse : kernel->method,
            frame ? frame->pixelformat : SIXEL_PIXELFORMAT_RGBFLOAT32);
done:
    blue_data.gradient = NULL;
    sixel_vk_submission_leave(&vk_point_submission);
    return status;
}

static float
vk_positional_strength(int method, int colors)
{
    float strength;

    strength = sixel_dither_positional_auto_strength(
        method, colors);
    if (method == SIXEL_DIFFUSE_A_DITHER)
        (void)sixel_option_resolve_registered_float_binding(
            SIXEL_OPTION_SCHEMA_DIFFUSION, "a_dither",
            SIXEL_SUBOPTION_BINDING_ID_2(a_dither_strength,
                a_dither_strength_override), &strength);
    else
        (void)sixel_option_resolve_registered_float_binding(
            SIXEL_OPTION_SCHEMA_DIFFUSION, "x_dither",
            SIXEL_SUBOPTION_BINDING_ID_2(x_dither_strength,
                x_dither_strength_override), &strength);

    return strength;
}

SIXELSTATUS
sixel_gpu_vulkan_map_rgbf32(sixel_gpu_palette_request_t const *r,
    sixel_gpu_bluenoise_rgbf32_request_t const *blue)
{
    static vk_point_kernel_t kernels[] = {
        { SIXEL_DIFFUSE_NONE, "map_none", {0} },
        { SIXEL_DIFFUSE_A_DITHER, "map_a_dither", {0} },
        { SIXEL_DIFFUSE_X_DITHER, "map_x_dither", {0} },
        { SIXEL_DIFFUSE_BLUENOISE_DITHER, "map_bluenoise", {0} },
        { 0, "diffuse", {0} }
    };
    vk_point_kernel_t *kernel;
    float strength;

    for (kernel = kernels; kernel->method &&
            kernel->method != r->method_for_diffuse; ++kernel) {}
    strength = 0.0f;
    if (blue) {
        if (!blue->options) return SIXEL_BAD_ARGUMENT;
        strength = blue->options->bluenoise_strength;
    } else if (kernel->method == SIXEL_DIFFUSE_A_DITHER ||
            kernel->method == SIXEL_DIFFUSE_X_DITHER) {
        strength = r->positional_strength_override ? r->positional_strength :
            vk_positional_strength(kernel->method, r->ncolors);
    }
    return vk_point_map(kernel, (float const *)r->pixels, r->pixel_count,
        (uint32_t)r->width, r->palette_float, r->ncolors, strength, blue, r,
        r->dest);
}

/* Factory instances have process lifetime and borrow all frame storage. */
static void
vk_plain_ref(sixel_gpu_dither_rgbf32_interface_t *self)
{
    (void)self;
}

static SIXELSTATUS
vk_plain_apply(sixel_gpu_dither_rgbf32_interface_t *self, float const *pixels,
    size_t count, float const *palette, int colors, sixel_index_t *dest)
{
    static vk_point_kernel_t plain = { SIXEL_DIFFUSE_NONE, "map_none", {0} };

    (void)self;
    return vk_point_map(&plain, pixels, count, 1u, palette, colors, 0.0f,
        NULL, NULL, dest);
}

SIXELSTATUS
sixel_dither_policy_none_vulkan_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    static sixel_gpu_dither_rgbf32_vtbl_t const vtbl = {
        vk_plain_ref, vk_plain_ref, vk_plain_apply
    };
    static sixel_gpu_dither_rgbf32_interface_t plain = { &vtbl };

    if (!allocator || !result) return SIXEL_BAD_ARGUMENT;
    *result = &plain;
    return SIXEL_OK;
}

typedef sixel_gpu_positional_dither_rgbf32_interface_t vk_positional_t;
typedef struct {
    vk_positional_t base;
    vk_point_kernel_t kernel;
} vk_positional_component_t;

static void
vk_positional_ref(vk_positional_t *self)
{
    (void)self;
}

static SIXELSTATUS
vk_positional_apply(vk_positional_t *self, float const *pixels, int width,
    int height, float const *palette, int colors, float strength, int override,
    sixel_index_t *dest)
{
    vk_point_kernel_t *kernel;

    if (width <= 0 || height <= 0 ||
            (size_t)width > UINT32_MAX / (size_t)height)
        return SIXEL_BAD_ARGUMENT;
    kernel = &((vk_positional_component_t *)self)->kernel;
    if (!override)
        strength = vk_positional_strength(kernel->method, colors);
    return vk_point_map(kernel, pixels, (size_t)width * (size_t)height,
        (uint32_t)width, palette, colors, strength, NULL, NULL, dest);
}

/* The factory ABI accepts no foreign program. Never silently substitute
 * a supplied program or reinterpret another backend's native storage. */
static SIXELSTATUS
vk_positional_lookup(vk_positional_t *self, float const *pixels, int width,
    int height, float const *palette, int colors, float strength, int override,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup, sixel_index_t *dest)
{
    if (lookup) return SIXEL_FEATURE_ERROR;
    return vk_positional_apply(self, pixels, width, height, palette, colors,
        strength, override, dest);
}

static void
vk_positional_prepare(vk_positional_t *self,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup)
{
    (void)self;
    (void)lookup;
}

static SIXELSTATUS
vk_positional_native(vk_positional_t *self, float const *pixels, int width,
    int height, float const *palette, int colors, float strength, int override,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup, void *native,
    sixel_index_t *dest)
{
    if (native) return SIXEL_FEATURE_ERROR;
    return vk_positional_lookup(self, pixels, width, height, palette, colors,
        strength, override, lookup, dest);
}

static sixel_gpu_positional_dither_rgbf32_vtbl_t const vk_positional_vtbl = {
    vk_positional_ref, vk_positional_ref, vk_positional_apply,
    vk_positional_lookup, vk_positional_prepare, vk_positional_lookup,
    vk_positional_native
};

SIXELSTATUS
sixel_dither_policy_a_dither_vulkan_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    static vk_positional_component_t component = {
        { &vk_positional_vtbl }, { SIXEL_DIFFUSE_A_DITHER, "map_a_dither", {0} }
    };

    if (!allocator || !result) return SIXEL_BAD_ARGUMENT;
    *result = &component.base;
    return SIXEL_OK;
}

SIXELSTATUS
sixel_dither_policy_x_dither_vulkan_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    static vk_positional_component_t component = {
        { &vk_positional_vtbl }, { SIXEL_DIFFUSE_X_DITHER, "map_x_dither", {0} }
    };

    if (!allocator || !result) return SIXEL_BAD_ARGUMENT;
    *result = &component.base;
    return SIXEL_OK;
}

typedef sixel_gpu_bluenoise_dither_rgbf32_interface_t vk_blue_t;

static void
vk_blue_ref(vk_blue_t *self)
{
    (void)self;
}

static SIXELSTATUS
vk_blue_apply(vk_blue_t *self, sixel_gpu_bluenoise_rgbf32_request_t const *r,
    sixel_index_t *dest)
{
    static vk_point_kernel_t kernel = {
        SIXEL_DIFFUSE_BLUENOISE_DITHER, "map_bluenoise", {0}
    };

    (void)self;
    if (!r || !r->options || r->width <= 0 || r->height <= 0 ||
            (size_t)r->width > UINT32_MAX / (size_t)r->height)
        return SIXEL_BAD_ARGUMENT;
    return vk_point_map(&kernel, r->pixels,
        (size_t)r->width * (size_t)r->height, (uint32_t)r->width,
        r->palette, r->ncolors,
        r->options->bluenoise_strength, r, NULL, dest);
}

static SIXELSTATUS
vk_blue_lookup(vk_blue_t *self, sixel_gpu_bluenoise_rgbf32_request_t const *r,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup, sixel_index_t *dest)
{
    if (lookup) return SIXEL_FEATURE_ERROR;
    return vk_blue_apply(self, r, dest);
}

static void
vk_blue_prepare(vk_blue_t *self,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup)
{
    (void)self;
    (void)lookup;
}

static SIXELSTATUS
vk_blue_native(vk_blue_t *self, sixel_gpu_bluenoise_rgbf32_request_t const *r,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup, void *native,
    sixel_index_t *dest)
{
    if (native) return SIXEL_FEATURE_ERROR;
    return vk_blue_lookup(self, r, lookup, dest);
}

SIXELSTATUS
sixel_dither_policy_bluenoise_vulkan_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    static sixel_gpu_bluenoise_dither_rgbf32_vtbl_t const vtbl = {
        vk_blue_ref, vk_blue_ref, vk_blue_apply, vk_blue_lookup,
        vk_blue_prepare, vk_blue_lookup, vk_blue_native
    };
    static vk_blue_t component = { &vtbl };

    if (!allocator || !result) return SIXEL_BAD_ARGUMENT;
    *result = &component;
    return SIXEL_OK;
}
#else
typedef int dither_point_vulkan_float32_disabled;
#endif
