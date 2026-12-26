/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN)
#include "filter-colors-vulkan-float32.h"
#include "colorspace.h"
#include "gpu-compute-vulkan.h"
#include "loader-common.h"

static char const *const vk_color_source[] = {
#include "generated-vulkan/filter-colors-vulkan-float32-shader.inc.h"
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
#endif
