/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
#include <stdint.h>
#include <string.h>
#include "encoder-body-device.h"
#include "gpu-compute-vulkan.h"
#include "filter-sample.h"
#include "palette-resident.h"
#include "palette-resident-vulkan-8bit.h"
#include "palette-common-cover.h"
#include "palette-common-snap.h"
#include "dither-policy-bluenoise-cpu-8bit.h"
#include "loader-common.h"

static char const *const rf_source[] = {
#include "generated-vulkan/palette-resident-vulkan-float32-shader.inc.h"
};
static char const *const rf_lloyd[] = {
#include "generated-vulkan/palette-kmeans-vulkan-float32-shader.inc.h"
};

/* The first ten bindings are shared with the staged Lloyd shader. */
enum {
    RF_INPUT = 10, RF_CONFIG, RF_INDEX, RF_RESULT, RF_WORK, RF_PALETTE,
    RF_SLOTS
};
enum {
    RF_RESET, RF_SAMPLE, RF_SORT, RF_OFFSET, RF_PREFIX, RF_COMPACT,
    RF_AXIS, RF_PROJECT, RF_ORDER, RF_SEED, RF_RESCORE, RF_SCORE,
    RF_SAVE, RF_RESTORE, RF_SPLIT, RF_BOX, RF_COLLECT, RF_ROW, RF_MERGE,
    RF_COMPRESS, RF_REFINE, RF_CHECK, RF_PUBLISH, RF_HIST, RF_GAPS,
    RF_SELECT, RF_GROW, RF_COVER, RF_APPLY, RF_BODY, RF_EXPAND, RF_VALIDATE,
    RF_DISTINCT
};

typedef struct rf_config {
    uint32_t width, height, stride, samples, limit, target, bits, seed;
    uint32_t minimum, bytes, representative, snap, cover, soft, grow, capacity;
    uint32_t method, channels, restarts, ward;
    float threshold, strength;
    double rate;
    uint32_t tones[256], anchors[26];
    float noise[4096];
    uint32_t native_mode, half_chroma;
} rf_config_t;

static sixel_vk_compute_t rf_pipeline[5];
static sixel_vk_buffer_t rf_storage[RF_SLOTS];

static void
rf_call(VkCommandBuffer cmd, uint32_t op, uint32_t pass, uint32_t jobs)
{
    uint32_t code;

    code = op | (pass << 8u);
    sixel_vk_compute_barrier(cmd);
    vkCmdPushConstants(cmd, rf_pipeline->layout, VK_SHADER_STAGE_COMPUTE_BIT,
        0, sizeof(code), &code);
    sixel_vk_compute_dispatch(cmd, rf_pipeline, (jobs + 127u) / 128u);
}

static void
rf_lloyd_call(VkCommandBuffer cmd, unsigned int stage, uint32_t colors)
{
    if (stage < 3u) {
        sixel_vk_compute_dispatch_indirect(cmd, rf_pipeline + stage,
            rf_storage[RF_WORK].buffer, stage == 1u ? 0u : 12u);
    } else {
        sixel_vk_compute_barrier(cmd);
        sixel_vk_compute_dispatch(cmd, rf_pipeline + stage,
            stage == 3u ? (colors + 255u) / 256u : 1u);
    }
}

static void
rf_record(VkCommandBuffer cmd, rf_config_t const *p,
    sixel_resident_float32_request_t const *request)
{
    uint32_t n, k, passes, run, i, j;

    n = p->samples;
    k = p->limit;
    rf_call(cmd, RF_RESET, 0, 1);
    rf_call(cmd, RF_SAMPLE, 0, n);
    for (passes = 0; (1u << passes) < n; ++passes)
        rf_call(cmd, RF_SORT, passes, n);
    rf_call(cmd, RF_OFFSET, (passes & 1u) * 65536u, (n + 127u) / 128u);
    rf_call(cmd, RF_PREFIX, 0, 1);
    rf_call(cmd, RF_COMPACT, (passes & 1u) * 65536u, (n + 127u) / 128u);
    if (p->bits) {
        rf_call(cmd, RF_AXIS, 0, 1);
        rf_call(cmd, RF_PROJECT, 0, n);
        for (i = 0; i < passes; ++i)
            rf_call(cmd, RF_ORDER, i, n);
        for (run = 0; run < p->restarts; ++run) {
            rf_call(cmd, RF_SEED, 2u * run + (passes & 1u), 1);
            for (i = 0; i < request->iterations; ++i)
                for (j = 1; j <= 4; ++j)
                    rf_lloyd_call(cmd, j, k);
            /* Recompute the final membership for Ward and restart scoring. */
            if (p->ward || p->restarts > 1u) {
                rf_call(cmd, RF_RESCORE, 0, 1);
                rf_lloyd_call(cmd, 1, k);
            }
            if (p->restarts > 1u) {
                rf_call(cmd, RF_SCORE, run, 1);
                rf_call(cmd, RF_SAVE, run, n);
            }
        }
        if (p->restarts > 1u)
            rf_call(cmd, RF_RESTORE, 0, n);
        if (p->ward)
            rf_call(cmd, RF_COLLECT, 0, k);
    } else {
        for (i = 1; i < k; ++i)
            rf_call(cmd, RF_SPLIT, i, 1);
        rf_call(cmd, RF_BOX, 0, k);
    }
    if (p->ward) {
        for (i = 0; i + p->target < k; ++i) {
            rf_call(cmd, RF_ROW, 0, k);
            rf_call(cmd, RF_MERGE, i, 1);
        }
        rf_call(cmd, RF_COMPRESS, 0, 1);
        for (i = 0; i < request->ward_iterations; ++i) {
            rf_call(cmd, RF_REFINE, 0, n);
            rf_call(cmd, RF_COLLECT, 0, p->target);
        }
    }
    rf_call(cmd, RF_CHECK, 0, 1);
    rf_call(cmd, RF_PUBLISH, 0, p->target);
    if (p->soft) {
        rf_call(cmd, RF_HIST, 0, 1);
        rf_call(cmd, RF_GAPS, 0, 4096);
    }
    for (i = 0; i < p->cover; ++i)
        rf_call(cmd, RF_SELECT, i, 1);
    if (p->grow)
        for (i = 0; i < p->cover; ++i)
            rf_call(cmd, RF_GROW, i, 1);
    for (j = 0; j < 4; ++j)
        for (i = 0; i < p->cover; ++i)
            rf_call(cmd, RF_COVER, i, 1);
    if (p->bytes)
        rf_call(cmd, RF_EXPAND, 0, p->width * p->height);
}

static SIXELSTATUS
rf_prepare(sixel_vk_runtime_t *runtime, rf_config_t const *p, size_t pixels)
{
    static char const *const names[] = {
        "resident_f32", "km_assign", "km_partial", "km_reduce", "km_update"
    };
    sixel_vk_buffer_t const *bound[RF_SLOTS];
    size_t n = p->samples, k = p->limit, groups = (n + 511u) / 512u;
    /* Work includes two sort planes, source and membership snapshots,
     * 1024 Ward slots and 4096 cover cells. Its layout is fixed in GLSL. */
    size_t sizes[RF_SLOTS] = {
        12*n, 4*n, 12*k, 4*n, 4*n, 16*k*groups, 16*k, 20, 68*groups, 24,
        pixels * (p->bytes ? 3 : 12), sizeof(*p), pixels, 776,
        4u * 1024u * 1024u, 3072
    };
    unsigned int i;
    SIXELSTATUS status;

    if (p->bytes && sizes[5] < 12u * pixels) sizes[5] = 12u * pixels;
    if (sizes[6] < 4u * (pixels + 1u)) sizes[6] = 4u * (pixels + 1u);
    for (i = 0; i < RF_SLOTS; ++i) {
        bound[i] = &rf_storage[i];
        if (sizes[i] > runtime->properties.limits.maxStorageBufferRange)
            return SIXEL_FALSE;
        if (i == RF_INPUT || i == RF_CONFIG)
            status = sixel_vk_buffer_reserve(runtime, rf_storage + i,
                sizes[i], 1);
        else if (i == RF_INDEX || i == RF_RESULT || i == RF_PALETTE)
            status = sixel_vk_buffer_reserve_host(runtime, rf_storage + i,
                sizes[i]);
        else
            status = sixel_vk_buffer_reserve_device_usage(runtime,
                rf_storage + i, sizes[i], i == RF_WORK ?
                    VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT :
                    VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        if (status != SIXEL_OK) return status;
    }
    for (i = 0; i < (p->bits ? 5u : 1u); ++i) {
        status = sixel_vk_compute_create(runtime, rf_pipeline + i,
            i ? rf_lloyd : rf_source,
            i ? sizeof(rf_lloyd) / sizeof(*rf_lloyd) :
                sizeof(rf_source) / sizeof(*rf_source),
            names[i], i ? 10 : RF_SLOTS);
        if (status != SIXEL_OK) return status;
        status = sixel_vk_compute_bind(runtime, rf_pipeline + i, bound);
        if (status != SIXEL_OK) return status;
    }
    return SIXEL_OK;
}

static SIXELSTATUS
rf_run(
    sixel_resident_float32_request_t const *r,
    sixel_resident_float32_fs_t const *fs,
    int heckbert, unsigned int representative, void const *input,
    unsigned char *indexes, float *palette, unsigned int *colors,
    sixel_palette_resident_body_t *body, unsigned int *distinct)
{
    sixel_vk_runtime_t *runtime;
    sixel_vk_submission_t *submission;
    VkCommandBuffer cmd;
    rf_config_t p = {0};
    size_t pixels, length;
    unsigned char const *anchor;
    uint32_t i, *result;
    SIXELSTATUS status;

    if (!r->grid->count || !r->colors ||
            r->grid->count > (heckbert && !distinct ? 65536u : 32768u) ||
            r->colors > 256u || r->ward_colors > 1024u ||
            r->ward_iterations > 100u ||
            (!distinct && r->pixelformat != SIXEL_PIXELFORMAT_RGB888 &&
             r->pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32) ||
            (!heckbert && (!r->iterations || r->iterations > 100u ||
             !r->restarts || r->restarts > 32u)))
        return SIXEL_FALSE;
    p.native_mode = distinct != NULL;
    p.half_chroma = r->pixelformat == SIXEL_PIXELFORMAT_CIELABFLOAT32 ||
        r->pixelformat == SIXEL_PIXELFORMAT_DIN99DFLOAT32;
    p.width = r->grid->width;
    p.height = r->grid->height;
    p.stride = r->grid->stride;
    p.samples = (uint32_t)r->grid->count;
    p.target = r->colors;
    p.ward = r->ward_colors > r->colors;
    p.limit = p.ward ? r->ward_colors : r->colors;
    if (p.limit > p.samples) p.limit = p.samples;
    if (heckbert && p.limit > 256u) p.limit = 256u;
    p.bits = r->binbits;
    p.seed = r->seed;
    p.minimum = r->minimum_iterations;
    p.threshold = r->threshold;
    p.bytes = r->pixelformat == SIXEL_PIXELFORMAT_RGB888;
    p.representative = representative;
    p.snap = r->snap_policy;
    p.rate = r->snap_rate;
    p.cover = r->cover_anchors;
    p.soft = r->cover_soft;
    p.grow = r->cover_grow;
    p.capacity = r->cover_capacity;
    p.restarts = r->restarts;
    p.method = r->diffuse == SIXEL_DIFFUSE_A_DITHER ? 1u :
        r->diffuse == SIXEL_DIFFUSE_X_DITHER ? 2u :
        r->diffuse == SIXEL_DIFFUSE_BLUENOISE_DITHER ? 3u : 0u;
    p.strength = r->strength;
    p.channels = r->channel_rgb;
    for (i = 0; i < 256u; ++i) p.tones[i] = sixel_safe_tones[i];
    for (i = 0; i < p.cover; ++i) {
        anchor = sixel_palette_cover_fixed_anchor(i);
        p.anchors[i] = (uint32_t)anchor[0] << 16u |
            (uint32_t)anchor[1] << 8u | anchor[2];
    }
    if (p.method == 3u)
        for (i = 0; i < 4096u; ++i)
            p.noise[i] = sixel_bluenoise_sample(i % 64, i / 64,
                r->phase_x, r->phase_y, 0, 0);
    pixels = (size_t)p.width * p.height;
    length = pixels * (p.bytes ? 3u : 12u);
    submission = sixel_vk_resident_submission();
    sixel_vk_submission_enter(submission);
    submission->scoped_timestamps = 0;
    sixel_vk_lock();
    runtime = sixel_vk_runtime_get_locked();
    status = SIXEL_FALSE;
    if (!runtime || !runtime->shader_float64 ||
            !sixel_vk_has_cached_coherent(runtime)) goto end;
    status = rf_prepare(runtime, &p, pixels);
    if (status != SIXEL_OK) goto end;
    memcpy(rf_storage[RF_INPUT].mapped, input, length);
    memcpy(rf_storage[RF_CONFIG].mapped, &p, sizeof(p));
    status = sixel_vk_submission_begin(runtime, submission, &cmd);
    if (status != SIXEL_OK) goto end;
    sixel_vk_buffer_record_upload(cmd, rf_storage + RF_INPUT, length);
    sixel_vk_buffer_record_upload(cmd, rf_storage + RF_CONFIG, sizeof(p));
    rf_record(cmd, &p, r);
    if (distinct) {
        rf_call(cmd, RF_DISTINCT, 0, 1);
        goto submit;
    }
    status = sixel_vk_resident_map(runtime, cmd, r, fs,
        rf_storage + (p.bytes ? 5 : RF_INPUT), rf_storage + RF_PALETTE,
        rf_storage + RF_RESULT, rf_storage + 6, p.noise);
    if (status != SIXEL_OK) goto end;
    if (fs) rf_call(cmd, RF_VALIDATE, 0, 1);
    rf_call(cmd, RF_APPLY, 0, (uint32_t)pixels);
    if (body) {
        rf_call(cmd, RF_BODY, 0, 256);
        status = sixel_vk_body_record_resident(runtime, cmd,
            rf_storage + RF_INDEX, rf_storage + RF_RESULT,
            p.width, p.height, r->body_gri_limit, VK_NULL_HANDLE);
        if (status != SIXEL_OK) goto end;
    }
submit:
    sixel_vk_compute_download_barrier(cmd);
    status = sixel_vk_submission_submit_and_wait(runtime, submission, cmd);
    if (status != SIXEL_OK) goto end;
    result = rf_storage[RF_RESULT].mapped;
    if (result[1] || !result[0] || result[0] > 256u) {
        status = SIXEL_FALSE;
        goto end;
    }
    *colors = result[0];
    if (body)
        status = sixel_vk_body_read_resident(runtime, &body->bytes,
                                             &body->size);
    else {
        memcpy(palette, rf_storage[RF_PALETTE].mapped, 12u * *colors);
        if (distinct) *distinct = result[2];
        else memcpy(indexes, rf_storage[RF_INDEX].mapped, pixels);
    }
end:
    sixel_vk_unlock();
    sixel_vk_submission_leave(submission);
    if (status == SIXEL_OK && distinct)
        sixel_trace_topic_message("palette_resident",
            "LSXHBNATIVE1|backend=vulkan|distinct=%u|colors=%u|format=%d",
            *distinct, *colors, r->pixelformat);
    else if (status == SIXEL_OK)
        sixel_trace_topic_message("palette_resident",
            "%s|backend=vulkan|submissions=1|waits=1|intermediate_readbacks=0"
            "|colors=%u|published=1|snap=%u|cover=%u|ward=%u|restarts=%u",
            heckbert ? "LSXHBF32RES1" : "LSXKMF32RES1", *colors, p.snap,
            p.cover, p.ward, p.restarts);
    return status;
}
SIXELSTATUS
sixel_palette_vulkan_resident_float32(
    sixel_resident_float32_request_t const *r,
    sixel_resident_float32_fs_t const *fs,
    int heckbert, unsigned int representative, void const *input,
    unsigned char *indexes, float *palette, unsigned int *colors,
    sixel_palette_resident_body_t *body)
{
    return rf_run(r, fs, heckbert, representative, input, indexes, palette,
                  colors, body, NULL);
}

SIXELSTATUS
sixel_palette_heckbert_vulkan_native(float const *pixels, unsigned int count,
    int format, unsigned int limit, int average, float *palette,
    unsigned int *colors, unsigned int *distinct)
{
    sixel_filter_sample_grid_t grid = {count, 1, 1, count, 1, count};
    sixel_resident_float32_request_t request = {0};

    request.grid = &grid;
    request.colors = limit;
    request.pixelformat = format;
    return rf_run(&request, NULL, 1, average ? SIXEL_REP_AVERAGE_COLORS :
        SIXEL_REP_AVERAGE_PIXELS, pixels, NULL, palette, colors, NULL,
        distinct);
}
#else
typedef int palette_resident_vulkan_float32_disabled;
#endif
