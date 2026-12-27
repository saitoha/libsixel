/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN)
#include "filter-colors-vulkan-float32.h"
#include "colorspace.h"
#include "dither-policy-private.h"
#include "gpu-palette-vulkan.h"
#include "encode-result.h"
#include "palette.h"
#include "frame.h"
#include "pixelformat.h"
#include "options.h"
#include <string.h>
#include "gpu-compute-vulkan.h"
#include "loader-common.h"

static char const *const vk_color_source[] = {
#include "generated-vulkan/filter-colors-vulkan-float32-shader.inc.h"
#include "generated-vulkan/dither-point-vulkan-float32-shader.inc.h"
};

typedef struct vk_color_params {
    uint32_t width, height, space, linear, columns, rows;
    double decode[256];
    float gray[768];
} vk_color_params_t;

SIXELSTATUS
sixel_filter_colors_vulkan_float32(void const *input, float *output,
    size_t count, int space, int linear)
{
    static sixel_vk_steps_t stage = SIXEL_VK_STEPS_INIT;
    vk_color_params_t p = {0};
    sixel_vk_io_t io[3];
    double values[3], converted[3];
    uint32_t jobs;
    unsigned int i, c;
    SIXELSTATUS status;

    if (!input || !output || !count || count > UINT32_MAX / 12u ||
            !sixel_color_geometry(space) ||
            (linear && space != SIXEL_COLORSPACE_SRGB))
        return SIXEL_BAD_ARGUMENT;
    p.width = jobs = (uint32_t)count;
    p.height = 1;
    p.space = space;
    p.linear = linear;
    /* Normalize bytes as float before decoding. Near-neutral opponent
     * channels amplify root rounding, so use exact neutral triplets. */
    for (i = 0; !linear && i < 256; ++i) {
        values[0] = values[1] = values[2] = (float)i / 255.0f;
        p.decode[i] = space == SIXEL_COLORSPACE_SRGB ? values[0] :
            sixel_color_decode_srgb(values[0]);
        if (!sixel_color_convert(converted, values, SIXEL_COLORSPACE_SRGB,
                space)) return SIXEL_BAD_INPUT;
        for (c = 0; c < 3; ++c)
            p.gray[i * 3 + c] = (float)converted[c];
    }
    io[0] = (sixel_vk_io_t){&p, NULL, sizeof(p)};
    io[1] = (sixel_vk_io_t){input, NULL, count * (linear ? 12u : 3u)};
    io[2] = (sixel_vk_io_t){NULL, output, count * 12u};
    status = sixel_vk_run_steps(&stage, vk_color_source,
        sizeof(vk_color_source) / sizeof(vk_color_source[0]),
        "convert_colors", 1, io, 3, &jobs, 1);
    if (status == SIXEL_OK)
        sixel_trace_topic_message("gpu_contract",
            "LSXGPU2|consumer=colors|backend=vulkan|source=%s"
            "|target=%s-float32", linear ? "linear" : "rgb888",
            sixel_color_geometry(space)->name);
    return status;
}

SIXELSTATUS
sixel_refresh_vulkan_float32(void const *input, int width, int height,
    int space, uint32_t result[128])
{
    static sixel_vk_steps_t stage = SIXEL_VK_STEPS_INIT;
    vk_color_params_t p = {0};
    sixel_vk_io_t io[6];
    uint32_t jobs[5];
    SIXELSTATUS status;

    if (!input || !result || width <= 0 || height <= 0 ||
            (size_t)width > UINT32_MAX / 12u / (size_t)height ||
            !sixel_color_geometry(space)) return SIXEL_BAD_ARGUMENT;
    p.width = width;
    p.height = height;
    p.space = space;
    p.columns = (p.width + 3u) / 4u;
    p.rows = (p.height + 3u) / 4u;
    jobs[0] = p.width * p.height;
    jobs[1] = jobs[2] = jobs[3] = p.columns * p.rows;
    jobs[4] = 128;
    io[0] = (sixel_vk_io_t){&p, NULL, sizeof(p)};
    io[1] = (sixel_vk_io_t){input, NULL, jobs[0] * 12u};
    io[2] = (sixel_vk_io_t){NULL, result, 128u * sizeof(uint32_t)};
    io[3] = (sixel_vk_io_t){NULL, NULL, jobs[0]};
    io[4] = io[5] = (sixel_vk_io_t){NULL, NULL, jobs[1]};
    status = sixel_vk_run_steps(&stage, vk_color_source,
        sizeof(vk_color_source) / sizeof(vk_color_source[0]),
        "refresh_activity", 1, io, 6, jobs, 5);
    if (status == SIXEL_OK)
        sixel_trace_topic_message("gpu_contract",
            "LSXGPU2|consumer=refresh|backend=vulkan|precision=float32");
    return status;
}

/* Decide admission before the indexed provider acquires a history lease.
 * An unavailable optional feature must not strand an offloaded frame. */
int
sixel_vulkan_float32_delta_available(void)
{
    sixel_vk_runtime_t *runtime;
    int ready;

    sixel_vk_lock();
    runtime = sixel_vk_runtime_get_locked();
    ready = runtime && runtime->shader_float64 &&
        sixel_vk_has_cached_coherent(runtime);
    sixel_vk_unlock();
    return ready;
}

typedef struct vk_keep_schedule {
    uint32_t stride, origin, threshold, tiled;
    uint32_t colors, luma, query_offset, compare_query;
    float scale;
    uint32_t byte_weight, diffuse_kept, segments;
    uint32_t activity[128];
    unsigned char levels[4096], wire[768];
} vk_keep_schedule_t;

/* History remains leased until publication. Use the full canvas pitch
 * for damage rectangles and compare with actual emitted RGB registers. */
SIXELSTATUS
sixel_vk_record_keep(sixel_vk_runtime_t *runtime, VkCommandBuffer cmd,
    sixel_vk_keep_plan_t *plan, sixel_vk_buffer_t const *pixels,
    sixel_vk_buffer_t const *palette, sixel_vk_buffer_t const *result,
    uint32_t colors, uint32_t luma, float scale)
{
    static sixel_vk_compute_t stages[2];
    static sixel_vk_buffer_t storage[2];
    sixel_vk_compute_t *stage = stages + plan->cost;
    sixel_vk_buffer_t const *bound[12];
    sixel_palette_apply_run_request_t const *run = plan->run;
    sixel_wire_palette_view_t const *wire = plan->wire;
    sixel_indexed_frame_t *image;
    sixel_indexed_frame_description_t const *d;
    sixel_delta_threshold_map_t const *map;
    sixel_retained_gpu_read_view_t old;
    vk_color_params_t p = {0};
    vk_keep_schedule_t h = {0};
    sixel_vk_io_t io[2];
    uint32_t i, jobs, code;
    size_t area;
    SIXELSTATUS status;

    image = run->result;
    d = &image->description;
    status = sixel_retained_read_get_gpu_view(run->baseline, image->gpu_device,
        &old);
    if (status != SIXEL_OK) return status;
    if (!runtime->shader_float64) return SIXEL_FEATURE_ERROR;
    if (!old.rgb || !old.valid || d->plane_width < d->width ||
            d->plane_height < d->height || d->origin_x < 0 ||
            d->origin_y < 0 || d->origin_x > d->plane_width - d->width ||
            d->origin_y > d->plane_height - d->height ||
            old.description.width != d->plane_width ||
            old.description.height != d->plane_height ||
            old.rgb_stride != (size_t)d->plane_width * 3u ||
            old.valid_stride != (size_t)d->plane_width ||
            (size_t)d->plane_width > UINT32_MAX / 3u / d->plane_height ||
            d->width > 0x03ffffff || d->height > 0x03ffffff ||
            run->delta.threshold > 255u) return SIXEL_BAD_ARGUMENT;
    area = (size_t)d->plane_width * d->plane_height;
    p.width = d->width;
    p.height = d->height;
    p.space = plan->space;
    h.colors = colors;
    h.luma = luma;
    h.scale = scale;
    h.query_offset = (uint32_t)image->pixels + 1u;
    h.compare_query = plan->compare_query;
    h.byte_weight = run->delta.byte_weight;
    h.diffuse_kept = run->delta.error_mode == SIXEL_6DELTA_ERROR_DIFFUSE;
    h.segments = (p.width - 1u) / 128u + 2u;
    h.stride = plan->history ? d->plane_width : 0;
    h.origin = d->origin_y * h.stride + d->origin_x;
    h.threshold = run->delta.threshold;
    for (i = 0; i < wire->count; ++i)
        memcpy(h.wire + 3u*i, wire->colors[i].emitted_rgb, 3);
    for (i = 0; i < 256u; ++i)
        p.decode[i] = sixel_color_decode_srgb((float)i / 255.0f);
    map = &run->delta.selection;
    if (map->columns) {
        if (map->columns != 64 || map->rows != 64 || map->tiled < 1 ||
                map->tiled > 3 || !map->words || map->word_count < 128 ||
                map->width != d->width || map->height != d->height ||
                (map->cell_thresholds && map->cell_threshold_count < 4096) ||
                (map->tiled >= 2 && !map->cell_thresholds))
            return SIXEL_BAD_ARGUMENT;
        h.tiled = map->tiled;
        memcpy(h.activity, map->words, sizeof(h.activity));
        for (i = 0; i < 4096; ++i) {
            code = map->cell_thresholds ? map->cell_thresholds[i] :
                map->selected_threshold;
            if (map->tiled == 1 &&
                    !(map->words[i/32] & (1u << (i%32)))) code = h.threshold;
            h.levels[i] = (unsigned char)code;
        }
    }
    jobs = (uint32_t)image->pixels;
    io[0] = (sixel_vk_io_t){&p, NULL, sizeof(p)};
    io[1] = (sixel_vk_io_t){&h, NULL, sizeof(h)};
    /* The read lease pins the committed canvas. The indexed image owns
     * the two coherent byte planes until the retained update has finished.
     * Only the status word needs a transfer back from the map scratch. */
    bound[4] = sixel_gpu_vulkan_buffer(image->gpu_device, old.rgb);
    bound[5] = sixel_gpu_vulkan_buffer(image->gpu_device, old.valid);
    bound[7] = sixel_gpu_vulkan_frame_buffer(image->gpu_indexes,
        image->indexes, jobs);
    bound[8] = sixel_gpu_vulkan_frame_buffer(image->gpu_skip, image->skip,
        jobs);
    if (!bound[4] || !bound[5] || !bound[7] || !bound[8] ||
            bound[4]->capacity < area * 3u || bound[5]->capacity < area)
        return SIXEL_BAD_ARGUMENT;
    if (area * 3u > runtime->properties.limits.maxStorageBufferRange)
        return SIXEL_FEATURE_ERROR;
    if (plan->cost) {
        bound[9] = plan->params;
        bound[10] = plan->lookup;
        bound[11] = plan->diffusion;
        jobs = h.segments * ((p.height + 5u) / 6u);
    }
    status = sixel_vk_compute_create(runtime, stage, vk_color_source,
        sizeof(vk_color_source) / sizeof(vk_color_source[0]),
        plan->cost ? "cost_frame" : "keep_frame", plan->cost ? 12 : 9);
    if (status != SIXEL_OK) return status;
    for (i = 0; i < 2; ++i) {
        if (io[i].size > runtime->properties.limits.maxStorageBufferRange)
            return SIXEL_FEATURE_ERROR;
        status = sixel_vk_buffer_reserve(runtime, storage + i, io[i].size, 1);
        if (status != SIXEL_OK) return status;
        memcpy(storage[i].mapped, io[i].input, io[i].size);
        sixel_vk_buffer_record_upload(cmd, storage + i, io[i].size);
        bound[i ? 3 : 0] = storage + i;
    }
    bound[1] = pixels;
    bound[2] = palette;
    bound[6] = result;
    status = sixel_vk_compute_bind(runtime, stage, bound);
    if (status != SIXEL_OK) return status;
    sixel_vk_compute_barrier(cmd);
    sixel_vk_compute_dispatch(cmd, stage, (jobs + 127u) / 128u);
    plan->recorded = 1;
    return SIXEL_OK;
}

SIXELSTATUS
sixel_vulkan_float32_delta(sixel_dither_t *dither,
    sixel_palette_apply_run_request_t const *run)
{
    sixel_gpu_palette_request_t r = {0};
    sixel_vk_keep_plan_t keep = {0};
    sixel_retained_read_view_t baseline;
    sixel_frame_pixels_view_t input;
    sixel_palette_float32_entries_view_t colors;
    sixel_wire_palette_view_t wire;
    sixel_lookup_policy_configuration_t lookup;
    sixel_dither_policy_options_t options;
    sixel_indexed_frame_t *image;
    int method, point, space;
    SIXELSTATUS status;

    if (run->cancel && run->cancel(run->cancel_context))
        return SIXEL_INTERRUPTED;
    image = run->result;
    status = sixel_frame_get_work_pixels(run->source, &input);
    if (status != SIXEL_OK) return status;
    status = dither->palette->vtbl->get_entries_float32(dither->palette,
        &colors);
    if (status != SIXEL_OK) return status;
    status = sixel_wire_palette_get_view(image->description.palette, &wire);
    if (status != SIXEL_OK) return status;
    if (!input.pixels_float32 || input.width != image->description.width ||
            input.height != image->description.height ||
            !SIXEL_WORKFORMAT_IS_FLOAT32(input.pixelformat) ||
            !wire.count || wire.count > 256 ||
            wire.count != colors.entry_count ||
            image->pixels > UINT32_MAX / 12u ||
            (image->description.keycolor_reserved &&
             image->description.keycolor != (int)wire.count - 1))
        return SIXEL_BAD_ARGUMENT;
    space = sixel_pixelformat_get_colorspace(input.pixelformat);
    r.policy = SIXEL_GPU_POLICY_FORCE;
    r.pixels = (unsigned char const *)input.pixels_float32;
    r.width = input.width;
    r.height = input.height;
    r.pixelformat = input.pixelformat;
    r.pixel_count = image->pixels;
    r.palette_float = colors.entries;
    r.palette_float_depth = colors.depth;
    r.palette_float_size = colors.entries_size;
    r.ncolors = (int)wire.count - !!image->description.keycolor_reserved;
    r.lut_policy = dither->lut_policy;
    status = sixel_dither_get_lookup_configuration(dither, r.pixelformat,
        &lookup);
    if (status != SIXEL_OK) return status;
    sixel_gpu_palette_set_lookup_configuration(&r, &lookup);
    r.dest = image->indexes;
    r.allocator = dither->allocator;
    r.method_for_diffuse = method = dither->method_for_diffuse;
    r.method_for_scan = dither->method_for_scan;
    sixel_dither_policy_capture_options(dither, &options);
    r.fs_fp32_options = r.atkinson_fp32_options = &options;
    r.jajuni_fp32_options = r.stucki_fp32_options = &options;
    r.burkes_fp32_options = r.lso2_fp32_options = &options;
    r.sierra1_fp32_options = r.sierra2_fp32_options = &options;
    r.sierra3_fp32_options = r.bluenoise_fp32_options = &options;
    r.bluenoise_gradient_map = dither->bluenoise_gradient_map;
    r.bluenoise_gradient_map_size = dither->bluenoise_gradient_map_size;
    r.bluenoise_gradient_width = dither->bluenoise_gradient_width;
    r.bluenoise_gradient_height = dither->bluenoise_gradient_height;
    r.positional_strength_override = method == SIXEL_DIFFUSE_A_DITHER ?
        dither->a_dither_strength_override : dither->x_dither_strength_override;
    r.positional_strength = method == SIXEL_DIFFUSE_A_DITHER ?
        dither->a_dither_strength : dither->x_dither_strength;
    point = method == SIXEL_DIFFUSE_A_DITHER ||
        method == SIXEL_DIFFUSE_X_DITHER ||
        method == SIXEL_DIFFUSE_BLUENOISE_DITHER;
    /* Diffusion always compares its corrected target. Positional policies
     * compare the original sample unless compare=query was requested. */
    if ((run->delta.enabled || run->delta.byte_weight) && run->baseline) {
        status = sixel_retained_read_get_view(run->baseline, &baseline);
        if (status != SIXEL_OK) return status;
        keep.run = run;
        keep.wire = &wire;
        keep.space = space;
        keep.compare_query = method != SIXEL_DIFFUSE_NONE &&
            (!point || run->delta.compare == SIXEL_DELTA_COMPARE_QUERY);
        keep.history = run->delta.enabled && baseline.sequence != 0;
        keep.cost = run->delta.byte_weight != 0 && !point &&
            method != SIXEL_DIFFUSE_NONE;
        /* Like Metal, use certified single-query lookup for the cost
         * scan. Keep explicit policies and ordinary mapping unchanged. */
        if (keep.cost && r.lut_policy == SIXEL_LUT_POLICY_AUTO)
            r.lut_policy = SIXEL_LUT_POLICY_CERTLUT;
        if (keep.history || keep.cost) r.vulkan_keep = &keep;
    }
    status = sixel_gpu_palette_apply(&r);
    if (status == SIXEL_OK && keep.cost && keep.recorded)
        sixel_trace_topic_message("palette_resident",
            "LSXDELTA1|backend=vulkan|precision=float32|dither=cost|weight=%u",
            (unsigned int)run->delta.byte_weight);
    if (status == SIXEL_OK && !keep.recorded)
        memset(image->skip, SIXEL_INDEXED_PAINT, image->pixels);
    if (status == SIXEL_OK && run->cancel && run->cancel(run->cancel_context))
        status = SIXEL_INTERRUPTED;
    if (status == SIXEL_OK) status = sixel_indexed_frame_publish_gpu(image);
    if (status == SIXEL_OK) status = sixel_indexed_frame_complete(image);
    if (status != SIXEL_OK) sixel_indexed_frame_fail(image);
    else sixel_trace_topic_message("gpu_contract",
        "LSXGPU2|consumer=delta|backend=vulkan|precision=float32"
        "|space=%d|origin=%d,%d|tiled=%d|keep_in_map=%d",
        space, image->description.origin_x, image->description.origin_y,
        run->delta.selection.tiled, keep.recorded);
    return status;
}
#else
typedef int filter_colors_vulkan_float32_disabled;
#endif
