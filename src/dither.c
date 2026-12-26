/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2021-2025 libsixel developers. See `AUTHORS`.
 * Copyright (c) 2014-2018 Hayaki Saito
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
 * IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdlib.h>
#include <stdio.h>

#if HAVE_MATH_H
# include <math.h>
#endif  /* HAVE_MATH_H */
#if HAVE_STRING_H
# include <string.h>
#endif  /* HAVE_STRING_H */
#if HAVE_CTYPE_H
# include <ctype.h>
#endif  /* HAVE_CTYPE_H */
#if HAVE_LIMITS_H
# include <limits.h>
#endif  /* HAVE_LIMITS_H */
#if HAVE_INTTYPES_H
# include <inttypes.h>
#endif  /* HAVE_INTTYPES_H */

#include "dither.h"
#include "target-color.h"
#include "dither-policy-private.h"
#include "dither-policy-none-cpu-float32.h"
#include "dither-policy-fs-cpu-float32.h"
#include "dither-policy-atkinson-cpu-float32.h"
#include "dither-policy-jajuni-cpu-float32.h"
#include "dither-policy-stucki-cpu-float32.h"
#include "dither-policy-burkes-cpu-float32.h"
#include "dither-policy-sierra1-cpu-float32.h"
#include "dither-policy-sierra2-cpu-float32.h"
#include "dither-policy-sierra3-cpu-float32.h"
#include "dither-policy-lso2-cpu-float32.h"
#include "cms.h"
#include "palette-common-snap.h"
#include "palette-factory.h"
#include "palette.h"
#include "compat_stub.h"
#include <6cells.h>

#include "factory.h"
#include "gpu-palette.h"
#include "dither-policy-device.h"
#include "lookup-policy-device.h"
#include "loader-common.h"
#include "lookup-policy.h"
#include "lookup-policy-fhedt-cpu-8bit.h"
#include "oklch-lattice256.h"
#include "dither-policy.h"
#include "timer.h"
#include "dither-common-pipeline.h"
#include "timeline-logger.h"
#include "pixelformat.h"
#include "colorspace.h"
#include "sixel_atomic.h"
#include <sixel.h>

/*
 * IDL usage in this unit
 *
 * IComponents.getservice("services/factory", &factory)
 * IFactory.create("lookup/...", allocator, &lookup)
 * IFactory.create("dither/...", allocator, &dither_policy)
 * ILookupPolicy.prepare(request{shared_instance_enabled,...})
 * IDitherPolicy.prepare(request)
 * IDitherPolicy.apply(request)
 * IDitherPolicy.supports_parallel_bands()
 * ILookupPolicySharedConfig.{certlut,5bit,6bit}_shared_instance_enabled()
 */

static SIXELSTATUS
sixel_dither_preblend_alpha_inplace(unsigned char *pixels,
                                    size_t total_pixels,
                                    int pixelformat,
                                    unsigned char const *background);

static SIXELSTATUS
sixel_dither_composite_alpha_to_rgb(unsigned char *dst,
                                    unsigned char const *src,
                                    size_t total_pixels,
                                    int pixelformat,
                                    unsigned char const *background);

static void
sixel_dither_apply_record_init(sixel_dither_t *dither);

static void
sixel_dither_cleanup_apply_hints(sixel_dither_t *dither);

static int
sixel_dither_logger_set_frame_context(sixel_timeline_logger_t *logger,
                                      sixel_dither_t const *dither);


/*
 * Promote an RGB888 buffer to RGBFLOAT32 by normalising each channel to the
 * 0.0-1.0 range. A typed palette, explicit float preference or signed
 * diffusion feedback can require float work while the frame remains byte.
 */
static SIXELSTATUS
sixel_dither_promote_rgb888_to_float32(float **out_pixels,
                                       unsigned char const *rgb888,
                                       size_t pixel_total,
                                       sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    float *buffer;
    size_t bytes;
    size_t index;
    size_t base;

    status = SIXEL_BAD_ARGUMENT;
    buffer = NULL;
    bytes = 0u;
    index = 0u;
    base = 0u;

    if (out_pixels == NULL || rgb888 == NULL || allocator == NULL) {
        return status;
    }

    *out_pixels = NULL;
    status = SIXEL_OK;
    if (pixel_total == 0u) {
        return status;
    }

    if (pixel_total > SIZE_MAX / (3u * sizeof(float))) {
        return SIXEL_BAD_INPUT;
    }
    bytes = pixel_total * 3u * sizeof(float);

    buffer = (float *)sixel_allocator_malloc(allocator, bytes);
    if (buffer == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither: RGB888-to-float32 allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    for (index = 0u; index < pixel_total; ++index) {
        base = index * 3u;
        buffer[base + 0u] = (float)rgb888[base + 0u] / 255.0f;
        buffer[base + 1u] = (float)rgb888[base + 1u] / 255.0f;
        buffer[base + 2u] = (float)rgb888[base + 2u] / 255.0f;
    }

    *out_pixels = buffer;
    return status;
}

static int
sixel_dither_palette_has_float_entries(
    sixel_palette_t const *palette,
    int channels)
{
    sixel_palette_float32_entries_view_t view;
    size_t required_size;
    int required_depth;

    required_size = 0u;
    required_depth = 0;
    if (palette == NULL) {
        return 0;
    }
    if (channels <= 0) {
        return 0;
    }
    memset(&view, 0, sizeof(view));
    if (palette->vtbl == NULL ||
        palette->vtbl->get_entries_float32 == NULL ||
        SIXEL_FAILED(palette->vtbl->get_entries_float32(palette, &view))) {
        return 0;
    }
    if (view.entries == NULL || view.entry_count == 0u) {
        return 0;
    }
    required_depth = channels * (int)sizeof(float);
    if (view.depth < required_depth) {
        return 0;
    }
    required_size = (size_t)view.entry_count * (size_t)view.depth;
    if (view.entries_size < required_size) {
        return 0;
    }

    return 1;
}

/*
 * Convert the current byte palette into float entries so float32 dither
 * kernels and float lookup policies can share the same value domain.
 */
static SIXELSTATUS
sixel_dither_promote_palette_rgb888_to_float32(
    sixel_palette_t *palette,
    int pixelformat,
    sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    float *converted;
    size_t payload_size;
    size_t row_stride;
    size_t row_offset;
    unsigned int color;
    int channel;
    int channels;
    sixel_palette_entries_view_t view;
    sixel_palette_float32_entries_request_t request;

    status = SIXEL_FALSE;
    converted = NULL;
    payload_size = 0u;
    row_stride = 0u;
    row_offset = 0u;
    color = 0u;
    channel = 0;
    channels = 0;
    memset(&view, 0, sizeof(view));
    memset(&request, 0, sizeof(request));

    if (palette == NULL || allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (palette->vtbl == NULL || palette->vtbl->get_entries == NULL ||
        palette->vtbl->init_entries_float32 == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = palette->vtbl->get_entries(palette, &view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (view.entries == NULL || view.entry_count == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (!SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat)) {
        return SIXEL_BAD_ARGUMENT;
    }

    channels = sixel_helper_compute_depth(pixelformat);
    if (channels <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }
    channels /= (int)sizeof(float);
    if (channels <= 0 || channels > SIXEL_MAX_CHANNELS) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (view.depth < channels) {
        return SIXEL_BAD_ARGUMENT;
    }

    row_stride = (size_t)channels;
    if ((size_t)view.entry_count > SIZE_MAX / row_stride) {
        return SIXEL_BAD_INPUT;
    }
    payload_size = (size_t)view.entry_count * row_stride;
    if (payload_size > SIZE_MAX / sizeof(float)) {
        return SIXEL_BAD_INPUT;
    }

    converted = (float *)sixel_allocator_malloc(
        allocator,
        payload_size * sizeof(float));
    if (converted == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }

    for (color = 0u; color < view.entry_count; ++color) {
        row_offset = (size_t)color * row_stride;
        for (channel = 0; channel < channels; ++channel) {
            converted[row_offset + (size_t)channel]
                = sixel_pixelformat_byte_to_float(
                    pixelformat,
                    channel,
                    view.entries[(size_t)color * (size_t)view.depth
                                 + (size_t)channel]);
        }
    }

    request.entries = converted;
    request.colors = view.entry_count;
    request.depth = channels * (int)sizeof(float);
    status = palette->vtbl->init_entries_float32(palette, &request);
    sixel_allocator_free(allocator, converted);
    return status;
}

static int
sixel_dither_logger_set_frame_context(sixel_timeline_logger_t *logger,
                                      sixel_dither_t const *dither)
{
    if (logger == NULL || dither == NULL) {
        return 0;
    }
    if (dither->frame_context.valid == 0) {
        return 0;
    }
    sixel_timeline_logger_set_frame_context(logger,
                                   dither->frame_context.frame_no,
                                   dither->frame_context.loop_no,
                                   dither->frame_context.multiframe);
    return 1;
}

/*
 * Determine whether the selected diffusion method can reuse the float32
 * pipeline. Positional, variable-coefficient, and fixed-kernel methods all
 * have float-capable backends, so only the diffusion token controls
 * eligibility.
 */
static int
sixel_dither_method_supports_float_pipeline(sixel_dither_t const *dither)
{
    int method;

    if (dither == NULL || dither->diffuse_on_gpu) {
        return 0;
    }
    method = dither->method_for_diffuse;
    switch (method) {
    case SIXEL_DIFFUSE_NONE:
    case SIXEL_DIFFUSE_ATKINSON:
    case SIXEL_DIFFUSE_FS:
    case SIXEL_DIFFUSE_JAJUNI:
    case SIXEL_DIFFUSE_STUCKI:
    case SIXEL_DIFFUSE_BURKES:
    case SIXEL_DIFFUSE_SIERRA1:
    case SIXEL_DIFFUSE_SIERRA2:
    case SIXEL_DIFFUSE_SIERRA3:
        return 1;
    case SIXEL_DIFFUSE_A_DITHER:
    case SIXEL_DIFFUSE_X_DITHER:
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
    case SIXEL_DIFFUSE_LSO2:
        return 1;
    default:
        return 0;
    }
}


static const unsigned char pal_mono_dark[] = {
    0x00, 0x00, 0x00, 0xff, 0xff, 0xff
};


static const unsigned char pal_mono_light[] = {
    0xff, 0xff, 0xff, 0x00, 0x00, 0x00
};

static const unsigned char pal_gray_1bit[] = {
    0x00, 0x00, 0x00, 0xff, 0xff, 0xff
};


static const unsigned char pal_gray_2bit[] = {
    0x00, 0x00, 0x00, 0x55, 0x55, 0x55, 0xaa, 0xaa, 0xaa, 0xff, 0xff, 0xff
};


static const unsigned char pal_gray_4bit[] = {
    0x00, 0x00, 0x00, 0x11, 0x11, 0x11, 0x22, 0x22, 0x22, 0x33, 0x33, 0x33,
    0x44, 0x44, 0x44, 0x55, 0x55, 0x55, 0x66, 0x66, 0x66, 0x77, 0x77, 0x77,
    0x88, 0x88, 0x88, 0x99, 0x99, 0x99, 0xaa, 0xaa, 0xaa, 0xbb, 0xbb, 0xbb,
    0xcc, 0xcc, 0xcc, 0xdd, 0xdd, 0xdd, 0xee, 0xee, 0xee, 0xff, 0xff, 0xff
};


static const unsigned char pal_gray_8bit[] = {
    0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x03, 0x03, 0x03,
    0x04, 0x04, 0x04, 0x05, 0x05, 0x05, 0x06, 0x06, 0x06, 0x07, 0x07, 0x07,
    0x08, 0x08, 0x08, 0x09, 0x09, 0x09, 0x0a, 0x0a, 0x0a, 0x0b, 0x0b, 0x0b,
    0x0c, 0x0c, 0x0c, 0x0d, 0x0d, 0x0d, 0x0e, 0x0e, 0x0e, 0x0f, 0x0f, 0x0f,
    0x10, 0x10, 0x10, 0x11, 0x11, 0x11, 0x12, 0x12, 0x12, 0x13, 0x13, 0x13,
    0x14, 0x14, 0x14, 0x15, 0x15, 0x15, 0x16, 0x16, 0x16, 0x17, 0x17, 0x17,
    0x18, 0x18, 0x18, 0x19, 0x19, 0x19, 0x1a, 0x1a, 0x1a, 0x1b, 0x1b, 0x1b,
    0x1c, 0x1c, 0x1c, 0x1d, 0x1d, 0x1d, 0x1e, 0x1e, 0x1e, 0x1f, 0x1f, 0x1f,
    0x20, 0x20, 0x20, 0x21, 0x21, 0x21, 0x22, 0x22, 0x22, 0x23, 0x23, 0x23,
    0x24, 0x24, 0x24, 0x25, 0x25, 0x25, 0x26, 0x26, 0x26, 0x27, 0x27, 0x27,
    0x28, 0x28, 0x28, 0x29, 0x29, 0x29, 0x2a, 0x2a, 0x2a, 0x2b, 0x2b, 0x2b,
    0x2c, 0x2c, 0x2c, 0x2d, 0x2d, 0x2d, 0x2e, 0x2e, 0x2e, 0x2f, 0x2f, 0x2f,
    0x30, 0x30, 0x30, 0x31, 0x31, 0x31, 0x32, 0x32, 0x32, 0x33, 0x33, 0x33,
    0x34, 0x34, 0x34, 0x35, 0x35, 0x35, 0x36, 0x36, 0x36, 0x37, 0x37, 0x37,
    0x38, 0x38, 0x38, 0x39, 0x39, 0x39, 0x3a, 0x3a, 0x3a, 0x3b, 0x3b, 0x3b,
    0x3c, 0x3c, 0x3c, 0x3d, 0x3d, 0x3d, 0x3e, 0x3e, 0x3e, 0x3f, 0x3f, 0x3f,
    0x40, 0x40, 0x40, 0x41, 0x41, 0x41, 0x42, 0x42, 0x42, 0x43, 0x43, 0x43,
    0x44, 0x44, 0x44, 0x45, 0x45, 0x45, 0x46, 0x46, 0x46, 0x47, 0x47, 0x47,
    0x48, 0x48, 0x48, 0x49, 0x49, 0x49, 0x4a, 0x4a, 0x4a, 0x4b, 0x4b, 0x4b,
    0x4c, 0x4c, 0x4c, 0x4d, 0x4d, 0x4d, 0x4e, 0x4e, 0x4e, 0x4f, 0x4f, 0x4f,
    0x50, 0x50, 0x50, 0x51, 0x51, 0x51, 0x52, 0x52, 0x52, 0x53, 0x53, 0x53,
    0x54, 0x54, 0x54, 0x55, 0x55, 0x55, 0x56, 0x56, 0x56, 0x57, 0x57, 0x57,
    0x58, 0x58, 0x58, 0x59, 0x59, 0x59, 0x5a, 0x5a, 0x5a, 0x5b, 0x5b, 0x5b,
    0x5c, 0x5c, 0x5c, 0x5d, 0x5d, 0x5d, 0x5e, 0x5e, 0x5e, 0x5f, 0x5f, 0x5f,
    0x60, 0x60, 0x60, 0x61, 0x61, 0x61, 0x62, 0x62, 0x62, 0x63, 0x63, 0x63,
    0x64, 0x64, 0x64, 0x65, 0x65, 0x65, 0x66, 0x66, 0x66, 0x67, 0x67, 0x67,
    0x68, 0x68, 0x68, 0x69, 0x69, 0x69, 0x6a, 0x6a, 0x6a, 0x6b, 0x6b, 0x6b,
    0x6c, 0x6c, 0x6c, 0x6d, 0x6d, 0x6d, 0x6e, 0x6e, 0x6e, 0x6f, 0x6f, 0x6f,
    0x70, 0x70, 0x70, 0x71, 0x71, 0x71, 0x72, 0x72, 0x72, 0x73, 0x73, 0x73,
    0x74, 0x74, 0x74, 0x75, 0x75, 0x75, 0x76, 0x76, 0x76, 0x77, 0x77, 0x77,
    0x78, 0x78, 0x78, 0x79, 0x79, 0x79, 0x7a, 0x7a, 0x7a, 0x7b, 0x7b, 0x7b,
    0x7c, 0x7c, 0x7c, 0x7d, 0x7d, 0x7d, 0x7e, 0x7e, 0x7e, 0x7f, 0x7f, 0x7f,
    0x80, 0x80, 0x80, 0x81, 0x81, 0x81, 0x82, 0x82, 0x82, 0x83, 0x83, 0x83,
    0x84, 0x84, 0x84, 0x85, 0x85, 0x85, 0x86, 0x86, 0x86, 0x87, 0x87, 0x87,
    0x88, 0x88, 0x88, 0x89, 0x89, 0x89, 0x8a, 0x8a, 0x8a, 0x8b, 0x8b, 0x8b,
    0x8c, 0x8c, 0x8c, 0x8d, 0x8d, 0x8d, 0x8e, 0x8e, 0x8e, 0x8f, 0x8f, 0x8f,
    0x90, 0x90, 0x90, 0x91, 0x91, 0x91, 0x92, 0x92, 0x92, 0x93, 0x93, 0x93,
    0x94, 0x94, 0x94, 0x95, 0x95, 0x95, 0x96, 0x96, 0x96, 0x97, 0x97, 0x97,
    0x98, 0x98, 0x98, 0x99, 0x99, 0x99, 0x9a, 0x9a, 0x9a, 0x9b, 0x9b, 0x9b,
    0x9c, 0x9c, 0x9c, 0x9d, 0x9d, 0x9d, 0x9e, 0x9e, 0x9e, 0x9f, 0x9f, 0x9f,
    0xa0, 0xa0, 0xa0, 0xa1, 0xa1, 0xa1, 0xa2, 0xa2, 0xa2, 0xa3, 0xa3, 0xa3,
    0xa4, 0xa4, 0xa4, 0xa5, 0xa5, 0xa5, 0xa6, 0xa6, 0xa6, 0xa7, 0xa7, 0xa7,
    0xa8, 0xa8, 0xa8, 0xa9, 0xa9, 0xa9, 0xaa, 0xaa, 0xaa, 0xab, 0xab, 0xab,
    0xac, 0xac, 0xac, 0xad, 0xad, 0xad, 0xae, 0xae, 0xae, 0xaf, 0xaf, 0xaf,
    0xb0, 0xb0, 0xb0, 0xb1, 0xb1, 0xb1, 0xb2, 0xb2, 0xb2, 0xb3, 0xb3, 0xb3,
    0xb4, 0xb4, 0xb4, 0xb5, 0xb5, 0xb5, 0xb6, 0xb6, 0xb6, 0xb7, 0xb7, 0xb7,
    0xb8, 0xb8, 0xb8, 0xb9, 0xb9, 0xb9, 0xba, 0xba, 0xba, 0xbb, 0xbb, 0xbb,
    0xbc, 0xbc, 0xbc, 0xbd, 0xbd, 0xbd, 0xbe, 0xbe, 0xbe, 0xbf, 0xbf, 0xbf,
    0xc0, 0xc0, 0xc0, 0xc1, 0xc1, 0xc1, 0xc2, 0xc2, 0xc2, 0xc3, 0xc3, 0xc3,
    0xc4, 0xc4, 0xc4, 0xc5, 0xc5, 0xc5, 0xc6, 0xc6, 0xc6, 0xc7, 0xc7, 0xc7,
    0xc8, 0xc8, 0xc8, 0xc9, 0xc9, 0xc9, 0xca, 0xca, 0xca, 0xcb, 0xcb, 0xcb,
    0xcc, 0xcc, 0xcc, 0xcd, 0xcd, 0xcd, 0xce, 0xce, 0xce, 0xcf, 0xcf, 0xcf,
    0xd0, 0xd0, 0xd0, 0xd1, 0xd1, 0xd1, 0xd2, 0xd2, 0xd2, 0xd3, 0xd3, 0xd3,
    0xd4, 0xd4, 0xd4, 0xd5, 0xd5, 0xd5, 0xd6, 0xd6, 0xd6, 0xd7, 0xd7, 0xd7,
    0xd8, 0xd8, 0xd8, 0xd9, 0xd9, 0xd9, 0xda, 0xda, 0xda, 0xdb, 0xdb, 0xdb,
    0xdc, 0xdc, 0xdc, 0xdd, 0xdd, 0xdd, 0xde, 0xde, 0xde, 0xdf, 0xdf, 0xdf,
    0xe0, 0xe0, 0xe0, 0xe1, 0xe1, 0xe1, 0xe2, 0xe2, 0xe2, 0xe3, 0xe3, 0xe3,
    0xe4, 0xe4, 0xe4, 0xe5, 0xe5, 0xe5, 0xe6, 0xe6, 0xe6, 0xe7, 0xe7, 0xe7,
    0xe8, 0xe8, 0xe8, 0xe9, 0xe9, 0xe9, 0xea, 0xea, 0xea, 0xeb, 0xeb, 0xeb,
    0xec, 0xec, 0xec, 0xed, 0xed, 0xed, 0xee, 0xee, 0xee, 0xef, 0xef, 0xef,
    0xf0, 0xf0, 0xf0, 0xf1, 0xf1, 0xf1, 0xf2, 0xf2, 0xf2, 0xf3, 0xf3, 0xf3,
    0xf4, 0xf4, 0xf4, 0xf5, 0xf5, 0xf5, 0xf6, 0xf6, 0xf6, 0xf7, 0xf7, 0xf7,
    0xf8, 0xf8, 0xf8, 0xf9, 0xf9, 0xf9, 0xfa, 0xfa, 0xfa, 0xfb, 0xfb, 0xfb,
    0xfc, 0xfc, 0xfc, 0xfd, 0xfd, 0xfd, 0xfe, 0xfe, 0xfe, 0xff, 0xff, 0xff
};


static const unsigned char pal_xterm256[] = {
    0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x80, 0x00, 0x80, 0x80, 0x00,
    0x00, 0x00, 0x80, 0x80, 0x00, 0x80, 0x00, 0x80, 0x80, 0xc0, 0xc0, 0xc0,
    0x80, 0x80, 0x80, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0xff, 0xff, 0x00,
    0x00, 0x00, 0xff, 0xff, 0x00, 0xff, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x5f, 0x00, 0x00, 0x87, 0x00, 0x00, 0xaf,
    0x00, 0x00, 0xd7, 0x00, 0x00, 0xff, 0x00, 0x5f, 0x00, 0x00, 0x5f, 0x5f,
    0x00, 0x5f, 0x87, 0x00, 0x5f, 0xaf, 0x00, 0x5f, 0xd7, 0x00, 0x5f, 0xff,
    0x00, 0x87, 0x00, 0x00, 0x87, 0x5f, 0x00, 0x87, 0x87, 0x00, 0x87, 0xaf,
    0x00, 0x87, 0xd7, 0x00, 0x87, 0xff, 0x00, 0xaf, 0x00, 0x00, 0xaf, 0x5f,
    0x00, 0xaf, 0x87, 0x00, 0xaf, 0xaf, 0x00, 0xaf, 0xd7, 0x00, 0xaf, 0xff,
    0x00, 0xd7, 0x00, 0x00, 0xd7, 0x5f, 0x00, 0xd7, 0x87, 0x00, 0xd7, 0xaf,
    0x00, 0xd7, 0xd7, 0x00, 0xd7, 0xff, 0x00, 0xff, 0x00, 0x00, 0xff, 0x5f,
    0x00, 0xff, 0x87, 0x00, 0xff, 0xaf, 0x00, 0xff, 0xd7, 0x00, 0xff, 0xff,
    0x5f, 0x00, 0x00, 0x5f, 0x00, 0x5f, 0x5f, 0x00, 0x87, 0x5f, 0x00, 0xaf,
    0x5f, 0x00, 0xd7, 0x5f, 0x00, 0xff, 0x5f, 0x5f, 0x00, 0x5f, 0x5f, 0x5f,
    0x5f, 0x5f, 0x87, 0x5f, 0x5f, 0xaf, 0x5f, 0x5f, 0xd7, 0x5f, 0x5f, 0xff,
    0x5f, 0x87, 0x00, 0x5f, 0x87, 0x5f, 0x5f, 0x87, 0x87, 0x5f, 0x87, 0xaf,
    0x5f, 0x87, 0xd7, 0x5f, 0x87, 0xff, 0x5f, 0xaf, 0x00, 0x5f, 0xaf, 0x5f,
    0x5f, 0xaf, 0x87, 0x5f, 0xaf, 0xaf, 0x5f, 0xaf, 0xd7, 0x5f, 0xaf, 0xff,
    0x5f, 0xd7, 0x00, 0x5f, 0xd7, 0x5f, 0x5f, 0xd7, 0x87, 0x5f, 0xd7, 0xaf,
    0x5f, 0xd7, 0xd7, 0x5f, 0xd7, 0xff, 0x5f, 0xff, 0x00, 0x5f, 0xff, 0x5f,
    0x5f, 0xff, 0x87, 0x5f, 0xff, 0xaf, 0x5f, 0xff, 0xd7, 0x5f, 0xff, 0xff,
    0x87, 0x00, 0x00, 0x87, 0x00, 0x5f, 0x87, 0x00, 0x87, 0x87, 0x00, 0xaf,
    0x87, 0x00, 0xd7, 0x87, 0x00, 0xff, 0x87, 0x5f, 0x00, 0x87, 0x5f, 0x5f,
    0x87, 0x5f, 0x87, 0x87, 0x5f, 0xaf, 0x87, 0x5f, 0xd7, 0x87, 0x5f, 0xff,
    0x87, 0x87, 0x00, 0x87, 0x87, 0x5f, 0x87, 0x87, 0x87, 0x87, 0x87, 0xaf,
    0x87, 0x87, 0xd7, 0x87, 0x87, 0xff, 0x87, 0xaf, 0x00, 0x87, 0xaf, 0x5f,
    0x87, 0xaf, 0x87, 0x87, 0xaf, 0xaf, 0x87, 0xaf, 0xd7, 0x87, 0xaf, 0xff,
    0x87, 0xd7, 0x00, 0x87, 0xd7, 0x5f, 0x87, 0xd7, 0x87, 0x87, 0xd7, 0xaf,
    0x87, 0xd7, 0xd7, 0x87, 0xd7, 0xff, 0x87, 0xff, 0x00, 0x87, 0xff, 0x5f,
    0x87, 0xff, 0x87, 0x87, 0xff, 0xaf, 0x87, 0xff, 0xd7, 0x87, 0xff, 0xff,
    0xaf, 0x00, 0x00, 0xaf, 0x00, 0x5f, 0xaf, 0x00, 0x87, 0xaf, 0x00, 0xaf,
    0xaf, 0x00, 0xd7, 0xaf, 0x00, 0xff, 0xaf, 0x5f, 0x00, 0xaf, 0x5f, 0x5f,
    0xaf, 0x5f, 0x87, 0xaf, 0x5f, 0xaf, 0xaf, 0x5f, 0xd7, 0xaf, 0x5f, 0xff,
    0xaf, 0x87, 0x00, 0xaf, 0x87, 0x5f, 0xaf, 0x87, 0x87, 0xaf, 0x87, 0xaf,
    0xaf, 0x87, 0xd7, 0xaf, 0x87, 0xff, 0xaf, 0xaf, 0x00, 0xaf, 0xaf, 0x5f,
    0xaf, 0xaf, 0x87, 0xaf, 0xaf, 0xaf, 0xaf, 0xaf, 0xd7, 0xaf, 0xaf, 0xff,
    0xaf, 0xd7, 0x00, 0xaf, 0xd7, 0x5f, 0xaf, 0xd7, 0x87, 0xaf, 0xd7, 0xaf,
    0xaf, 0xd7, 0xd7, 0xaf, 0xd7, 0xff, 0xaf, 0xff, 0x00, 0xaf, 0xff, 0x5f,
    0xaf, 0xff, 0x87, 0xaf, 0xff, 0xaf, 0xaf, 0xff, 0xd7, 0xaf, 0xff, 0xff,
    0xd7, 0x00, 0x00, 0xd7, 0x00, 0x5f, 0xd7, 0x00, 0x87, 0xd7, 0x00, 0xaf,
    0xd7, 0x00, 0xd7, 0xd7, 0x00, 0xff, 0xd7, 0x5f, 0x00, 0xd7, 0x5f, 0x5f,
    0xd7, 0x5f, 0x87, 0xd7, 0x5f, 0xaf, 0xd7, 0x5f, 0xd7, 0xd7, 0x5f, 0xff,
    0xd7, 0x87, 0x00, 0xd7, 0x87, 0x5f, 0xd7, 0x87, 0x87, 0xd7, 0x87, 0xaf,
    0xd7, 0x87, 0xd7, 0xd7, 0x87, 0xff, 0xd7, 0xaf, 0x00, 0xd7, 0xaf, 0x5f,
    0xd7, 0xaf, 0x87, 0xd7, 0xaf, 0xaf, 0xd7, 0xaf, 0xd7, 0xd7, 0xaf, 0xff,
    0xd7, 0xd7, 0x00, 0xd7, 0xd7, 0x5f, 0xd7, 0xd7, 0x87, 0xd7, 0xd7, 0xaf,
    0xd7, 0xd7, 0xd7, 0xd7, 0xd7, 0xff, 0xd7, 0xff, 0x00, 0xd7, 0xff, 0x5f,
    0xd7, 0xff, 0x87, 0xd7, 0xff, 0xaf, 0xd7, 0xff, 0xd7, 0xd7, 0xff, 0xff,
    0xff, 0x00, 0x00, 0xff, 0x00, 0x5f, 0xff, 0x00, 0x87, 0xff, 0x00, 0xaf,
    0xff, 0x00, 0xd7, 0xff, 0x00, 0xff, 0xff, 0x5f, 0x00, 0xff, 0x5f, 0x5f,
    0xff, 0x5f, 0x87, 0xff, 0x5f, 0xaf, 0xff, 0x5f, 0xd7, 0xff, 0x5f, 0xff,
    0xff, 0x87, 0x00, 0xff, 0x87, 0x5f, 0xff, 0x87, 0x87, 0xff, 0x87, 0xaf,
    0xff, 0x87, 0xd7, 0xff, 0x87, 0xff, 0xff, 0xaf, 0x00, 0xff, 0xaf, 0x5f,
    0xff, 0xaf, 0x87, 0xff, 0xaf, 0xaf, 0xff, 0xaf, 0xd7, 0xff, 0xaf, 0xff,
    0xff, 0xd7, 0x00, 0xff, 0xd7, 0x5f, 0xff, 0xd7, 0x87, 0xff, 0xd7, 0xaf,
    0xff, 0xd7, 0xd7, 0xff, 0xd7, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0x5f,
    0xff, 0xff, 0x87, 0xff, 0xff, 0xaf, 0xff, 0xff, 0xd7, 0xff, 0xff, 0xff,
    0x08, 0x08, 0x08, 0x12, 0x12, 0x12, 0x1c, 0x1c, 0x1c, 0x26, 0x26, 0x26,
    0x30, 0x30, 0x30, 0x3a, 0x3a, 0x3a, 0x44, 0x44, 0x44, 0x4e, 0x4e, 0x4e,
    0x58, 0x58, 0x58, 0x62, 0x62, 0x62, 0x6c, 0x6c, 0x6c, 0x76, 0x76, 0x76,
    0x80, 0x80, 0x80, 0x8a, 0x8a, 0x8a, 0x94, 0x94, 0x94, 0x9e, 0x9e, 0x9e,
    0xa8, 0xa8, 0xa8, 0xb2, 0xb2, 0xb2, 0xbc, 0xbc, 0xbc, 0xc6, 0xc6, 0xc6,
    0xd0, 0xd0, 0xd0, 0xda, 0xda, 0xda, 0xe4, 0xe4, 0xe4, 0xee, 0xee, 0xee,
};


static int
sixel_dither_lut_policy_supports_shared_instance(int lut_policy)
{
    if (lut_policy == SIXEL_LUT_POLICY_CERTLUT
            || lut_policy == SIXEL_LUT_POLICY_5BIT
            || lut_policy == SIXEL_LUT_POLICY_6BIT) {
        return 1;
    }

    return 0;
}

static int
sixel_dither_lookup_shared_instance_enabled(
    sixel_dither_t const *dither,
    int lut_policy)
{
    if (!sixel_dither_lut_policy_supports_shared_instance(lut_policy)) {
        return 1;
    }

    if (dither != NULL && dither->lut_policy_shared_instance_override != 0) {
        return dither->lut_policy_shared_instance != 0;
    }

    if (lut_policy == SIXEL_LUT_POLICY_CERTLUT) {
        return sixel_lookup_policy_certlut_shared_instance_enabled();
    }
    if (lut_policy == SIXEL_LUT_POLICY_5BIT) {
        return sixel_lookup_policy_5bit_shared_instance_enabled();
    }
    if (lut_policy == SIXEL_LUT_POLICY_6BIT) {
        return sixel_lookup_policy_6bit_shared_instance_enabled();
    }

    return 1;
}

static SIXELSTATUS
sixel_dither_prepare_lookup_policy(
    sixel_lookup_policy_interface_t **lookup_policy,
    unsigned char const *palette,
    float const *palette_float,
    int depth,
    int float_depth,
    int reqcolor,
    int foptimize,
    int lut_policy,
    int shared_instance_enabled,
    sixel_dither_t const *dither,
    int pixelformat,
    int parallel_dither_active,
    sixel_lookup_policy_interface_t *reuse_policy,
    sixel_lookup_policy_interface_t **reuse_policy_slot,
    sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    sixel_lookup_policy_select_request_t select_request;
    sixel_lookup_policy_prepare_request_t request;
    sixel_lookup_policy_interface_t *prepared_policy;
    sixel_factory_t *factory;
    void *service;
    char const *policy_name;
    int optimize_lookup;
    int lut_policy_override;

    status = SIXEL_FALSE;
    memset(&select_request, 0, sizeof(select_request));
    memset(&request, 0, sizeof(request));
    prepared_policy = NULL;
    factory = NULL;
    service = NULL;
    policy_name = NULL;
    optimize_lookup = foptimize;
    lut_policy_override = 0;

    if (lookup_policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    request.palette = palette;
    request.palette_float = palette_float;
    request.depth = depth;
    request.float_depth = float_depth;
    request.reqcolor = reqcolor;
    request.pixelformat = pixelformat;
    request.parallel_dither_active = parallel_dither_active;
    request.shared_instance_enabled = (shared_instance_enabled != 0) ? 1 : 0;
    if (dither != NULL) {
        lut_policy_override = dither->lut_policy_override;
        if (lut_policy_override != 0) {
            /* Explicit lookup policies also apply to supplied palettes. */
            optimize_lookup = 1;
        }
        request.lut_policy_packing = dither->lut_policy_packing;
        request.lut_policy_packing_override =
            dither->lut_policy_packing_override;
        request.fhedt_resolution = dither->lut_policy_fhedt_resolution;
        request.fhedt_resolution_override =
            dither->lut_policy_fhedt_resolution_override;
        request.fhedt_refine = dither->lut_policy_fhedt_refine;
        request.fhedt_refine_override =
            dither->lut_policy_fhedt_refine_override;
        memcpy(request.fhedt_weights, dither->lut_policy_fhedt_weights,
               sizeof(request.fhedt_weights));
        request.fhedt_weights_override =
            dither->lut_policy_fhedt_weights_override;
        request.fhedt_shared = dither->lut_policy_fhedt_shared;
        request.fhedt_shared_override =
            dither->lut_policy_fhedt_shared_override;
        request.fhedt_use_dist2 = dither->lut_policy_fhedt_use_dist2;
        request.fhedt_use_dist2_override =
            dither->lut_policy_fhedt_use_dist2_override;
        request.fhedt_use_cache = dither->lut_policy_fhedt_use_cache;
        request.fhedt_use_cache_override =
            dither->lut_policy_fhedt_use_cache_override;
        request.fhedt_tile_xy = dither->lut_policy_fhedt_tile_xy;
        request.fhedt_tile_xy_override =
            dither->lut_policy_fhedt_tile_xy_override;
        request.fhedt_tile_depth = dither->lut_policy_fhedt_tile_depth;
        request.fhedt_tile_depth_override =
            dither->lut_policy_fhedt_tile_depth_override;
        request.fhedt_first_touch = dither->lut_policy_fhedt_first_touch;
        request.fhedt_first_touch_override =
            dither->lut_policy_fhedt_first_touch_override;
    }
    request.reuse_policy = reuse_policy;
    request.reuse_policy_slot = reuse_policy_slot;
    request.allocator = allocator;

    select_request.palette = palette;
    select_request.depth = depth;
    select_request.reqcolor = reqcolor;
    select_request.optimize_lookup = optimize_lookup;
    select_request.lut_policy = lut_policy;
    select_request.method_for_diffuse = dither != NULL
        ? dither->method_for_diffuse : SIXEL_DIFFUSE_AUTO;
    select_request.pixelformat = pixelformat;

    if (dither != NULL && (dither->use_rgb101_palette != 0 ||
                           dither->icc_workspace != NULL)) {
        /* The typed palette is authoritative even for supplied palettes.
         * Its byte view cannot prove monochrome equivalence: negative and
         * above-range colors can project to black and white. Suppress only
         * that shortcut, while preserving the requested lookup class. */
        select_request.palette = NULL;
        select_request.optimize_lookup = 1;
    }

    policy_name = sixel_lookup_policy_select_name_with_override(
        &select_request,
        lut_policy_override);
    if (policy_name == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (dither != NULL && dither->pipeline_logger != NULL) {
        sixel_timeline_logger_logf(dither->pipeline_logger,
            "lookup",
            sixel_lookup_policy_select_batch(select_request.method_for_diffuse)
                ? "batch" : "point", policy_name, -1);
    }
    if (sixel_trace_topic_is_enabled("lookup_contract")) {
        fprintf(stderr,
                "LSXLUT2|phase=palette-apply|selected=%s|explicit=%d\n",
                policy_name,
                lut_policy_override != 0 ? 1 : 0);
    }

    status = sixel_components_getservice("services/factory", &service);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    factory = (sixel_factory_t *)service;

    status = factory->vtbl->create(factory,
                                   policy_name,
                                   allocator,
                                   (void **)&prepared_policy);
    factory->vtbl->unref(factory);
    factory = NULL;
    if (SIXEL_FAILED(status)) {
        return status;
    }

    status = prepared_policy->vtbl->prepare(prepared_policy, &request);
    if (SIXEL_FAILED(status)) {
        prepared_policy->vtbl->unref(prepared_policy);
        return status;
    }

    if (*lookup_policy != NULL) {
        (*lookup_policy)->vtbl->unref(*lookup_policy);
    }
    *lookup_policy = prepared_policy;

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_dither_prepare_dither_policy(
    sixel_dither_t *dither,
    int method_for_scan,
    int pixelformat)
{
    SIXELSTATUS status;
    sixel_factory_t *factory;
    void *service;
    char const *policy_name;
    sixel_dither_policy_select_request_t select_request;
    sixel_dither_policy_prepare_request_t request;
    sixel_dither_policy_interface_t *prepared_policy;

    status = SIXEL_FALSE;
    factory = NULL;
    service = NULL;
    policy_name = NULL;
    prepared_policy = NULL;
    memset(&select_request, 0, sizeof(select_request));
    memset(&request, 0, sizeof(request));

    if (dither == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (dither->diffuse_on_gpu) {
        sixel_dither_policy_capture_options(dither, &request.options);
        request.method_for_scan = method_for_scan;
        request.pixelformat = pixelformat;
        if (dither->gpu_dither != NULL &&
                dither->gpu_dither_method != dither->method_for_diffuse) {
            dither->gpu_dither->vtbl->unref(dither->gpu_dither);
            dither->gpu_dither = NULL;
        }
        if (dither->gpu_dither == NULL) {
            status = sixel_gpu_dither_byte_create(dither->allocator,
                dither->method_for_diffuse, NULL, &dither->gpu_dither);
            if (SIXEL_FAILED(status)) return status;
            dither->gpu_dither_method = dither->method_for_diffuse;
        }
        status = dither->gpu_dither->vtbl->configure(dither->gpu_dither,
            &request);
        if (SIXEL_FAILED(status)) return status;
        if (dither->dither_policy != NULL) {
            dither->dither_policy->vtbl->unref(dither->dither_policy);
            dither->dither_policy = NULL;
            dither->dither_policy_class_name = NULL;
        }
        return SIXEL_OK;
    }
    if (dither->gpu_dither != NULL) {
        dither->gpu_dither->vtbl->unref(dither->gpu_dither);
        dither->gpu_dither = NULL;
    }
    select_request.method_for_diffuse = dither->method_for_diffuse;
    select_request.ncolors = dither->ncolors;
    select_request.pixelformat = pixelformat;
    policy_name = sixel_dither_policy_select_name(&select_request);
    if (policy_name == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    sixel_dither_policy_capture_options(dither, &request.options);
    request.method_for_scan = method_for_scan;
    request.pixelformat = pixelformat;

    /* Positional components coexist with the CPU fallback. Error diffusion
     * still chooses its GPU-only working palette in the branch above. */
    if (dither->gpu_policy != SIXEL_GPU_POLICY_OFF &&
            sixel_gpu_dither_byte_program(dither->method_for_diffuse) != NULL) {
        status = sixel_gpu_dither_byte_create(dither->allocator,
            dither->method_for_diffuse, NULL, &dither->gpu_dither);
        if (status == SIXEL_OK) {
            /* A later return to a diffusion component must replace this
             * positional component even when that old kind was cached. */
            dither->gpu_dither_method = dither->method_for_diffuse;
            status = dither->gpu_dither->vtbl->configure(dither->gpu_dither,
                &request);
            if (status != SIXEL_OK) {
                dither->gpu_dither->vtbl->unref(dither->gpu_dither);
                dither->gpu_dither = NULL;
            }
        }
        if (status != SIXEL_OK && status != SIXEL_FEATURE_ERROR) return status;
    }

    if (dither->dither_policy != NULL
            && dither->dither_policy_class_name != NULL
            && strcmp(dither->dither_policy_class_name, policy_name) == 0) {
        status = dither->dither_policy->vtbl->prepare(
            dither->dither_policy,
            &request);
        return status;
    }

    status = sixel_components_getservice("services/factory", &service);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    factory = (sixel_factory_t *)service;

    status = factory->vtbl->create(factory,
                                   policy_name,
                                   dither->allocator,
                                   (void **)&prepared_policy);
    factory->vtbl->unref(factory);
    factory = NULL;
    if (SIXEL_FAILED(status)) {
        return status;
    }

    status = prepared_policy->vtbl->prepare(prepared_policy, &request);
    if (SIXEL_FAILED(status)) {
        prepared_policy->vtbl->unref(prepared_policy);
        return status;
    }

    if (dither->dither_policy != NULL) {
        dither->dither_policy->vtbl->unref(dither->dither_policy);
        dither->dither_policy = NULL;
    }
    dither->dither_policy = prepared_policy;
    dither->dither_policy_class_name = policy_name;
    return SIXEL_OK;
}

SIXELSTATUS
sixel_dither_readonly_load(float *output, float const *input, size_t count,
    struct sixel_icc_workspace const *workspace)
{
    sixel_palette_icc_samples_t icc;

    if (workspace == NULL) {
        memcpy(output, input, count * 3u * sizeof(float));
        return SIXEL_OK;
    }
    icc.source = workspace->linear;
    icc.destination = workspace->profile;
    icc.linearize = 0;
    return sixel_palette_read_icc_rgbf32(output, input, count, &icc);
}

static SIXELSTATUS
sixel_dither_apply_cpu_policy(sixel_dither_t const *dither,
    sixel_dither_policy_interface_t *policy, int pixelformat,
    sixel_dither_policy_apply_request_t const *request)
{
    if (dither->pipeline_readonly_pixels) {
        if (pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32 &&
                pixelformat != SIXEL_PIXELFORMAT_LINEARRGBFLOAT32)
            return SIXEL_LOGIC_ERROR;
        switch (dither->method_for_diffuse) {
        case SIXEL_DIFFUSE_FS:
            return sixel_dither_policy_fs_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_ATKINSON:
            return sixel_dither_policy_atkinson_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_JAJUNI:
            return sixel_dither_policy_jajuni_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_STUCKI:
            return sixel_dither_policy_stucki_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_BURKES:
            return sixel_dither_policy_burkes_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_SIERRA1:
            return sixel_dither_policy_sierra1_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_SIERRA2:
            return sixel_dither_policy_sierra2_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_SIERRA3:
            return sixel_dither_policy_sierra3_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_LSO2:
            return sixel_dither_policy_lso2_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_NONE:
            return sixel_dither_policy_none_float32_apply_readonly(
                policy, request);
        case SIXEL_DIFFUSE_A_DITHER:
        case SIXEL_DIFFUSE_X_DITHER:
        case SIXEL_DIFFUSE_BLUENOISE_DITHER:
            /* Positional policies bias a local query and do not write
             * into the FP32 frame, including when blue noise reads a map. */
            return policy->vtbl->apply(policy, request);
        default:
            return SIXEL_LOGIC_ERROR;
        }
    }
    return policy->vtbl->apply(policy, request);
}

#if SIXEL_ENABLE_THREADS
typedef struct sixel_parallel_dither_plan {
    sixel_index_t *dest;
    unsigned char *pixels;
    sixel_palette_t *palette;
    sixel_dither_policy_interface_t *dither_policy;
    sixel_lookup_policy_interface_t *lookup_policy;
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    size_t row_bytes;
    int width;
    int height;
    int band_height;
    int overlap;
    int method_for_scan;
    int lut_policy;
    int shared_lut;
    int lookup_shared_instance_enabled;
    int reqcolor;
    int pixelformat;
    int pin_threads;
    sixel_timeline_logger_t *logger;
} sixel_parallel_dither_plan_t;

/*
 * Dedicated worker state for dithering threads so it does not collide with
 * encoder worker bookkeeping when compiled as a single translation unit.
 */
typedef struct sixel_parallel_dither_state {
    sixel_lookup_policy_interface_t *lookup_policy;
} sixel_parallel_dither_state_t;

static void
sixel_parallel_dither_cleanup(void *workspace)
{
    sixel_parallel_dither_state_t *state;

    state = (sixel_parallel_dither_state_t *)workspace;
    if (state == NULL) {
        return;
    }
    if (state->lookup_policy != NULL) {
        /*
         * Each worker owns its private lookup policy instance when shared
         * caches are disabled. Release it here so threadpool teardown can
         * free the workspace without leaking per-thread caches.
         */
        state->lookup_policy->vtbl->unref(state->lookup_policy);
    }
}

static int
sixel_dither_parallel_worker(sixel_thread_pool_job_t job,
                             void *userdata,
                             void *workspace)
{
    sixel_parallel_dither_plan_t *plan;
    unsigned char const *source;
    unsigned char *copy;
    size_t required;
    size_t offset;
    int band_index;
    int y0;
    int y1;
    int in0;
    int in1;
    int rows;
    SIXELSTATUS status;
    sixel_parallel_dither_state_t *state;
    sixel_lookup_policy_interface_t *reuse_policy;
    int restore_context;
    sixel_lookup_policy_interface_t *lookup_policy;
    sixel_dither_policy_apply_request_t apply_request;
    sixel_dither_execution_t apply_request_execution;
    sixel_palette_entries_view_t entries_view;
    sixel_palette_float32_entries_view_t float32_view;

    plan = (sixel_parallel_dither_plan_t *)userdata;
    if (plan == NULL || plan->dither == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (plan->dither_policy == NULL || plan->dither_policy->vtbl == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    band_index = job.band_index;
    if (band_index < 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    y0 = band_index * plan->band_height;
    if (y0 >= plan->height) {
        return SIXEL_OK;
    }

    y1 = y0 + plan->band_height;
    if (y1 > plan->height) {
        y1 = plan->height;
    }

    in0 = y0 - plan->overlap;
    if (in0 < 0) {
        in0 = 0;
    }
    in1 = y1;
    rows = in1 - in0;
    if (rows <= 0) {
        return SIXEL_OK;
    }

    required = (size_t)rows * plan->row_bytes;
    offset = (size_t)in0 * plan->row_bytes;
    copy = NULL;
    source = plan->pixels + offset;
    if (plan->overlap > 0 && !plan->dither->pipeline_readonly_pixels) {
        copy = (unsigned char *)malloc(required);
        if (copy == NULL) {
            return SIXEL_BAD_ALLOCATION;
        }
        memcpy(copy, source, required);
        source = copy;
    }

    if (plan->logger != NULL) {
        restore_context = sixel_dither_logger_set_frame_context(
            plan->logger,
            plan->dither);
        sixel_timeline_logger_logf(plan->logger,
                          "worker",
                          "dither",
                          "start",
                          band_index,
                          in0,
                          y0,
                          y1,
                          in0,
                          in1,
                          "prepare rows=%d",
                          rows);
        if (restore_context != 0) {
            sixel_timeline_logger_clear_frame_context(plan->logger);
        }
    }

    state = (sixel_parallel_dither_state_t *)workspace;
    reuse_policy = plan->lookup_policy;
    restore_context = 0;
    if (reuse_policy != NULL) {
        /* shared prepared policy */
    } else if (state != NULL) {
        reuse_policy = state->lookup_policy;
    }
    lookup_policy = NULL;
    memset(&entries_view, 0, sizeof(entries_view));
    memset(&float32_view, 0, sizeof(float32_view));
    if (plan->palette == NULL || plan->palette->vtbl == NULL ||
        plan->palette->vtbl->get_entries == NULL ||
        plan->palette->vtbl->get_entries_float32 == NULL) {
        status = SIXEL_BAD_ARGUMENT;
        goto cleanup;
    }
    status = plan->palette->vtbl->get_entries(plan->palette, &entries_view);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    status = plan->palette->vtbl->get_entries_float32(plan->palette,
                                                      &float32_view);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    status = sixel_dither_prepare_lookup_policy(
        &lookup_policy,
        entries_view.entries,
        float32_view.entries,
        3,
        float32_view.depth,
        plan->reqcolor,
        (plan->dither != NULL) ? plan->dither->optimized : 0,
        plan->lut_policy,
        plan->lookup_shared_instance_enabled,
        plan->dither,
        plan->pixelformat,
        1,
        reuse_policy,
        NULL,
        plan->allocator);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    if (state != NULL && plan->lookup_policy == NULL) {
        if (state->lookup_policy != NULL
                && state->lookup_policy != lookup_policy) {
            state->lookup_policy->vtbl->unref(state->lookup_policy);
        }
        state->lookup_policy = lookup_policy;
        lookup_policy->vtbl->ref(lookup_policy);
    }

    /*
     * Map directly into the shared destination but suppress writes
     * before output_start.  The overlap rows are computed only to warm
     * up the error diffusion and are discarded by the output_start
     * check in the renderer, so neighboring bands never clobber each
     * other's body.
     */
    memset(&apply_request, 0, sizeof(apply_request));
    apply_request.result = plan->dest + (size_t)in0 * plan->width;
    apply_request.data = (unsigned char *)source;
    apply_request.width = plan->width;
    apply_request.height = rows;
    apply_request.band_origin = in0;
    apply_request.output_start = y0;
    apply_request.depth = 3;
    apply_request.palette = entries_view.entries;
    apply_request.lookup_policy = lookup_policy;
    sixel_dither_policy_capture_execution(plan->dither,
        &apply_request_execution);
    apply_request_execution.working_palette = plan->palette;
    apply_request.execution = &apply_request_execution;
    status = sixel_dither_apply_cpu_policy(plan->dither, plan->dither_policy,
                                          plan->pixelformat, &apply_request);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    if (plan->logger != NULL) {
        restore_context = sixel_dither_logger_set_frame_context(
            plan->logger,
            plan->dither);
        sixel_timeline_logger_logf(plan->logger,
                          "worker",
                          "dither",
                          "finish",
                          band_index,
                          in1 - 1,
                          y0,
                          y1,
                          in0,
                          in1,
                          "status=%d rows=%d",
                          status,
                          rows);
        if (restore_context != 0) {
            sixel_timeline_logger_clear_frame_context(plan->logger);
        }
    }

cleanup:
    if (lookup_policy != NULL) {
        lookup_policy->vtbl->unref(lookup_policy);
        lookup_policy = NULL;
    }
    if (copy != NULL) {
        free(copy);
    }
    return status;
}

static SIXELSTATUS
sixel_dither_create_pool(sixel_thread_pool_t **pool,
                         int threads,
                         int queue_depth,
                         size_t workspace_size,
                         sixel_thread_pool_worker_function_t worker,
                         void *userdata,
                         sixel_thread_pool_workspace_cleanup_function_t
                            workspace_cleanup)
{
    sixel_threadpool_service_t *service;
    sixel_thread_pool_create_request_t request;
    void *service_object;
    SIXELSTATUS status;

    if (pool != NULL) {
        *pool = NULL;
    }
    if (pool == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    service = NULL;
    service_object = NULL;
    status = sixel_components_getservice("services/threadpool",
                                         &service_object);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    service = (sixel_threadpool_service_t *)service_object;
    if (service == NULL || service->vtbl == NULL ||
        service->vtbl->create_pool == NULL) {
        if (service != NULL && service->vtbl != NULL &&
            service->vtbl->unref != NULL) {
            service->vtbl->unref(service);
        }
        return SIXEL_BAD_ARGUMENT;
    }

    request.threads = threads;
    request.queue_size = queue_depth;
    request.workspace_size = workspace_size;
    request.worker = worker;
    request.userdata = userdata;
    request.workspace_cleanup = workspace_cleanup;
    status = service->vtbl->create_pool(service, &request, pool);
    if (service->vtbl->unref != NULL) {
        service->vtbl->unref(service);
    }

    return status;
}

static SIXELSTATUS
sixel_dither_apply_palette_parallel(sixel_parallel_dither_plan_t *plan,
                                    int threads)
{
    SIXELSTATUS status;
    sixel_thread_pool_t *pool;
    size_t depth_bytes;
    size_t workspace_size;
    int nbands;
    int queue_depth;
    int band_index;
    int stride;
    int offset;
    sixel_thread_pool_workspace_cleanup_function_t cleanup;

    if (plan == NULL || plan->palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    depth_bytes = (size_t)sixel_helper_compute_depth(plan->pixelformat);
    if (depth_bytes == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }
    plan->row_bytes = (size_t)plan->width * depth_bytes;

    nbands = (plan->height + plan->band_height - 1) / plan->band_height;
    if (nbands < 1) {
        return SIXEL_OK;
    }

    if (threads > nbands) {
        threads = nbands;
    }
    if (threads < 1) {
        threads = 1;
    }

    queue_depth = threads * 3;
    if (queue_depth > nbands) {
        queue_depth = nbands;
    }
    if (queue_depth < 1) {
        queue_depth = 1;
    }

    workspace_size = 0u;
    cleanup = NULL;
    if (plan->lookup_policy == NULL
            && plan->lut_policy != SIXEL_LUT_POLICY_NONE) {
        workspace_size = sizeof(sixel_parallel_dither_state_t);
        cleanup = sixel_parallel_dither_cleanup;
        /*
         * Worker-local caches are constructed only when the shared LUT is
         * disabled.  Allocating the workspace up front lets each thread keep
         * the configured LUT for all assigned bands instead of rebuilding it
         * every time the worker callback is invoked.
         */
    }
    status = sixel_dither_create_pool(&pool,
                                      threads,
                                      queue_depth,
                                      workspace_size,
                                      sixel_dither_parallel_worker,
                                      plan,
                                      cleanup);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    pool->vtbl->set_affinity(pool, plan->pin_threads);

    /*
     * Distribute the initial jobs so each worker starts far apart, then feed
     * follow-up work that walks downward from those seeds.  This staggered
     * order reduces contention around the top of the image and keeps later
     * assignments close to the last band a worker processed, improving cache
     * locality.
     */
    stride = (nbands + threads - 1) / threads;
    for (offset = 0; offset < stride; ++offset) {
        for (band_index = 0; band_index < threads; ++band_index) {
            sixel_thread_pool_job_t job;
            int seeded;

            seeded = band_index * stride + offset;
            if (seeded >= nbands) {
                continue;
            }
            job.band_index = seeded;
            status = pool->vtbl->push(pool, job);
            if (SIXEL_FAILED(status)) {
                pool->vtbl->finish(pool);
                pool->vtbl->unref(pool);
                return status;
            }
        }
    }

    pool->vtbl->finish(pool);
    status = pool->vtbl->get_error(pool);
    pool->vtbl->unref(pool);

    return status;
}
#endif


/* Bundle serial index-resolution inputs to avoid pcc ICE on long signatures. */
typedef struct sixel_dither_resolve_indexes_request {
    sixel_index_t *result;
    unsigned char *data;
    int width;
    int height;
    int depth;
    sixel_palette_t *palette;
    int reqcolor;
    int method_for_scan;
    int foptimize;
    int lut_policy;
    int *ncolors;
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    sixel_dither_policy_interface_t *dither_policy;
    int pixelformat;
} sixel_dither_resolve_indexes_request_t;

/*
 * Route palette application through the local dithering helper.  The
 * function keeps lookup-policy cache state on the dither object so palette
 * storage remains a simple entries/metadata component.  The flow is:
 *   1. Prepare the lookup policy for the borrowed palette views.
 *   2. Invoke IDitherPolicy.apply() to populate the index buffer.
 *   3. Return the status to the caller so palette application errors can
 *      be reported at a single site.
 */
static SIXELSTATUS
sixel_dither_resolve_indexes(
    sixel_dither_resolve_indexes_request_t const *request)
{
    SIXELSTATUS status;
    sixel_index_t *result;
    unsigned char *data;
    int width;
    int height;
    int depth;
    sixel_palette_t *palette;
    int reqcolor;
    int foptimize;
    int lut_policy;
    int *ncolors;
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    sixel_dither_policy_interface_t *dither_policy;
    int shared_lut;
    int pixelformat;
    sixel_dither_policy_apply_request_t apply_request;
    sixel_dither_execution_t apply_request_execution;
    sixel_palette_entries_view_t entries_view;
    sixel_palette_float32_entries_view_t float32_view;

    status = SIXEL_FALSE;
    memset(&entries_view, 0, sizeof(entries_view));
    memset(&float32_view, 0, sizeof(float32_view));
    if (request == NULL || request->dither == NULL ||
        request->palette == NULL ||
        request->palette->vtbl == NULL ||
        request->palette->vtbl->get_entries == NULL ||
        request->palette->vtbl->get_entries_float32 == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    result = request->result;
    data = request->data;
    width = request->width;
    height = request->height;
    depth = request->depth;
    palette = request->palette;
    reqcolor = request->reqcolor;
    foptimize = request->foptimize;
    lut_policy = request->lut_policy;
    ncolors = request->ncolors;
    allocator = request->allocator;
    dither = request->dither;
    dither_policy = request->dither_policy;
    shared_lut = sixel_dither_lookup_shared_instance_enabled(dither,
                                                             lut_policy);
    pixelformat = request->pixelformat;

    status = palette->vtbl->get_entries(palette, &entries_view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = palette->vtbl->get_entries_float32(palette, &float32_view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (entries_view.entries == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_dither_prepare_lookup_policy(
        &dither->lookup_policy,
        entries_view.entries,
        float32_view.entries,
        depth,
        float32_view.depth,
        reqcolor,
        foptimize,
        lut_policy,
        shared_lut,
        dither,
        pixelformat,
        0,
        dither->lookup_policy,
        NULL,
        allocator);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    if (dither_policy == NULL || dither_policy->vtbl == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (ncolors != NULL && dither != NULL) {
        *ncolors = dither->ncolors;
    }

    memset(&apply_request, 0, sizeof(apply_request));
    apply_request.result = result;
    apply_request.data = data;
    apply_request.width = width;
    apply_request.height = height;
    apply_request.band_origin = 0;
    apply_request.output_start = 0;
    apply_request.depth = depth;
    apply_request.palette = entries_view.entries;
    apply_request.lookup_policy = dither->lookup_policy;
    sixel_dither_policy_capture_execution(dither, &apply_request_execution);
    apply_request_execution.working_palette = palette;
    apply_request.execution = &apply_request_execution;
    status = sixel_dither_apply_cpu_policy(dither, dither_policy, pixelformat,
                                          &apply_request);

    return status;
}


static int
sixel_dither_rgb888_delta_within(unsigned char const *left,
                                 unsigned char const *right,
                                 unsigned int delta)
{
    int dr;
    int dg;
    int db;

    dr = (int)left[0] - (int)right[0];
    dg = (int)left[1] - (int)right[1];
    db = (int)left[2] - (int)right[2];
    if (dr < 0) {
        dr = -dr;
    }
    if (dg < 0) {
        dg = -dg;
    }
    if (db < 0) {
        db = -db;
    }

    return (unsigned int)dr <= delta &&
           (unsigned int)dg <= delta &&
           (unsigned int)db <= delta ? 1 : 0;
}

static int
sixel_dither_has_compatible_accumulation_hint(
    sixel_dither_t const *dither,
    int width,
    int height,
    size_t total_pixels)
{
    size_t expected_size;

    expected_size = 0u;
    if (dither == NULL || dither->pipeline_accumulation_pixels == NULL) {
        return 0;
    }
    if (dither->pipeline_accumulation_keycolor < 0 ||
        dither->pipeline_accumulation_keycolor >= SIXEL_PALETTE_MAX) {
        return 0;
    }
    if (dither->pipeline_accumulation_width != width ||
        dither->pipeline_accumulation_height != height) {
        return 0;
    }
    if (total_pixels > SIZE_MAX / 3u) {
        return 0;
    }
    expected_size = total_pixels * 3u;
    if (dither->pipeline_accumulation_pixels_size < expected_size) {
        return 0;
    }
    if (dither->pipeline_accumulation_valid_mask != NULL &&
        dither->pipeline_accumulation_valid_mask_size < total_pixels) {
        return 0;
    }

    return 1;
}

SIXEL_INTERNAL_API void
sixel_dither_6delta_row_prepare(sixel_dither_t const *dither, int y,
                                sixel_dither_6delta_row_t *row)
{
    sixel_delta_mask_t const *mask;
    size_t total_pixels;
    size_t base_index;
    int width;
    int height;

    row->pixels = NULL;
    row->valid = NULL;
    row->x_limit = 0;
    row->y = y;
    row->threshold_uniform = 1;
    row->threshold = 0u;
    if (dither == NULL || dither->pipeline_6delta_enabled == 0) {
        return;
    }
    width = dither->pipeline_accumulation_width;
    height = dither->pipeline_accumulation_height;
    if (width <= 0 || height <= 0) {
        return;
    }
    total_pixels = (size_t)width * (size_t)height;
    if (!sixel_dither_has_compatible_accumulation_hint(
            dither, width, height, total_pixels)) {
        return;
    }
    /* Frame Y must land inside the plane below a valid origin; the frame X
     * bound becomes x_limit. Compare against the remaining extent so the
     * test cannot overflow for any origin the caller supplied. */
    if (y < 0) {
        return;
    }
    if (dither->pipeline_accumulation_frame_height > 0 &&
        y >= dither->pipeline_accumulation_frame_height) {
        return;
    }
    if (dither->pipeline_accumulation_origin_x < 0 ||
        dither->pipeline_accumulation_origin_y < 0 ||
        dither->pipeline_accumulation_origin_x >= width ||
        dither->pipeline_accumulation_origin_y >= height) {
        return;
    }
    if (y >= height - dither->pipeline_accumulation_origin_y) {
        return;
    }
    row->x_limit = width - dither->pipeline_accumulation_origin_x;
    if (dither->pipeline_accumulation_frame_width > 0 &&
        dither->pipeline_accumulation_frame_width < row->x_limit) {
        row->x_limit = dither->pipeline_accumulation_frame_width;
    }
    /* Every x below x_limit then lands inside the plane row. */
    base_index = (size_t)(dither->pipeline_accumulation_origin_y + y) *
        (size_t)width + (size_t)dither->pipeline_accumulation_origin_x;
    row->pixels = dither->pipeline_accumulation_pixels + base_index * 3u;
    if (dither->pipeline_accumulation_valid_mask != NULL) {
        row->valid = dither->pipeline_accumulation_valid_mask + base_index;
    }
    /* The threshold lookup ignores cells for such a row. */
    mask = &dither->pipeline_residual_mask;
    row->threshold = dither->pipeline_6delta_threshold;
    row->threshold_uniform = mask->columns == 0 || mask->rows == 0 ||
        y >= mask->height;
}

/* Plane color of frame pixel X in ROW, or NULL when it cannot be kept. */
static unsigned char const *
sixel_dither_6delta_row_pixel(sixel_dither_6delta_row_t const *row, int x)
{
    if (row->pixels == NULL || x < 0 || x >= row->x_limit) {
        return NULL;
    }
    if (row->valid != NULL && row->valid[x] == 0u) {
        return NULL;
    }

    return row->pixels + (size_t)x * 3u;
}

SIXEL_INTERNAL_API int
sixel_dither_6delta_row_try_keep_rgb888(
    sixel_dither_t *dither,
    sixel_dither_6delta_row_t const *row,
    size_t index,
    int x,
    unsigned char const *rgb,
    int record_result,
    unsigned char const **accumulation_rgb_out,
    int *keycolor_out)
{
    unsigned char const *accumulation_pixel;
    unsigned int threshold;

    if (accumulation_rgb_out != NULL) {
        *accumulation_rgb_out = NULL;
    }
    if (keycolor_out != NULL) {
        *keycolor_out = (-1);
    }
    if (dither == NULL || rgb == NULL) {
        return 0;
    }
    /*
     * The early keep gate.  When the desired RGB is already inside the
     * caller's selected threshold metric, the policy can emit keycolor without
     * paying for a nearest-palette lookup.  This is a speed shortcut and
     * nothing more: what the caller is really owed is the post-lookup rule in
     * sixel_dither_pipeline_6delta_try_keep_after_lookup(), which keeps a
     * pixel whenever the displayed color beats every palette entry.
     *
     * The retained plane is addressed in plane coordinates, not frame
     * coordinates: a damage rectangle that moves between frames still lands on
     * the pixels the terminal shows at the same screen position.
     */
    accumulation_pixel = sixel_dither_6delta_row_pixel(row, x);
    if (accumulation_pixel == NULL) {
        return 0;
    }
    threshold = row->threshold_uniform ? row->threshold
        : sixel_delta_mask_threshold_rgb888(&dither->pipeline_residual_mask,
            x, row->y, row->threshold, rgb, accumulation_pixel);
    if (!(dither->pipeline_6delta_metric == SIXEL_DELTA_METRIC_RGB241
            ? sixel_delta_rgb241_within(rgb, accumulation_pixel, threshold)
            : sixel_dither_rgb888_delta_within(rgb, accumulation_pixel,
                                              threshold))) {
        return 0;
    }
    if (record_result != 0 &&
        dither->pipeline_accumulation_result_mask != NULL &&
        dither->pipeline_accumulation_result_mask_size > index) {
        dither->pipeline_accumulation_result_mask[index] =
            (unsigned char)(memcmp(rgb, accumulation_pixel, 3u) ? 3u : 1u);
    }
    if (accumulation_rgb_out != NULL) {
        *accumulation_rgb_out = accumulation_pixel;
    }
    if (keycolor_out != NULL) {
        *keycolor_out = dither->pipeline_accumulation_keycolor;
    }

    return 1;
}

SIXEL_INTERNAL_API int
sixel_dither_pipeline_6delta_try_keep_rgb888(
    sixel_dither_t *dither,
    size_t index,
    int x,
    int y,
    unsigned char const *rgb,
    int record_result,
    unsigned char const **accumulation_rgb_out,
    int *keycolor_out)
{
    sixel_dither_6delta_row_t row;

    sixel_dither_6delta_row_prepare(dither, y, &row);
    return sixel_dither_6delta_row_try_keep_rgb888(dither, &row, index, x,
                                                   rgb, record_result,
                                                   accumulation_rgb_out,
                                                   keycolor_out);
}

/*
 * Resolve the retained plane color for one frame pixel, or NULL when the plane
 * has nothing trustworthy there.
 */
static unsigned char const *
sixel_dither_pipeline_6delta_plane_pixel(sixel_dither_t const *dither,
                                         int x,
                                         int y)
{
    sixel_dither_6delta_row_t row;

    sixel_dither_6delta_row_prepare(dither, y, &row);
    return sixel_dither_6delta_row_pixel(&row, x);
}

static unsigned int
sixel_dither_rgb888_distance_sq(unsigned char const *a, unsigned char const *b)
{
    int dr;
    int dg;
    int db;

    dr = (int)a[0] - (int)b[0];
    dg = (int)a[1] - (int)b[1];
    db = (int)a[2] - (int)b[2];

    return (unsigned int)(dr * dr + dg * dg + db * db);
}

SIXEL_INTERNAL_API int
sixel_dither_6delta_row_try_keep_after_lookup(
    sixel_dither_t *dither,
    sixel_dither_6delta_row_t const *row,
    size_t index,
    int x,
    unsigned char const *rgb,
    unsigned char const *chosen_rgb,
    int chosen_index,
    int record_result,
    unsigned char const **accumulation_rgb_out,
    int *keycolor_out)
{
    unsigned char const *accumulation_pixel;
    /* b -> round(100*b/255) -> round(255*percent/100). The readonly
     * table avoids repeating both divisions for each selected pixel. */
    static unsigned char const wire_byte[256] = {
        0, 0, 3, 3, 5, 5, 5, 8, 8, 10, 10, 10,
        13, 13, 13, 15, 15, 18, 18, 18, 20, 20, 23, 23,
        23, 26, 26, 28, 28, 28, 31, 31, 33, 33, 33, 36,
        36, 38, 38, 38, 41, 41, 41, 43, 43, 46, 46, 46,
        48, 48, 51, 51, 51, 54, 54, 56, 56, 56, 59, 59,
        61, 61, 61, 64, 64, 64, 66, 66, 69, 69, 69, 71,
        71, 74, 74, 74, 77, 77, 79, 79, 79, 82, 82, 84,
        84, 84, 87, 87, 89, 89, 89, 92, 92, 92, 94, 94,
        97, 97, 97, 99, 99, 102, 102, 102, 105, 105, 107, 107,
        107, 110, 110, 112, 112, 112, 115, 115, 115, 117, 117, 120,
        120, 120, 122, 122, 125, 125, 125, 128, 128, 130, 130, 130,
        133, 133, 135, 135, 135, 138, 138, 140, 140, 140, 143, 143,
        143, 145, 145, 148, 148, 148, 150, 150, 153, 153, 153, 156,
        156, 158, 158, 158, 161, 161, 163, 163, 163, 166, 166, 166,
        168, 168, 171, 171, 171, 173, 173, 176, 176, 176, 179, 179,
        181, 181, 181, 184, 184, 186, 186, 186, 189, 189, 191, 191,
        191, 194, 194, 194, 196, 196, 199, 199, 199, 201, 201, 204,
        204, 204, 207, 207, 209, 209, 209, 212, 212, 214, 214, 214,
        217, 217, 217, 219, 219, 222, 222, 222, 224, 224, 227, 227,
        227, 230, 230, 232, 232, 232, 235, 235, 237, 237, 237, 240,
        240, 242, 242, 242, 245, 245, 245, 247, 247, 250, 250, 250,
        252, 252, 255, 255,
    };
    unsigned char wire[3];
    int channel;

    if (accumulation_rgb_out != NULL) {
        *accumulation_rgb_out = NULL;
    }
    if (keycolor_out != NULL) {
        *keycolor_out = (-1);
    }
    if (dither == NULL || rgb == NULL || chosen_rgb == NULL) {
        return 0;
    }
    accumulation_pixel = sixel_dither_6delta_row_pixel(row, x);
    if (accumulation_pixel == NULL) {
        return 0;
    }
    /*
     * Treat what the terminal is already showing as one more candidate in the
     * same nearest-color contest the palette just went through.  If it is at
     * least as close as the entry the lookup picked, keeping does not
     * increase this local RGB error and avoids painting. This local decision
     * does not guarantee better perceptual quality after later diffusion.
     * Ties go to keeping for the same local-error reason.
     *
     * Because the candidate is the plane's own per-pixel color, this cannot
     * repeat the failure of giving the transparency key a fixed color and
     * letting it compete: there is no fixed color involved.
     */
    /* Only the output owner can establish these byte gamma wire semantics.
     * Round the selected candidate, never the corrected source query. The
     * working palette still owns lookup and newly painted-pixel residuals. */
    if (dither->pipeline_6delta_hls_bytes != NULL) {
        if (chosen_index < 0 || (unsigned int)chosen_index >=
                dither->pipeline_6delta_hls_count) {
            return 0;
        }
        chosen_rgb = dither->pipeline_6delta_hls_bytes +
            (size_t)chosen_index * 3u;
    } else if (dither->pipeline_6delta_rgb101) {
        for (channel = 0; channel < 3; ++channel) {
            wire[channel] = wire_byte[chosen_rgb[channel]];
        }
        chosen_rgb = wire;
    }
    if (sixel_dither_rgb888_distance_sq(rgb, accumulation_pixel)
            > sixel_dither_rgb888_distance_sq(rgb, chosen_rgb)) {
        return 0;
    }
    if (record_result != 0
            && dither->pipeline_accumulation_result_mask != NULL
            && dither->pipeline_accumulation_result_mask_size > index) {
        dither->pipeline_accumulation_result_mask[index] = 1u;
    }
    if (accumulation_rgb_out != NULL) {
        *accumulation_rgb_out = accumulation_pixel;
    }
    if (keycolor_out != NULL) {
        *keycolor_out = dither->pipeline_accumulation_keycolor;
    }

    return 1;
}

SIXEL_INTERNAL_API int
sixel_dither_pipeline_6delta_try_keep_after_lookup(
    sixel_dither_t *dither,
    size_t index,
    int x,
    int y,
    unsigned char const *rgb,
    unsigned char const *chosen_rgb,
    int chosen_index,
    int record_result,
    unsigned char const **accumulation_rgb_out,
    int *keycolor_out)
{
    sixel_dither_6delta_row_t row;

    sixel_dither_6delta_row_prepare(dither, y, &row);
    return sixel_dither_6delta_row_try_keep_after_lookup(
        dither, &row, index, x, rgb, chosen_rgb, chosen_index,
        record_result, accumulation_rgb_out, keycolor_out);
}


/* Map a working RGB triplet to the gamma output coordinates of the retained
 * plane, or back. Both return 0 when a transform fails. */
SIXEL_INTERNAL_API int
sixel_dither_6delta_to_output(sixel_dither_t const *dither, int pixelformat,
                              double const *working, double *output)
{
    struct sixel_icc_workspace const *icc;
    sixel_palette_t *wire_palette;
    int colorspace;
    int n;

    icc = dither->icc_workspace;
    wire_palette = icc != NULL ? icc->wire_palette : dither->palette;
    colorspace = sixel_pixelformat_get_colorspace(pixelformat);
    for (n = 0; n < 3; ++n) {
        output[n] = working[n];
    }
    if (icc != NULL && !sixel_cdef_convert_intermediate(icc->profile,
            icc->linear, output, output)) {
        return 0;
    }
    if (dither->use_rgb101_palette &&
            (icc != NULL || !sixel_palette_output_is_gamma(wire_palette))) {
        return sixel_palette_to_output(wire_palette, output, output,
                                       colorspace);
    }
    return colorspace == SIXEL_COLORSPACE_SRGB ||
        sixel_color_convert(output, output, colorspace,
                            SIXEL_COLORSPACE_SRGB);
}

SIXEL_INTERNAL_API int
sixel_dither_6delta_from_output(sixel_dither_t const *dither, int pixelformat,
                                double const *output, double *working)
{
    struct sixel_icc_workspace const *icc;
    sixel_palette_t *wire_palette;
    int colorspace;
    int n;

    icc = dither->icc_workspace;
    wire_palette = icc != NULL ? icc->wire_palette : dither->palette;
    colorspace = sixel_pixelformat_get_colorspace(pixelformat);
    if (dither->use_rgb101_palette &&
            (icc != NULL || !sixel_palette_output_is_gamma(wire_palette))) {
        if (!sixel_palette_from_output(wire_palette, working, output,
                                       colorspace)) {
            return 0;
        }
    } else if (colorspace != SIXEL_COLORSPACE_SRGB) {
        if (!sixel_color_convert(working, output, SIXEL_COLORSPACE_SRGB,
                                 colorspace)) {
            return 0;
        }
    } else {
        for (n = 0; n < 3; ++n) {
            working[n] = output[n];
        }
    }
    return icc == NULL || sixel_cdef_convert_intermediate(icc->linear,
        icc->profile, working, working);
}

/* The registers of the wire palette as percentages, or NULL. */
SIXEL_INTERNAL_API unsigned char const *
sixel_dither_6delta_wire(sixel_dither_t const *dither, unsigned int *count)
{
    sixel_palette_t *wire_palette;
    unsigned char const *wire;

    wire_palette = dither->icc_workspace != NULL
        ? dither->icc_workspace->wire_palette : dither->palette;
    wire = NULL;
    *count = 0u;
    if (wire_palette == NULL ||
            SIXEL_FAILED(dither->pipeline_6delta_hls
                ? sixel_palette_get_hls_rgb101(wire_palette, &wire, count)
                : sixel_palette_get_rgb101(wire_palette, &wire, count))) {
        return NULL;
    }
    return wire;
}

/* Compare without clipping or rounding the corrected sample. The native
 * caller admits sRGB or P3 gamma RGB output; keep comparisons stay in the
 * selected output coordinates regardless of the workspace. Non-threshold
 * keeps must also avoid increasing emitted-color error in normalized working
 * coordinates.
 * Kept-color residuals use the transform back to the caller's workspace.
 * Compete with the emitted candidate in that case: comparing retained wire
 * RGB against an unrounded centroid would repaint even identical frames.
 * This does not snap the working palette or alter ordinary diffusion. */
SIXEL_INTERNAL_API int
sixel_dither_6delta_keep_float(
    sixel_dither_t *dither, size_t index, int x, int y, int pixelformat,
    float const *rgb, float const *chosen, int chosen_index, int record,
    float *retained)
{
    struct sixel_icc_workspace const *icc;
    unsigned char const *pixel;
    unsigned char const *wire;
    unsigned int wire_count;
    double candidate;
    double threshold;
    double keep_distance;
    double chosen_distance;
    double delta;
    double query[3];
    double history[3];
    double working[3];
    double emitted[3];
    double target[3];
    int colorspace;
    int output_transform;
    int within;
    int n;

    /* The wire register, not the working entry, is what a keep replaces. */
    (void)chosen;
    if (!SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat) ||
            dither == NULL || !dither->use_rgb101_palette) {
        return 0;
    }
    pixel = sixel_dither_pipeline_6delta_plane_pixel(dither, x, y);
    if (pixel == NULL) {
        return 0;
    }
    icc = dither->icc_workspace;
    wire = sixel_dither_6delta_wire(dither, &wire_count);
    if (wire == NULL || chosen_index < 0 ||
            (unsigned int)chosen_index >= wire_count) {
        return 0;
    }
    colorspace = sixel_pixelformat_get_colorspace(pixelformat);
    output_transform = icc != NULL ||
        !sixel_palette_output_is_gamma(dither->palette);
    for (n = 0; n < 3; ++n) {
        query[n] = rgb[n];
    }
    /* A failed transform cannot establish a safe keep. Repaint the chosen
     * entry instead, without publishing a keep bit or a clipped query. */
    if (!sixel_dither_6delta_to_output(dither, pixelformat, query, query)) {
        return 0;
    }
    threshold = (double)sixel_delta_mask_threshold_float32(
        &dither->pipeline_residual_mask, x, y,
        dither->pipeline_6delta_threshold, query, pixel) / 255.0;
    within = 1;
    keep_distance = 0.0;
    chosen_distance = 0.0;
    for (n = 0; n < 3; ++n) {
        retained[n] = (float)pixel[n] / 255.0f;
        history[n] = retained[n];
        delta = query[n] - history[n];
        within = within && fabs(delta) <= threshold;
        keep_distance += delta * delta;
        /* Match the byte projection used to update the retained plane.
         * Cast the quotient to float so excess intermediate precision cannot
         * distinguish identical wire colors. Never round the RGB sample. */
        candidate = (float)(((wire[chosen_index * 3 + n] * 255u + 50u)
            / 100u) / 255.0);
        emitted[n] = candidate;
        delta = query[n] - candidate;
        chosen_distance += delta * delta;
    }
    if (!within && keep_distance > chosen_distance) {
        return 0;
    }
    if (output_transform || colorspace != SIXEL_COLORSPACE_SRGB) {
        if (!sixel_dither_6delta_from_output(dither, pixelformat, history,
                                             working)) {
            return 0;
        }
        if (!within) {
            /* Virtual working colors can map far outside output RGB. An
             * output-only comparison can then prefer bright history over
             * the dark candidate chosen in the actual diffusion geometry.
             * Compare both emitted colors in working units too; do not
             * clamp the query or substitute the unrounded centroid. The
             * explicit output threshold remains the approximation gate. */
            if (!sixel_dither_6delta_from_output(dither, pixelformat,
                                                 emitted, target)) {
                return 0;
            }
            keep_distance = 0.0;
            chosen_distance = 0.0;
            for (n = 0; n < 3; ++n) {
                delta = (double)rgb[n] - working[n];
                keep_distance += delta * delta;
                delta = (double)rgb[n] - target[n];
                chosen_distance += delta * delta;
            }
            if (keep_distance > chosen_distance) {
                return 0;
            }
        }
        /* Bounded output RGB maps to a working triplet that fits float32.
         * Do this only for a keep; ordinary palette residuals are unchanged. */
        for (n = 0; n < 3; ++n) {
            retained[n] = (float)working[n];
        }
    }
    if (record && dither->pipeline_accumulation_result_mask != NULL &&
            index < dither->pipeline_accumulation_result_mask_size) {
        dither->pipeline_accumulation_result_mask[index] =
            (unsigned char)(within && threshold > 0.0 && keep_distance > 0.0
                ? 3u : 1u);
    }
    return 1;
}

SIXEL_INTERNAL_API int
sixel_dither_pipeline_6delta_error_mode(sixel_dither_t const *dither)
{
    if (dither == NULL) {
        return SIXEL_6DELTA_ERROR_DIFFUSE;
    }
    if (dither->pipeline_6delta_error_mode == SIXEL_6DELTA_ERROR_SKIP) {
        return SIXEL_6DELTA_ERROR_SKIP;
    }

    return SIXEL_6DELTA_ERROR_DIFFUSE;
}

static void
sixel_dither_release_pipeline_accumulation_result_mask(
    sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    if (dither->pipeline_accumulation_result_mask != NULL &&
            dither->allocator != NULL) {
        sixel_allocator_free(dither->allocator,
                             dither->pipeline_accumulation_result_mask);
    }
    dither->pipeline_accumulation_result_mask = NULL;
    dither->pipeline_accumulation_result_mask_size = 0u;
    dither->pipeline_accumulation_result_mask_capacity = 0u;
}

static SIXELSTATUS
sixel_dither_ensure_pipeline_accumulation_result_mask(
    sixel_dither_t *dither,
    size_t mask_size)
{
    unsigned char *resized;

    resized = NULL;
    if (dither == NULL || mask_size == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (dither->pipeline_accumulation_result_mask != NULL &&
            dither->pipeline_accumulation_result_mask_capacity >=
            mask_size) {
        return SIXEL_OK;
    }

    resized = (unsigned char *)sixel_allocator_realloc(
        dither->allocator,
        dither->pipeline_accumulation_result_mask,
        mask_size);
    if (resized == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither_ensure_pipeline_accumulation_result_mask: "
            "sixel_allocator_realloc() failed.");
        return SIXEL_BAD_ALLOCATION;
    }
    dither->pipeline_accumulation_result_mask = resized;
    dither->pipeline_accumulation_result_mask_capacity = mask_size;

    return SIXEL_OK;
}

static void
sixel_dither_release_pipeline_accumulation_result_rgb(
    sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    if (dither->pipeline_accumulation_result_rgb != NULL &&
            dither->allocator != NULL) {
        sixel_allocator_free(dither->allocator,
                             dither->pipeline_accumulation_result_rgb);
    }
    dither->pipeline_accumulation_result_rgb = NULL;
    dither->pipeline_accumulation_result_rgb_size = 0u;
    dither->pipeline_accumulation_result_rgb_capacity = 0u;
}

static SIXELSTATUS
sixel_dither_ensure_pipeline_accumulation_result_rgb(
    sixel_dither_t *dither,
    size_t rgb_size)
{
    unsigned char *resized;

    resized = NULL;
    if (dither == NULL || rgb_size == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (dither->pipeline_accumulation_result_rgb != NULL &&
            dither->pipeline_accumulation_result_rgb_capacity >= rgb_size) {
        return SIXEL_OK;
    }

    resized = (unsigned char *)sixel_allocator_realloc(
        dither->allocator,
        dither->pipeline_accumulation_result_rgb,
        rgb_size);
    if (resized == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither_ensure_pipeline_accumulation_result_rgb: "
            "sixel_allocator_realloc() failed.");
        return SIXEL_BAD_ALLOCATION;
    }
    dither->pipeline_accumulation_result_rgb = resized;
    dither->pipeline_accumulation_result_rgb_capacity = rgb_size;

    return SIXEL_OK;
}

/* Prepare before output workers borrow this storage. PaletteApply prepares
 * the same geometry again before publishing rows, reusing the capacity so
 * the writer's mask pointer remains valid throughout the encode. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_prepare_delta_mask(
    sixel_dither_t *dither,
    unsigned char const *transparent_mask,
    size_t transparent_mask_size,
    size_t total_pixels)
{
    SIXELSTATUS status;
    size_t index;

    status = SIXEL_FALSE;
    if (dither == NULL) {
        return SIXEL_OK;
    }
    /* A reused dither must not expose a previous frame's active mask. */
    dither->pipeline_accumulation_result_mask_size = 0u;
    if (dither->pipeline_accumulation_result_enabled == 0) {
        return SIXEL_OK;
    }
    if (!sixel_dither_has_compatible_accumulation_hint(
            dither,
            dither->pipeline_accumulation_width,
            dither->pipeline_accumulation_height,
            total_pixels)) {
        return SIXEL_OK;
    }
    status = sixel_dither_ensure_pipeline_accumulation_result_mask(
        dither,
        total_pixels);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (transparent_mask != NULL && transparent_mask_size >= total_pixels) {
        /* Source masks are boolean, not delta keep-reason flags. */
        for (index = 0; index < total_pixels; ++index) {
            dither->pipeline_accumulation_result_mask[index] =
                transparent_mask[index] != 0u ? 1u : 0u;
        }
    } else {
        memset(dither->pipeline_accumulation_result_mask, 0, total_pixels);
    }
    dither->pipeline_accumulation_result_mask_size = total_pixels;

    return SIXEL_OK;
}


/*
 * VT340 undocumented behavior regarding the color palette reported
 * by Vertis Sidus(@vrtsds):
 *     it loads the first fifteen colors as 1 through 15, and loads the
 *     sixteenth color as 0.
 */
static const unsigned char pal_vt340_mono[] = {
    /* 1   Gray-2   */  13 * 255 / 100, 13 * 255 / 100, 13 * 255 / 100,
    /* 2   Gray-4   */  26 * 255 / 100, 26 * 255 / 100, 26 * 255 / 100,
    /* 3   Gray-6   */  40 * 255 / 100, 40 * 255 / 100, 40 * 255 / 100,
    /* 4   Gray-1   */   6 * 255 / 100,  6 * 255 / 100,  6 * 255 / 100,
    /* 5   Gray-3   */  20 * 255 / 100, 20 * 255 / 100, 20 * 255 / 100,
    /* 6   Gray-5   */  33 * 255 / 100, 33 * 255 / 100, 33 * 255 / 100,
    /* 7   White 7  */  46 * 255 / 100, 46 * 255 / 100, 46 * 255 / 100,
    /* 8   Black 0  */   0 * 255 / 100,  0 * 255 / 100,  0 * 255 / 100,
    /* 9   Gray-2   */  13 * 255 / 100, 13 * 255 / 100, 13 * 255 / 100,
    /* 10  Gray-4   */  26 * 255 / 100, 26 * 255 / 100, 26 * 255 / 100,
    /* 11  Gray-6   */  40 * 255 / 100, 40 * 255 / 100, 40 * 255 / 100,
    /* 12  Gray-1   */   6 * 255 / 100,  6 * 255 / 100,  6 * 255 / 100,
    /* 13  Gray-3   */  20 * 255 / 100, 20 * 255 / 100, 20 * 255 / 100,
    /* 14  Gray-5   */  33 * 255 / 100, 33 * 255 / 100, 33 * 255 / 100,
    /* 15  White 7  */  46 * 255 / 100, 46 * 255 / 100, 46 * 255 / 100,
    /* 0   Black    */   0 * 255 / 100,  0 * 255 / 100,  0 * 255 / 100,
};


static const unsigned char pal_vt340_color[] = {
    /* 1   Blue     */  20 * 255 / 100, 20 * 255 / 100, 80 * 255 / 100,
    /* 2   Red      */  80 * 255 / 100, 13 * 255 / 100, 13 * 255 / 100,
    /* 3   Green    */  20 * 255 / 100, 80 * 255 / 100, 20 * 255 / 100,
    /* 4   Magenta  */  80 * 255 / 100, 20 * 255 / 100, 80 * 255 / 100,
    /* 5   Cyan     */  20 * 255 / 100, 80 * 255 / 100, 80 * 255 / 100,
    /* 6   Yellow   */  80 * 255 / 100, 80 * 255 / 100, 20 * 255 / 100,
    /* 7   Gray 50% */  53 * 255 / 100, 53 * 255 / 100, 53 * 255 / 100,
    /* 8   Gray 25% */  26 * 255 / 100, 26 * 255 / 100, 26 * 255 / 100,
    /* 9   Blue*    */  33 * 255 / 100, 33 * 255 / 100, 60 * 255 / 100,
    /* 10  Red*     */  60 * 255 / 100, 26 * 255 / 100, 26 * 255 / 100,
    /* 11  Green*   */  33 * 255 / 100, 60 * 255 / 100, 33 * 255 / 100,
    /* 12  Magenta* */  60 * 255 / 100, 33 * 255 / 100, 60 * 255 / 100,
    /* 13  Cyan*    */  33 * 255 / 100, 60 * 255 / 100, 60 * 255 / 100,
    /* 14  Yellow*  */  60 * 255 / 100, 60 * 255 / 100, 33 * 255 / 100,
    /* 15  Gray 75% */  80 * 255 / 100, 80 * 255 / 100, 80 * 255 / 100,
    /* 0   Black    */   0 * 255 / 100,  0 * 255 / 100,  0 * 255 / 100,
};


/* create dither context object */
SIXELAPI SIXELSTATUS
sixel_dither_new(
    sixel_dither_t    /* out */ **ppdither, /* dither object to be created */
    int               /* in */  ncolors,    /* required colors */
    sixel_allocator_t /* in */  *allocator) /* allocator, null if you use
                                               default allocator */
{
    SIXELSTATUS status = SIXEL_FALSE;
    size_t headsize;
    size_t palette_bytes;
    int quality_mode;
    sixel_palette_t *palette;
    sixel_palette_entries_request_t palette_request;
    sixel_palette_entries_view_t palette_view;

    /* ensure given pointer is not null */
    if (ppdither == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither_new: ppdither is null.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    *ppdither = NULL;

    if (allocator == NULL) {
        status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
        if (SIXEL_FAILED(status)) {
            *ppdither = NULL;
            goto end;
        }
    } else {
        sixel_allocator_ref(allocator);
    }

    if (ncolors < 0) {
        ncolors = SIXEL_PALETTE_MAX;
        quality_mode = SIXEL_QUALITY_HIGHCOLOR;
    } else {
        if (ncolors > SIXEL_PALETTE_MAX) {
            status = SIXEL_BAD_INPUT;
            goto end;
        } else if (ncolors < 1) {
            status = SIXEL_BAD_INPUT;
            sixel_helper_set_additional_message(
                "sixel_dither_new: palette colors must be more than 0");
            goto end;
        }
        quality_mode = SIXEL_QUALITY_LOW;
    }
    headsize = sizeof(sixel_dither_t);
    palette_bytes = 0u;

    *ppdither = (sixel_dither_t *)sixel_allocator_malloc(allocator, headsize);
    if (*ppdither == NULL) {
        /* The common failure exit releases this constructor's reference. */
        sixel_helper_set_additional_message(
            "sixel_dither_new: sixel_allocator_malloc() failed.");
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }

    (*ppdither)->ref = 1u;
    (*ppdither)->palette = NULL;
    (*ppdither)->icc_workspace = NULL;
    (*ppdither)->target_color = NULL;
    (*ppdither)->pipeline_target_offset = NULL;
    (*ppdither)->pipeline_target_offset_size = 0u;
    (*ppdither)->pipeline_last_target_offset = 0;
    (*ppdither)->reqcolors = ncolors;
    (*ppdither)->force_palette = 0;
    (*ppdither)->ncolors = ncolors;
    (*ppdither)->origcolors = (-1);
    (*ppdither)->keycolor = (-1);
    (*ppdither)->keycolor_reserved = 0;
    (*ppdither)->indexed_palette_colors = 0;
    sixel_dither_clear_transparent_bgcolor_hint(*ppdither);
    (*ppdither)->optimized = 0;
    (*ppdither)->bodyonly = 0;
    (*ppdither)->method_for_largest = SIXEL_LARGE_NORM;
    (*ppdither)->method_for_rep = SIXEL_REP_CENTER_BOX;
    (*ppdither)->method_for_diffuse = SIXEL_DIFFUSE_FS;
    (*ppdither)->method_for_scan = SIXEL_SCAN_AUTO;
    (*ppdither)->diffusion_deadzone = 5.0;
    (*ppdither)->diffusion_deadzone_override = 0;
    (*ppdither)->diffusion_perturb = 0.0f;
    (*ppdither)->diffusion_perturb_override = 0;
    (*ppdither)->diffusion_perturb_seed = 0;
    (*ppdither)->diffusion_perturb_seed_override = 0;
    (*ppdither)->dither_parallel_band_overwrap_override = 0;
    (*ppdither)->dither_parallel_band_overwrap = 0u;
    (*ppdither)->dither_parallel_band_width_override = 0;
    (*ppdither)->dither_parallel_band_width = 0u;
    (*ppdither)->a_dither_strength_override = 0;
    (*ppdither)->a_dither_strength = 0.150f;
    (*ppdither)->x_dither_strength_override = 0;
    (*ppdither)->x_dither_strength = 0.100f;
    (*ppdither)->bluenoise_strength_override = 0;
    (*ppdither)->bluenoise_strength = 0.055f;
    (*ppdither)->bluenoise_phase_override = 0;
    (*ppdither)->bluenoise_phase_x = 0;
    (*ppdither)->bluenoise_phase_y = 0;
    (*ppdither)->bluenoise_seed_override = 0;
    (*ppdither)->bluenoise_seed = 0;
    (*ppdither)->bluenoise_channel_override = 0;
    (*ppdither)->bluenoise_channel_rgb = 0;
    (*ppdither)->bluenoise_size_override = 0;
    (*ppdither)->bluenoise_size = 64;
    (*ppdither)->bluenoise_gradient_factor_override = 0;
    (*ppdither)->bluenoise_gradient_factor = 0.0f;
    (*ppdither)->quality_mode = quality_mode;
    (*ppdither)->requested_quality_mode = quality_mode;
    (*ppdither)->pixelformat = SIXEL_PIXELFORMAT_RGB888;
    (*ppdither)->prefer_float32 = 0;
    (*ppdither)->apply_8bit = 0;
    (*ppdither)->clamp_policy = SIXEL_DITHER_CLAMP_AUTO;
    (*ppdither)->clamp_threshold = SIXEL_DITHER_CLAMP_THRESHOLD;
    (*ppdither)->palette_snap_exact = 0;
    (*ppdither)->pipeline_metal_frame = NULL;
    (*ppdither)->pipeline_readonly_pixels = 0;
    (*ppdither)->resident_indexed = 0;
    (*ppdither)->resident_gpu_colors = 0;
    (*ppdither)->use_rgb101_palette = 0;
    (*ppdither)->standalone_palette_colors = 0;
    (*ppdither)->standalone_palette_pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    (*ppdither)->highcolor_output_definition = SIXEL_PALETTE_OUTPUT_LEGACY;
    (*ppdither)->highcolor_icc = NULL;
    (*ppdither)->pipeline_6delta_rgb101 = 0;
    (*ppdither)->pipeline_6delta_hls = 0;
    (*ppdither)->pipeline_6delta_hls_bytes = NULL;
    (*ppdither)->pipeline_6delta_hls_count = 0u;
    (*ppdither)->allocator = allocator;
    (*ppdither)->lut_policy = SIXEL_LUT_POLICY_AUTO;
    (*ppdither)->lut_policy_override = 0;
    (*ppdither)->lut_policy_shared_instance_override = 0;
    (*ppdither)->lut_policy_shared_instance = 0;
    (*ppdither)->lut_policy_packing_override = 0;
    (*ppdither)->lut_policy_packing = SIXEL_LOOKUP_PACK_LINEAR;
    (*ppdither)->lut_policy_fhedt_resolution_override = 0;
    (*ppdither)->lut_policy_fhedt_resolution = 64;
    (*ppdither)->lut_policy_fhedt_refine_override = 0;
    (*ppdither)->lut_policy_fhedt_refine = 1;
    (*ppdither)->lut_policy_fhedt_weights_override = 0;
    memset((*ppdither)->lut_policy_fhedt_weights, 0,
           sizeof((*ppdither)->lut_policy_fhedt_weights));
    (*ppdither)->lut_policy_fhedt_shared_override = 0;
    (*ppdither)->lut_policy_fhedt_shared = 1;
    (*ppdither)->lut_policy_fhedt_use_dist2_override = 0;
    (*ppdither)->lut_policy_fhedt_use_dist2 = 0;
    (*ppdither)->lut_policy_fhedt_use_cache_override = 0;
    (*ppdither)->lut_policy_fhedt_use_cache = 0;
    (*ppdither)->lut_policy_fhedt_tile_xy_override = 0;
    (*ppdither)->lut_policy_fhedt_tile_xy = 0u;
    (*ppdither)->lut_policy_fhedt_tile_depth_override = 0;
    (*ppdither)->lut_policy_fhedt_tile_depth = 0u;
    (*ppdither)->lut_policy_fhedt_first_touch_override = 0;
    (*ppdither)->lut_policy_fhedt_first_touch = 0;
    (*ppdither)->gpu_policy = SIXEL_GPU_POLICY_OFF;
    (*ppdither)->gpu_test_hooks = NULL;
    (*ppdither)->gpu_palette_threshold =
        (size_t)SIXEL_GPU_PALETTE_AUTO_THRESHOLD_DEFAULT;
    (*ppdither)->gpu_lookup = NULL;
    memset(&(*ppdither)->gpu_lookup_configuration, 0,
        sizeof((*ppdither)->gpu_lookup_configuration));
    (*ppdither)->lookup_policy = NULL;
    (*ppdither)->gpu_dither = NULL;
    (*ppdither)->lso2_gain = SIXEL_LSO2_GAIN_STANDARD;
    (*ppdither)->diffuse_on_gpu = 0;
    (*ppdither)->gpu_dither_method = SIXEL_DIFFUSE_NONE;
    (*ppdither)->dither_policy = NULL;
    (*ppdither)->dither_policy_class_name = NULL;
    (*ppdither)->quantize_model = SIXEL_QUANTIZE_MODEL_AUTO;
    (*ppdither)->final_merge_mode = SIXEL_FINAL_MERGE_AUTO;
    (*ppdither)->pipeline_row_callback = NULL;
    (*ppdither)->pipeline_row_priv = NULL;
    (*ppdither)->pipeline_index_buffer = NULL;
    (*ppdither)->pipeline_index_size = 0;
    (*ppdither)->pipeline_index_owned = 0;
    (*ppdither)->pipeline_parallel_active = 0;
    (*ppdither)->pipeline_band_height = 0;
    (*ppdither)->pipeline_band_overlap = 0;
    (*ppdither)->pipeline_last_mode = 0;
    (*ppdither)->pipeline_last_band_height = 0;
    (*ppdither)->pipeline_last_band_overlap = 0;
    (*ppdither)->pipeline_last_dither_threads = 0;
    (*ppdither)->pipeline_last_encode_threads = 0;
    (*ppdither)->pipeline_dither_threads = 0;
    (*ppdither)->pipeline_pin_threads = 1;
    (*ppdither)->pipeline_image_width = 0;
    (*ppdither)->pipeline_image_height = 0;
    sixel_dither_clear_pipeline_transparent_mask_hint(*ppdither);
    sixel_dither_clear_pipeline_accumulation_buffer_hint(*ppdither);
    (*ppdither)->pipeline_accumulation_result_mask = NULL;
    (*ppdither)->pipeline_accumulation_result_mask_size = 0u;
    (*ppdither)->pipeline_accumulation_result_mask_capacity = 0u;
    (*ppdither)->pipeline_accumulation_result_rgb = NULL;
    (*ppdither)->pipeline_accumulation_result_rgb_size = 0u;
    (*ppdither)->pipeline_accumulation_result_rgb_capacity = 0u;
    (*ppdither)->pipeline_accumulation_index_count = 0u;
    (*ppdither)->pipeline_accumulation_metal = 0;
    (*ppdither)->pipeline_accumulation_result_enabled = 0;
    (*ppdither)->bluenoise_gradient_map = NULL;
    (*ppdither)->bluenoise_gradient_map_size = 0u;
    (*ppdither)->bluenoise_gradient_width = 0;
    (*ppdither)->bluenoise_gradient_height = 0;
    (*ppdither)->pipeline_logger = NULL;
    sixel_dither_apply_record_init(*ppdither);

    status = sixel_palette_create_from_factory(&(*ppdither)->palette,
                                               allocator);
    if (SIXEL_FAILED(status)) {
        sixel_allocator_free(allocator, *ppdither);
        *ppdither = NULL;
        goto end;
    }

    palette = (*ppdither)->palette;
    memset(&palette_request, 0, sizeof(palette_request));
    palette_request.entries = NULL;
    palette_request.colors = (unsigned int)ncolors;
    palette_request.depth = 3;
    status = palette->vtbl->init_entries(palette, &palette_request);
    if (SIXEL_FAILED(status)) {
        palette->vtbl->unref(palette);
        (*ppdither)->palette = NULL;
        sixel_allocator_free(allocator, *ppdither);
        *ppdither = NULL;
        goto end;
    }
    /*
     * Ensure palette entries are fully initialized before any lookup
     * path reads them under MSan instrumentation.
     */
    memset(&palette_view, 0, sizeof(palette_view));
    status = palette->vtbl->get_entries(palette, &palette_view);
    if (SIXEL_FAILED(status)) {
        palette->vtbl->unref(palette);
        (*ppdither)->palette = NULL;
        sixel_allocator_free(allocator, *ppdither);
        *ppdither = NULL;
        goto end;
    }
    palette_bytes = palette_view.entries_size;
    if (palette_view.entries != NULL && palette_bytes > 0u) {
        memset(palette_view.entries, 0, palette_bytes);
    }

    status = SIXEL_OK;

end:
    if (SIXEL_FAILED(status)) {
        sixel_allocator_unref(allocator);
    }
    return status;
}


/* create dither context object (deprecated) */
SIXELAPI sixel_dither_t *
sixel_dither_create(
    int     /* in */ ncolors)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_dither_t *dither = NULL;

    status = sixel_dither_new(&dither, ncolors, NULL);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

end:
    return dither;
}


SIXELAPI void
sixel_dither_destroy(
    sixel_dither_t  /* in */ *dither)
{
    sixel_allocator_t *allocator;

    if (dither) {
        allocator = dither->allocator;
        if (dither->dither_policy != NULL) {
            dither->dither_policy->vtbl->unref(dither->dither_policy);
            dither->dither_policy = NULL;
            dither->dither_policy_class_name = NULL;
        }
        if (dither->gpu_dither != NULL) {
            dither->gpu_dither->vtbl->unref(dither->gpu_dither);
        }
        if (dither->gpu_lookup != NULL) {
            dither->gpu_lookup->vtbl->unref(dither->gpu_lookup);
        }
        if (dither->lookup_policy != NULL) {
            dither->lookup_policy->vtbl->unref(dither->lookup_policy);
            dither->lookup_policy = NULL;
        }
        if (dither->palette != NULL) {
            dither->palette->vtbl->unref(dither->palette);
            dither->palette = NULL;
        }
        sixel_dither_release_pipeline_accumulation_result_mask(dither);
        sixel_dither_release_pipeline_accumulation_result_rgb(dither);
        sixel_dither_clear_bluenoise_gradient_map_hint(dither);
        sixel_cdef_free(dither->highcolor_icc);
        sixel_target_color_free(dither->target_color);
        sixel_allocator_free(allocator, dither);
        sixel_allocator_unref(allocator);
    }
}


SIXELAPI void
sixel_dither_ref(
    sixel_dither_t  /* in */ *dither)
{
    if (dither == NULL) {
        return;
    }

    (void)sixel_atomic_fetch_add_u32(&dither->ref, 1u);
}


SIXELAPI void
sixel_dither_unref(
    sixel_dither_t  /* in */ *dither)
{
    unsigned int previous;

    if (dither == NULL) {
        return;
    }

    previous = sixel_atomic_fetch_sub_u32(&dither->ref, 1u);
    if (previous == 1u) {
        sixel_dither_destroy(dither);
    }
}


SIXELAPI sixel_dither_t *
sixel_dither_get(
    int     /* in */ builtin_dither)
{
    SIXELSTATUS status = SIXEL_FALSE;
    unsigned char *palette;
    int ncolors;
    int keycolor;
    sixel_dither_t *dither = NULL;
    sixel_palette_entries_request_t palette_request;

    switch (builtin_dither) {
    case SIXEL_BUILTIN_MONO_DARK:
        ncolors = 2;
        palette = (unsigned char *)pal_mono_dark;
        keycolor = 0;
        break;
    case SIXEL_BUILTIN_MONO_LIGHT:
        ncolors = 2;
        palette = (unsigned char *)pal_mono_light;
        keycolor = 0;
        break;
    case SIXEL_BUILTIN_XTERM16:
        ncolors = 16;
        palette = (unsigned char *)pal_xterm256;
        keycolor = (-1);
        break;
    case SIXEL_BUILTIN_XTERM256:
        ncolors = 256;
        palette = (unsigned char *)pal_xterm256;
        keycolor = (-1);
        break;
    case SIXEL_BUILTIN_OKLCH_LATTICE256:
        ncolors = 256;
        palette = (unsigned char *)pal_oklch_lattice256;
        keycolor = (-1);
        break;
    case SIXEL_BUILTIN_VT340_MONO:
        ncolors = 16;
        palette = (unsigned char *)pal_vt340_mono;
        keycolor = (-1);
        break;
    case SIXEL_BUILTIN_VT340_COLOR:
        ncolors = 16;
        palette = (unsigned char *)pal_vt340_color;
        keycolor = (-1);
        break;
    case SIXEL_BUILTIN_G1:
        ncolors = 2;
        palette = (unsigned char *)pal_gray_1bit;
        keycolor = (-1);
        break;
    case SIXEL_BUILTIN_G2:
        ncolors = 4;
        palette = (unsigned char *)pal_gray_2bit;
        keycolor = (-1);
        break;
    case SIXEL_BUILTIN_G4:
        ncolors = 16;
        palette = (unsigned char *)pal_gray_4bit;
        keycolor = (-1);
        break;
    case SIXEL_BUILTIN_G8:
        ncolors = 256;
        palette = (unsigned char *)pal_gray_8bit;
        keycolor = (-1);
        break;
    default:
        goto end;
    }

    status = sixel_dither_new(&dither, ncolors, NULL);
    if (SIXEL_FAILED(status)) {
        dither = NULL;
        goto end;
    }
    if (dither == NULL) {
        goto end;
    }

    memset(&palette_request, 0, sizeof(palette_request));
    palette_request.entries = palette;
    palette_request.colors = (unsigned int)ncolors;
    palette_request.depth = 3;
    status = dither->palette->vtbl->init_entries(dither->palette,
                                                 &palette_request);
    if (SIXEL_FAILED(status)) {
        sixel_dither_unref(dither);
        dither = NULL;
        goto end;
    }
    dither->keycolor = keycolor;
    dither->optimized = 1;

end:
    return dither;
}


static void
sixel_dither_set_method_for_largest(
    sixel_dither_t  /* in */ *dither,
    int             /* in */ method_for_largest)
{
    if (method_for_largest == SIXEL_LARGE_AUTO) {
        method_for_largest = SIXEL_LARGE_NORM;
    }
    dither->method_for_largest = method_for_largest;
}


static void
sixel_dither_set_method_for_rep(
    sixel_dither_t  /* in */ *dither,
    int             /* in */ method_for_rep)
{
    if (method_for_rep == SIXEL_REP_AUTO) {
        method_for_rep = dither->method_for_diffuse == SIXEL_DIFFUSE_NONE
            ? SIXEL_REP_AVERAGE_PIXELS : SIXEL_REP_AVERAGE_COLORS;
    }
    dither->method_for_rep = method_for_rep;
}


static void
sixel_dither_set_quality_mode(
    sixel_dither_t  /* in */  *dither,
    int             /* in */  quality_mode)
{
    dither->requested_quality_mode = quality_mode;

    if (quality_mode == SIXEL_QUALITY_AUTO) {
        if (dither->ncolors <= 8) {
            quality_mode = SIXEL_QUALITY_HIGH;
        } else {
            quality_mode = SIXEL_QUALITY_LOW;
        }
    }
    dither->quality_mode = quality_mode;
}


static SIXELSTATUS
sixel_dither_initialize_internal(
    sixel_dither_t  /* in */ *dither,
    unsigned char   /* in */ *data,
    int             /* in */ width,
    int             /* in */ height,
    int             /* in */ pixelformat,
    int             /* in */ method_for_largest,
    int             /* in */ method_for_rep,
    int             /* in */ quality_mode,
    sixel_palette_build_attempt_t *build_attempt)
{
    unsigned char *normalized_pixels = NULL;
    unsigned char *alpha_pixels = NULL;
    unsigned char *input_pixels;
    SIXELSTATUS status = SIXEL_FALSE;
    SIXELSTATUS attempt_status;
    size_t total_pixels;
    unsigned int payload_length;
    int method_for_largest_for_palette;
    int palette_pixelformat;
    int palette_attempt_active;
    sixel_palette_generate_request_t palette_request;
    sixel_palette_metadata_t palette_metadata;

    palette_attempt_active = 0;
    /* ensure dither object is not null */
    if (dither == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither_new: dither is null.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }

    /* increment ref count */
    sixel_dither_ref(dither);

    sixel_dither_set_pixelformat(dither, pixelformat);

    input_pixels = NULL;
    total_pixels = (size_t)width * (size_t)height;
    payload_length = 0u;
    palette_pixelformat = SIXEL_PIXELFORMAT_RGB888;

    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
        input_pixels = data;
        break;
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
    case SIXEL_PIXELFORMAT_GA88:
    case SIXEL_PIXELFORMAT_AG88:
        if (dither->keycolor >= 0) {
            int source_depth;

            source_depth = sixel_helper_compute_depth(pixelformat);
            if (source_depth <= 0) {
                status = SIXEL_BAD_ARGUMENT;
                goto end;
            }
            input_pixels = data;
            palette_pixelformat = pixelformat;
            payload_length = (unsigned int)(total_pixels * (size_t)source_depth);
            if (dither->transparent_bgcolor_valid != 0 && payload_length > 0u) {
                alpha_pixels = (unsigned char *)sixel_allocator_malloc(
                    dither->allocator,
                    payload_length);
                if (alpha_pixels == NULL) {
                    sixel_helper_set_additional_message(
                        "sixel_dither_initialize: alpha blend buffer alloc failed.");
                    status = SIXEL_BAD_ALLOCATION;
                    goto end;
                }
                memcpy(alpha_pixels, data, payload_length);
                status = sixel_dither_preblend_alpha_inplace(
                    alpha_pixels,
                    total_pixels,
                    pixelformat,
                    dither->transparent_bgcolor);
                if (SIXEL_FAILED(status)) {
                    goto end;
                }
                input_pixels = alpha_pixels;
            }
            break;
        }
        /* Without a transparent key these formats normalize to RGB888. */
        goto normalize;
    case SIXEL_PIXELFORMAT_RGBFLOAT32:
    case SIXEL_PIXELFORMAT_LINEARRGBFLOAT32:
    case SIXEL_PIXELFORMAT_OKLABFLOAT32:
    case SIXEL_PIXELFORMAT_CIELABFLOAT32:
    case SIXEL_PIXELFORMAT_DIN99DFLOAT32:
        /* The supplied format owns construction precision. Byte callers
         * normalize below; typed float callers never use a byte adapter. */
        input_pixels = data;
        palette_pixelformat = pixelformat;
        payload_length = (unsigned int)(total_pixels * 3u * sizeof(float));
        break;
    default:
    normalize:
        /* normalize pixelformat */
        normalized_pixels
            = (unsigned char *)sixel_allocator_malloc(
                dither->allocator, (size_t)(width * height * 3));
        if (normalized_pixels == NULL) {
            sixel_helper_set_additional_message(
                "sixel_dither_initialize: sixel_allocator_malloc() failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }

        status = sixel_helper_normalize_pixelformat(
            normalized_pixels,
            &pixelformat,
            data,
            pixelformat,
            width,
            height);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        input_pixels = normalized_pixels;
        break;
    }

    if (payload_length == 0u) {
        payload_length = (unsigned int)(total_pixels * 3u);
    }

    sixel_dither_set_method_for_largest(dither, method_for_largest);
    sixel_dither_set_method_for_rep(dither, method_for_rep);
    sixel_dither_set_quality_mode(dither, quality_mode);
    /* Largest-axis heuristics belong to Heckbert median-cut only. */
    method_for_largest_for_palette = SIXEL_LARGE_NORM;
    if (dither->quantize_model == SIXEL_QUANTIZE_MODEL_MEDIANCUT) {
        method_for_largest_for_palette = dither->method_for_largest;
    }

    memset(&palette_request, 0, sizeof(palette_request));
    palette_request.data = input_pixels;
    palette_request.length = payload_length;
    palette_request.pixelformat = palette_pixelformat;
    palette_request.requested_colors = (unsigned int)dither->reqcolors;
    palette_request.method_for_largest = method_for_largest_for_palette;
    /* Resolve Heckbert representatives from the diffusion selected at build
     * time, including Ward/Lloyd's final clusters. Other solvers retain their
     * own objectives. A caller that sets diffusion only after initialize()
     * uses the object's initial FS policy and does not rebuild its palette. */
    palette_request.method_for_rep =
        dither->quantize_model == SIXEL_QUANTIZE_MODEL_AUTO ||
        dither->quantize_model == SIXEL_QUANTIZE_MODEL_MEDIANCUT
            ? dither->method_for_rep : method_for_rep;
    palette_request.quality_mode = dither->quality_mode;
    palette_request.force_palette = dither->force_palette;
    palette_request.use_reversible = sixel_palette_snap_is_enabled();
    dither->palette_snap_exact = sixel_palette_snap_is_exact();
    palette_request.quantize_model = dither->quantize_model;
    palette_request.final_merge_mode = dither->final_merge_mode;
    palette_request.lut_policy = dither->lut_policy;
    palette_request.prefer_float32 = dither->prefer_float32;
    palette_request.gpu_policy = dither->gpu_policy;
    if (build_attempt != NULL) {
        status = sixel_palette_build_attempt_begin(dither->palette,
                                                   build_attempt);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        palette_attempt_active = 1;
    }
    if (dither->use_rgb101_palette != 0) {
        status = sixel_palette_generate_extended(dither->palette,
                                                   &palette_request);
    } else {
        status = dither->palette->vtbl->generate(dither->palette,
                                                 &palette_request);
    }
    if (palette_attempt_active != 0) {
        attempt_status = sixel_palette_build_attempt_finish(
            dither->palette,
            build_attempt);
        palette_attempt_active = 0;
        if (SIXEL_FAILED(attempt_status)) {
            status = attempt_status;
        }
    }
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    /* All generators publish float entries in palette_pixelformat, after
     * undoing solver-local scales. Keep those coordinates even without a
     * prepared output cache; the byte view is only a compatibility copy. */
    memset(&palette_metadata, 0, sizeof(palette_metadata));
    status = dither->palette->vtbl->get_metadata(dither->palette,
                                                 &palette_metadata);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    dither->ncolors = (int)palette_metadata.entry_count;
    dither->origcolors = (int)palette_metadata.original_colors;

    dither->optimized = 1;
    if (dither->origcolors <= dither->ncolors) {
        dither->method_for_diffuse = SIXEL_DIFFUSE_NONE;
    }

    status = SIXEL_OK;

end:
    if (palette_attempt_active != 0) {
        (void)sixel_palette_build_attempt_finish(dither->palette,
                                                 build_attempt);
    }
    if (normalized_pixels != NULL) {
        sixel_allocator_free(dither->allocator, normalized_pixels);
    }
    if (alpha_pixels != NULL) {
        sixel_allocator_free(dither->allocator, alpha_pixels);
    }

    /* decrement ref count */
    sixel_dither_unref(dither);

    return status;
}

SIXELSTATUS
sixel_dither_initialize_with_palette_attempt(
    sixel_dither_t *dither,
    unsigned char *data,
    int width,
    int height,
    int pixelformat,
    int method_for_largest,
    int method_for_rep,
    int quality_mode,
    sixel_palette_build_attempt_t *attempt)
{
    return sixel_dither_initialize_internal(dither,
                                            data,
                                            width,
                                            height,
                                            pixelformat,
                                            method_for_largest,
                                            method_for_rep,
                                            quality_mode,
                                            attempt);
}

/* Publish the destination cache and byte shadow only for the palette's
 * recorded domain. Query setters must never reinterpret those coordinates. */
static SIXELSTATUS
sixel_dither_prepare_standalone_output(sixel_dither_t *dither)
{
    sixel_palette_entries_view_t view;
    SIXELSTATUS status;
    int source_colorspace;

    source_colorspace = sixel_pixelformat_get_colorspace(
        dither->standalone_palette_pixelformat);
    status = sixel_palette_prepare_output(dither->palette, source_colorspace,
        SIXEL_PALETTE_OUTPUT_LEGACY, SIXEL_COLORSPACE_SRGB);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    memset(&view, 0, sizeof(view));
    status = dither->palette->vtbl->get_entries(dither->palette, &view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (view.entries == NULL || view.depth != 3 || view.entry_count == 0u ||
            view.entry_count > SIXEL_PALETTE_MAX) {
        return SIXEL_LOGIC_ERROR;
    }
    memcpy(dither->standalone_palette_bytes, view.entries,
        view.entry_count * 3u);
    dither->standalone_palette_colors = (int)view.entry_count;
    return SIXEL_OK;
}

SIXELAPI SIXELSTATUS
sixel_dither_initialize(
    sixel_dither_t  /* in */ *dither,
    unsigned char   /* in */ *data,
    int             /* in */ width,
    int             /* in */ height,
    int             /* in */ pixelformat,
    int             /* in */ method_for_largest,
    int             /* in */ method_for_rep,
    int             /* in */ quality_mode)
{
    sixel_palette_build_attempt_t attempt;
    SIXELSTATUS status;
    int quantizer;
    int native;
    size_t count;

    if (dither == NULL || data == NULL || width <= 0 || height <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }
    count = (size_t)width * (size_t)height;
    /* Public initialization has no encoder-owned build/output attempt.
     * Each supported three-component float format owns its source domain;
     * other policy combinations retain their existing initialization path. */
    quantizer = dither->quantize_model;
    native = (pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 ||
        pixelformat == SIXEL_PIXELFORMAT_LINEARRGBFLOAT32 ||
        pixelformat == SIXEL_PIXELFORMAT_OKLABFLOAT32 ||
        pixelformat == SIXEL_PIXELFORMAT_CIELABFLOAT32 ||
        pixelformat == SIXEL_PIXELFORMAT_DIN99DFLOAT32) &&
        (quantizer == SIXEL_QUANTIZE_MODEL_AUTO ||
         quantizer == SIXEL_QUANTIZE_MODEL_MEDIANCUT) &&
        dither->gpu_policy == SIXEL_GPU_POLICY_OFF &&
        quality_mode != SIXEL_QUALITY_HIGHCOLOR &&
        !sixel_palette_snap_is_enabled();
    if (native && (count / (size_t)width != (size_t)height ||
            count > UINT_MAX / (3u * sizeof(float)))) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    dither->standalone_palette_colors = native ? -1 : 0;
    dither->use_rgb101_palette = native;
    memset(&attempt, 0, sizeof(attempt));
    if (native) {
        dither->standalone_palette_pixelformat = pixelformat;
        attempt.heckbert.cut_sse = 1;
        attempt.heckbert.order_sse = 1;
        /* AUTO's unbinned public default is Heckbert, as in the encoder
         * resolver. Scope this effective choice to the one build only. */
        dither->quantize_model = SIXEL_QUANTIZE_MODEL_MEDIANCUT;
        sixel_palette_binning_state_init(&attempt.binning,
            SIXEL_PALETTE_BINNING_AUTO, SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT);
    }
    status = sixel_dither_initialize_internal(dither, data, width, height,
        pixelformat, method_for_largest, method_for_rep, quality_mode,
        native ? &attempt : NULL);
    dither->quantize_model = quantizer;
    if (native && SIXEL_SUCCEEDED(status)) {
        /* Cache the destination copy once. Lookup still owns the original
         * working values; preparing RGB101 never implicitly enables snap. */
        status = sixel_dither_prepare_standalone_output(dither);
    }
    if (native && SIXEL_FAILED(status)) {
        /* Failed generation may have partially replaced entries. Never
         * encode them through a lossy fallback after the caller's error. */
        dither->use_rgb101_palette = 0;
    }
    return status;
}


void
sixel_dither_set_lut_policy_with_override(sixel_dither_t *dither,
                                           int lut_policy,
                                           int lut_policy_override)
{
    int normalized;
    int previous_policy;
    int previous_override;

    if (dither == NULL) {
        return;
    }

    normalized = SIXEL_LUT_POLICY_AUTO;
    if (lut_policy == SIXEL_LUT_POLICY_5BIT
        || lut_policy == SIXEL_LUT_POLICY_6BIT
        || lut_policy == SIXEL_LUT_POLICY_CERTLUT
        || lut_policy == SIXEL_LUT_POLICY_EYTZINGER
        || lut_policy == SIXEL_LUT_POLICY_NONE
        || lut_policy == SIXEL_LUT_POLICY_FHEDT
        || lut_policy == SIXEL_LUT_POLICY_VPTREE
        || lut_policy == SIXEL_LUT_POLICY_RBC
        || lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS
        || lut_policy == SIXEL_LUT_POLICY_DELAUNAY
        || lut_policy == SIXEL_LUT_POLICY_BLOCKCULL
        || lut_policy == SIXEL_LUT_POLICY_GRIDLUT
        || lut_policy == SIXEL_LUT_POLICY_ORDERED) {
        normalized = lut_policy;
    }
    previous_policy = dither->lut_policy;
    previous_override = dither->lut_policy_override;
    dither->lut_policy = normalized;
    dither->lut_policy_override = lut_policy_override != 0 ? 1 : 0;
    if (previous_policy == normalized
            && previous_override == dither->lut_policy_override) {
        return;
    }

    /*
     * Policy transitions invalidate prepared lookup policy caches so the
     * next apply call rebuilds under the new class.
     */
    if (dither->lookup_policy != NULL) {
        dither->lookup_policy->vtbl->unref(dither->lookup_policy);
        dither->lookup_policy = NULL;
    }
}


/* set lookup table policy */
SIXELAPI void
sixel_dither_set_lut_policy(
    sixel_dither_t  /* in */ *dither,
    int             /* in */ lut_policy)
{
    sixel_dither_set_lut_policy_with_override(dither, lut_policy, 1);
}


/* get lookup table policy */
SIXELAPI int
sixel_dither_get_lut_policy(
    sixel_dither_t  /* in */ *dither)
{
    int policy;

    policy = SIXEL_LUT_POLICY_AUTO;
    if (dither != NULL) {
        policy = dither->lut_policy;
    }

    return policy;
}


/* set diffusion type, choose from enum methodForDiffuse */
SIXELAPI void
sixel_dither_set_diffusion_type(
    sixel_dither_t  /* in */ *dither,
    int             /* in */ method_for_diffuse)
{
    sixel_dither_policy_interface_t *policy;

    policy = NULL;
    if (dither == NULL) {
        return;
    }

    if (method_for_diffuse == SIXEL_DIFFUSE_AUTO) {
        if (dither->ncolors > 16) {
            method_for_diffuse = SIXEL_DIFFUSE_FS;
        } else {
            method_for_diffuse = SIXEL_DIFFUSE_ATKINSON;
        }
    }

    if (dither->method_for_diffuse == method_for_diffuse) {
        return;
    }

    dither->method_for_diffuse = method_for_diffuse;
    policy = dither->dither_policy;
    if (policy != NULL) {
        policy->vtbl->unref(policy);
        dither->dither_policy = NULL;
        dither->dither_policy_class_name = NULL;
    }
}


/* set scan order for diffusion */
SIXELAPI void
sixel_dither_set_diffusion_scan(
    sixel_dither_t  /* in */ *dither,
    int             /* in */ method_for_scan)
{
    if (method_for_scan != SIXEL_SCAN_AUTO &&
            method_for_scan != SIXEL_SCAN_RASTER &&
            method_for_scan != SIXEL_SCAN_SERPENTINE) {
        method_for_scan = SIXEL_SCAN_RASTER;
    }
    dither->method_for_scan = method_for_scan;
}


/* Set paired FS coefficient perturbation without accepting NaN. */
SIXELAPI SIXELSTATUS
sixel_dither_set_diffusion_perturb(sixel_dither_t *dither, float perturb)
{
    if (dither == NULL || !(perturb >= 0.0f && perturb <= 1.0f)) {
        return SIXEL_BAD_ARGUMENT;
    }
    dither->diffusion_perturb = perturb;
    dither->diffusion_perturb_override = 1;
    return SIXEL_OK;
}


/* The signed seed is converted modulo 2^32 by the FS policy. */
SIXELAPI SIXELSTATUS
sixel_dither_set_diffusion_perturb_seed(sixel_dither_t *dither, int seed)
{
    if (dither == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    dither->diffusion_perturb_seed = seed;
    dither->diffusion_perturb_seed_override = 1;
    return SIXEL_OK;
}


/* Update the two settings together only after complete validation. */
SIXELAPI SIXELSTATUS
sixel_dither_set_clamp_policy(sixel_dither_t *dither, int policy,
                              double threshold)
{
    if (dither == NULL || policy < SIXEL_DITHER_CLAMP_AUTO ||
            policy > SIXEL_DITHER_CLAMP_NONE || !isfinite(threshold) ||
            threshold < 1.0 || threshold > 16.0) {
        return SIXEL_BAD_ARGUMENT;
    }
    dither->clamp_policy = policy;
    dither->clamp_threshold = threshold;
    return SIXEL_OK;
}


/* get number of palette colors */
SIXELAPI int
sixel_dither_get_num_of_palette_colors(
    sixel_dither_t  /* in */ *dither)
{
    return dither->ncolors;
}


/* get number of histogram colors */
SIXELAPI int
sixel_dither_get_num_of_histogram_colors(
    sixel_dither_t /* in */ *dither)  /* dither context object */
{
    return dither->origcolors;
}


/* typoed: remained for keeping compatibility */
SIXELAPI int
sixel_dither_get_num_of_histgram_colors(
    sixel_dither_t /* in */ *dither)  /* dither context object */
{
    return sixel_dither_get_num_of_histogram_colors(dither);
}


/* get palette */
SIXELAPI unsigned char *
sixel_dither_get_palette(
    sixel_dither_t /* in */ *dither)  /* dither context object */
{
    sixel_palette_entries_view_t view;

    if (dither == NULL || dither->palette == NULL) {
        return NULL;
    }

    memset(&view, 0, sizeof(view));
    if (SIXEL_FAILED(dither->palette->vtbl->get_entries(dither->palette,
                                                        &view))) {
        return NULL;
    }

    return view.entries;
}


/* A byte assignment deliberately narrows working coordinates. Decode the
 * recorded format's compatibility representation (including opponent-axis
 * offsets/scales), then regenerate float lookup and gamma output views.
 * These working-coordinate bytes are not gamma wire colors. */
static SIXELSTATUS
sixel_dither_use_standalone_bytes(sixel_dither_t *dither)
{
    sixel_palette_float32_entries_request_t drop;
    SIXELSTATUS status;

    dither->use_rgb101_palette = 0;
    dither->standalone_palette_colors = -1;
    memset(&drop, 0, sizeof(drop));
    status = dither->palette->vtbl->init_entries_float32(dither->palette, &drop);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (dither->standalone_palette_pixelformat ==
            SIXEL_PIXELFORMAT_RGBFLOAT32) {
        dither->standalone_palette_colors = 0;
        return SIXEL_OK;
    }
    status = sixel_dither_promote_palette_rgb888_to_float32(dither->palette,
        dither->standalone_palette_pixelformat, dither->allocator);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_dither_prepare_standalone_output(dither);
    }
    if (SIXEL_SUCCEEDED(status)) {
        dither->use_rgb101_palette = 1;
    }
    return status;
}

/* set palette */
SIXELAPI void
sixel_dither_set_palette(
    sixel_dither_t /* in */ *dither,   /* dither context object */
    unsigned char  /* in */ *palette)
{
    sixel_palette_entries_request_t request;
    sixel_palette_float32_entries_request_t drop;
    SIXELSTATUS status;

    if (dither == NULL || dither->palette == NULL) {
        return;
    }

    memset(&request, 0, sizeof(request));
    request.entries = palette;
    request.colors = (unsigned int)dither->ncolors;
    request.depth = 3;
    status = dither->palette->vtbl->init_entries(dither->palette, &request);
    if (dither->standalone_palette_colors != 0) {
        dither->use_rgb101_palette = 0;
        dither->standalone_palette_colors = -1;
        if (SIXEL_SUCCEEDED(status)) {
            (void)sixel_dither_use_standalone_bytes(dither);
        }
    } else if (SIXEL_SUCCEEDED(status)) {
        /* Explicit byte assignment is a precision boundary even when the
         * assigned bytes equal the projection of the existing float view. */
        memset(&drop, 0, sizeof(drop));
        (void)dither->palette->vtbl->init_entries_float32(dither->palette,
            &drop);
    }
    dither->palette_snap_exact = 0;
}


/* Reads through the byte getter preserve float precision. An actual write
 * makes the complete byte view authoritative, just like set_palette(). */
SIXELSTATUS
sixel_dither_prepare_standalone_palette(sixel_dither_t *dither)
{
    sixel_palette_entries_view_t view;
    SIXELSTATUS status;

    if (dither->standalone_palette_colors == 0) {
        return SIXEL_OK;
    }
    if (dither->standalone_palette_colors < 0) {
        sixel_helper_set_additional_message(
            "standalone float palette requires successful initialization.");
        return SIXEL_BAD_ARGUMENT;
    }
    memset(&view, 0, sizeof(view));
    status = dither->palette->vtbl->get_entries(dither->palette, &view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (view.entries == NULL || view.depth != 3 ||
            view.entry_count !=
                (unsigned int)dither->standalone_palette_colors) {
        return SIXEL_LOGIC_ERROR;
    }
    if (memcmp(view.entries, dither->standalone_palette_bytes,
            view.entry_count * 3u) != 0) {
        status = sixel_dither_use_standalone_bytes(dither);
        if (SIXEL_FAILED(status) || dither->standalone_palette_colors == 0) {
            return status;
        }
    }
    if (dither->gpu_policy != SIXEL_GPU_POLICY_OFF) {
        sixel_helper_set_additional_message(
            "standalone float palette requires CPU spatial application.");
        return SIXEL_BAD_ARGUMENT;
    }
    /* Changing memory layout within gamma RGB is safe. A different color
     * domain needs a new palette, not a reinterpretation of its floats. */
    if (dither->pixelformat != dither->standalone_palette_pixelformat &&
            !(dither->standalone_palette_pixelformat ==
                SIXEL_PIXELFORMAT_RGBFLOAT32 &&
              dither->pixelformat == SIXEL_PIXELFORMAT_RGB888)) {
        sixel_helper_set_additional_message(
            "standalone float palette requires its initialized color "
            "space; reinitialize before changing the query domain.");
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}


/*
 * Keep this API for backward compatibility. Complexion correction was removed
 * with the legacy quantizer, so this setter now intentionally does nothing.
 */
SIXELAPI void
sixel_dither_set_complexion_score(
    sixel_dither_t /* in */ *dither,   /* dither context object */
    int            /* in */ score)     /* ignored */
{
    (void)dither;
    (void)score;
}


/* set whether omitting palette definition */
SIXELAPI void
sixel_dither_set_body_only(
    sixel_dither_t /* in */ *dither,     /* dither context object */
    int            /* in */ bodyonly)    /* 0: output palette section
                                            1: do not output palette section  */
{
    dither->bodyonly = bodyonly;
}


/*
 * Keep this API for source compatibility.
 * Palette-entry minimization is retired and always disabled internally.
 */
SIXELAPI void
sixel_dither_set_optimize_palette(
    sixel_dither_t /* in */ *dither,   /* dither context object */
    int            /* in */ do_opt)    /* 0: don't optimize palette size
                                          1: optimize palette size */
{
    (void)dither;
    (void)do_opt;
}


/* set pixelformat */
SIXELAPI void
sixel_dither_set_pixelformat(
    sixel_dither_t /* in */ *dither,     /* dither context object */
    int            /* in */ pixelformat) /* one of enum pixelFormat */
{
    /* Keep the float32 preference aligned with the requested pixelformat. */
    dither->pixelformat = pixelformat;
    dither->prefer_float32 =
        SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat) ? 1 : 0;
}


/* select final merge policy */
SIXELAPI void
sixel_dither_set_final_merge(
    sixel_dither_t /* in */ *dither,
    int            /* in */ final_merge)
{
    int mode;

    if (dither == NULL) {
        return;
    }
    mode = SIXEL_FINAL_MERGE_AUTO;
    if (final_merge == SIXEL_FINAL_MERGE_NONE
        || final_merge == SIXEL_FINAL_MERGE_WARD) {
        mode = final_merge;
    } else if (final_merge == SIXEL_FINAL_MERGE_AUTO) {
        mode = SIXEL_FINAL_MERGE_AUTO;
    }
    dither->final_merge_mode = mode;
}

/* set transparent */
SIXELAPI void
sixel_dither_set_transparent(
    sixel_dither_t /* in */ *dither,      /* dither context object */
    int            /* in */ transparent)  /* transparent color index */
{
    if (dither == NULL) {
        return;
    }
    dither->keycolor = transparent;
}

void
sixel_dither_clear_transparent_bgcolor_hint(
    sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    dither->transparent_bgcolor[0] = 0u;
    dither->transparent_bgcolor[1] = 0u;
    dither->transparent_bgcolor[2] = 0u;
    dither->transparent_bgcolor_valid = 0;
}

void
sixel_dither_set_transparent_bgcolor_hint(
    sixel_dither_t *dither,
    unsigned char const *bgcolor)
{
    if (dither == NULL) {
        return;
    }

    if (bgcolor != NULL) {
        dither->transparent_bgcolor[0] = bgcolor[0];
        dither->transparent_bgcolor[1] = bgcolor[1];
        dither->transparent_bgcolor[2] = bgcolor[2];
    } else {
        dither->transparent_bgcolor[0] = 0u;
        dither->transparent_bgcolor[1] = 0u;
        dither->transparent_bgcolor[2] = 0u;
    }
    dither->transparent_bgcolor_valid = 1;
}

void
sixel_dither_clear_pipeline_transparent_mask_hint(
    sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    dither->pipeline_transparent_mask = NULL;
    dither->pipeline_transparent_mask_size = 0u;
    dither->pipeline_transparent_keycolor = (-1);
}

SIXEL_INTERNAL_API void
sixel_dither_clear_bluenoise_gradient_map_hint(
    sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    if (dither->bluenoise_gradient_map != NULL && dither->allocator != NULL) {
        sixel_allocator_free(dither->allocator,
                             dither->bluenoise_gradient_map);
    }
    dither->bluenoise_gradient_map = NULL;
    dither->bluenoise_gradient_map_size = 0u;
    dither->bluenoise_gradient_width = 0;
    dither->bluenoise_gradient_height = 0;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_set_bluenoise_gradient_map_hint(
    sixel_dither_t *dither,
    unsigned char *gradient_map,
    size_t gradient_map_size,
    int width,
    int height)
{
    size_t expected_size;

    expected_size = 0u;

    if (dither == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    sixel_dither_clear_bluenoise_gradient_map_hint(dither);
    if (gradient_map == NULL
            || gradient_map_size == 0u
            || width <= 0
            || height <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }
    if ((size_t)width > SIZE_MAX / (size_t)height) {
        return SIXEL_BAD_INPUT;
    }
    expected_size = (size_t)width * (size_t)height;
    if (gradient_map_size < expected_size) {
        return SIXEL_BAD_INPUT;
    }

    dither->bluenoise_gradient_map = gradient_map;
    dither->bluenoise_gradient_map_size = gradient_map_size;
    dither->bluenoise_gradient_width = width;
    dither->bluenoise_gradient_height = height;

    return SIXEL_OK;
}

void
sixel_dither_set_pipeline_transparent_mask_hint(
    sixel_dither_t *dither,
    unsigned char const *transparent_mask,
    size_t transparent_mask_size,
    int keycolor)
{
    if (dither == NULL) {
        return;
    }

    sixel_dither_clear_pipeline_transparent_mask_hint(dither);
    if (transparent_mask == NULL || transparent_mask_size == 0u) {
        return;
    }
    if (keycolor < 0 || keycolor >= SIXEL_PALETTE_MAX) {
        return;
    }

    dither->pipeline_transparent_mask = transparent_mask;
    dither->pipeline_transparent_mask_size = transparent_mask_size;
    dither->pipeline_transparent_keycolor = keycolor;
}

SIXEL_INTERNAL_API void
sixel_dither_clear_pipeline_accumulation_buffer_hint(
    sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    dither->pipeline_accumulation_pixels = NULL;
    dither->pipeline_accumulation_pixels_size = 0u;
    dither->pipeline_accumulation_valid_mask = NULL;
    dither->pipeline_accumulation_valid_mask_size = 0u;
    dither->pipeline_accumulation_width = 0;
    dither->pipeline_accumulation_height = 0;
    dither->pipeline_accumulation_origin_x = 0;
    dither->pipeline_accumulation_origin_y = 0;
    dither->pipeline_accumulation_frame_width = 0;
    dither->pipeline_accumulation_frame_height = 0;
    dither->pipeline_accumulation_keycolor = (-1);
    dither->pipeline_6delta_enabled = 0;
    dither->pipeline_6delta_threshold = 0u;
    dither->pipeline_6delta_metric = SIXEL_DELTA_METRIC_MAX;
    dither->pipeline_6delta_compare = SIXEL_DELTA_COMPARE_TARGET;
    dither->pipeline_6delta_byte_weight = 0u;
    memset(&dither->pipeline_residual_mask, 0,
           sizeof(dither->pipeline_residual_mask));
    dither->pipeline_6delta_error_mode = SIXEL_6DELTA_ERROR_DIFFUSE;
}

SIXEL_INTERNAL_API void
sixel_dither_clear_pipeline_accumulation_result_mask(
    sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    dither->pipeline_accumulation_result_mask_size = 0u;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_set_pipeline_accumulation_result_mask(
    sixel_dither_t *dither,
    unsigned char *mask,
    size_t mask_size)
{
    if (dither == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    sixel_dither_release_pipeline_accumulation_result_mask(dither);
    if (mask == NULL || mask_size == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }

    dither->pipeline_accumulation_result_mask = mask;
    dither->pipeline_accumulation_result_mask_size = mask_size;
    dither->pipeline_accumulation_result_mask_capacity = mask_size;

    return SIXEL_OK;
}

SIXEL_INTERNAL_API unsigned char const *
sixel_dither_get_pipeline_accumulation_result_mask(
    sixel_dither_t const *dither,
    size_t *mask_size)
{
    if (mask_size != NULL) {
        *mask_size = 0u;
    }
    if (dither == NULL ||
            dither->pipeline_accumulation_result_mask == NULL ||
            dither->pipeline_accumulation_result_mask_size == 0u) {
        return NULL;
    }
    if (mask_size != NULL) {
        *mask_size = dither->pipeline_accumulation_result_mask_size;
    }

    return dither->pipeline_accumulation_result_mask;
}

SIXEL_INTERNAL_API void
sixel_dither_clear_pipeline_accumulation_result_rgb(
    sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    dither->pipeline_accumulation_result_rgb_size = 0u;
    dither->pipeline_accumulation_index_count = 0u;
}

SIXEL_INTERNAL_API void
sixel_dither_expand_pipeline_accumulation_indexes(sixel_dither_t *dither)
{
    unsigned char *pixels;
    size_t index;

    pixels = dither->pipeline_accumulation_result_rgb;
    index = dither->pipeline_accumulation_index_count;
    dither->pipeline_accumulation_result_rgb_size = index * 3u;
    dither->pipeline_accumulation_index_count = 0u;
    /* Expand backwards in the reserved allocation so the source indexes
     * survive a failed GPU attempt without another allocation or lookup. */
    while (index != 0) {
        --index;
        memcpy(pixels + index * 3u,
            dither->pipeline_accumulation_wire + pixels[index] * 3u, 3u);
    }
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_set_pipeline_accumulation_result_rgb(
    sixel_dither_t *dither,
    sixel_index_t const *indexes,
    size_t index_count,
    unsigned char const *palette,
    size_t palette_count)
{
    SIXELSTATUS status;
    size_t rgb_size;
    size_t index;
    size_t color_index;

    status = SIXEL_FALSE;
    rgb_size = 0u;
    index = 0u;
    color_index = 0u;
    if (dither == NULL || indexes == NULL || palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (index_count == 0u || palette_count == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (index_count > SIZE_MAX / 3u) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }

    rgb_size = index_count * 3u;
    status = sixel_dither_ensure_pipeline_accumulation_result_rgb(
        dither,
        rgb_size);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    dither->pipeline_accumulation_index_count = 0u;
    if (dither->pipeline_accumulation_metal &&
            palette_count <= SIXEL_PALETTE_MAX) {
        memcpy(dither->pipeline_accumulation_result_rgb, indexes, index_count);
        memcpy(dither->pipeline_accumulation_wire, palette, palette_count * 3u);
        for (index = palette_count; index < SIXEL_PALETTE_MAX; ++index)
            memcpy(dither->pipeline_accumulation_wire + index * 3u, palette,
                3u);
        dither->pipeline_accumulation_result_rgb_size = 0u;
        dither->pipeline_accumulation_index_count = index_count;
        return SIXEL_OK;
    }

    for (index = 0u; index < index_count; ++index) {
        color_index = (size_t)indexes[index];
        if (color_index >= palette_count) {
            color_index = 0u;
        }
        memcpy(dither->pipeline_accumulation_result_rgb + index * 3u,
               palette + color_index * 3u,
               3u);
    }

    dither->pipeline_accumulation_result_rgb_size = rgb_size;

    return SIXEL_OK;
}

SIXEL_INTERNAL_API unsigned char const *
sixel_dither_get_pipeline_accumulation_result_rgb(
    sixel_dither_t const *dither,
    size_t *rgb_size)
{
    if (rgb_size != NULL) {
        *rgb_size = 0u;
    }
    if (dither == NULL ||
            dither->pipeline_accumulation_result_rgb == NULL ||
            dither->pipeline_accumulation_result_rgb_size == 0u) {
        return NULL;
    }
    if (rgb_size != NULL) {
        *rgb_size = dither->pipeline_accumulation_result_rgb_size;
    }

    return dither->pipeline_accumulation_result_rgb;
}

SIXEL_INTERNAL_API void
sixel_dither_set_pipeline_accumulation_result_enabled(
    sixel_dither_t *dither,
    int enabled)
{
    if (dither == NULL) {
        return;
    }

    dither->pipeline_accumulation_result_enabled = enabled != 0 ? 1 : 0;
}

SIXEL_INTERNAL_API void
sixel_dither_set_pipeline_accumulation_buffer_hint(
    sixel_dither_t *dither,
    unsigned char const *pixels,
    size_t pixels_size,
    unsigned char const *valid_mask,
    size_t valid_mask_size,
    int width,
    int height,
    int origin_x,
    int origin_y,
    int frame_width,
    int frame_height,
    int keycolor,
    int sixdelta_enabled,
    unsigned int threshold,
    int error_mode)
{
    size_t expected_size;

    expected_size = 0u;
    if (dither == NULL) {
        return;
    }

    sixel_dither_clear_pipeline_accumulation_buffer_hint(dither);
    if (pixels == NULL || pixels_size == 0u || width <= 0 || height <= 0) {
        return;
    }
    if (keycolor < 0 || keycolor >= SIXEL_PALETTE_MAX) {
        return;
    }
    if (origin_x < 0 || origin_y < 0 || frame_width <= 0 ||
        frame_height <= 0) {
        return;
    }
    /*
     * Refuse a frame that does not fit inside the plane instead of silently
     * clipping it: a partially mapped frame would keep pixels against
     * unrelated plane content.
     */
    if (origin_x >= width || origin_y >= height) {
        return;
    }
    if (frame_width > width - origin_x || frame_height > height - origin_y) {
        return;
    }
    if ((size_t)width > SIZE_MAX / (size_t)height) {
        return;
    }
    expected_size = (size_t)width * (size_t)height;
    if (expected_size > SIZE_MAX / 3u) {
        return;
    }
    expected_size *= 3u;
    if (pixels_size < expected_size) {
        return;
    }
    if (valid_mask != NULL && valid_mask_size < (size_t)width *
            (size_t)height) {
        return;
    }

    dither->pipeline_accumulation_pixels = pixels;
    dither->pipeline_accumulation_pixels_size = pixels_size;
    dither->pipeline_accumulation_valid_mask = valid_mask;
    dither->pipeline_accumulation_valid_mask_size = valid_mask_size;
    dither->pipeline_accumulation_width = width;
    dither->pipeline_accumulation_height = height;
    dither->pipeline_accumulation_origin_x = origin_x;
    dither->pipeline_accumulation_origin_y = origin_y;
    dither->pipeline_accumulation_frame_width = frame_width;
    dither->pipeline_accumulation_frame_height = frame_height;
    dither->pipeline_accumulation_keycolor = keycolor;
    dither->pipeline_6delta_enabled = sixdelta_enabled != 0 ? 1 : 0;
    dither->pipeline_6delta_threshold = threshold;
    if (error_mode == SIXEL_6DELTA_ERROR_SKIP) {
        dither->pipeline_6delta_error_mode = SIXEL_6DELTA_ERROR_SKIP;
    } else {
        dither->pipeline_6delta_error_mode = SIXEL_6DELTA_ERROR_DIFFUSE;
    }
}

static void
sixel_dither_apply_record_init(sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    dither->frame_context.frame_no = 0;
    dither->frame_context.loop_no = 0;
    dither->frame_context.multiframe = 0;
    dither->frame_context.valid = 0;
    dither->apply_count = 0uL;
    dither->apply_success_count = 0uL;
    dither->last_apply_status = SIXEL_FALSE;
    dither->last_apply_depth = 0;
}

SIXEL_INTERNAL_API void
sixel_dither_clear_frame_context(sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    dither->frame_context.frame_no = 0;
    dither->frame_context.loop_no = 0;
    dither->frame_context.multiframe = 0;
    dither->frame_context.valid = 0;
}

SIXEL_INTERNAL_API void
sixel_dither_set_frame_context(sixel_dither_t *dither,
                               int frame_no,
                               int loop_no,
                               int multiframe)
{
    if (dither == NULL) {
        return;
    }

    dither->frame_context.frame_no = frame_no;
    dither->frame_context.loop_no = loop_no;
    dither->frame_context.multiframe = multiframe;
    dither->frame_context.valid = 1;
}

static void
sixel_dither_cleanup_apply_hints(sixel_dither_t *dither)
{
    if (dither == NULL) {
        return;
    }

    dither->pipeline_index_buffer = NULL;
    dither->pipeline_index_owned = 0;
    dither->pipeline_index_size = 0;
    dither->pipeline_parallel_active = 0;
    dither->pipeline_band_height = 0;
    dither->pipeline_band_overlap = 0;
    dither->pipeline_dither_threads = 0;
    dither->pipeline_image_width = 0;
    dither->pipeline_image_height = 0;
    sixel_dither_clear_pipeline_transparent_mask_hint(dither);
    sixel_dither_clear_pipeline_accumulation_buffer_hint(dither);
    sixel_dither_clear_bluenoise_gradient_map_hint(dither);
    dither->pipeline_logger = NULL;
}

static int
sixel_dither_pixelformat_has_alpha(int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
    case SIXEL_PIXELFORMAT_GA88:
    case SIXEL_PIXELFORMAT_AG88:
        return 1;
    default:
        return 0;
    }
}

static unsigned char
sixel_dither_extract_alpha_u8(unsigned char const *pixel, int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
        return pixel[3];
    case SIXEL_PIXELFORMAT_GA88:
        return pixel[1];
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
        return pixel[0];
    case SIXEL_PIXELFORMAT_AG88:
        return pixel[0];
    default:
        return 0xffu;
    }
}

static unsigned char
sixel_dither_blend_channel_u8(unsigned char source,
                              unsigned char background,
                              unsigned char alpha)
{
    unsigned int blended;

    blended = (unsigned int)source * (unsigned int)alpha
            + (unsigned int)background * (255u - (unsigned int)alpha)
            + 127u;

    return (unsigned char)(blended / 255u);
}

static unsigned char
sixel_dither_background_gray_u8(unsigned char const *background)
{
    unsigned int luma;

    luma = 299u * (unsigned int)background[0]
         + 587u * (unsigned int)background[1]
         + 114u * (unsigned int)background[2]
         + 500u;

    return (unsigned char)(luma / 1000u);
}

static SIXELSTATUS
sixel_dither_preblend_alpha_inplace(unsigned char *pixels,
                                    size_t total_pixels,
                                    int pixelformat,
                                    unsigned char const *background)
{
    size_t index;
    unsigned char alpha;
    unsigned char bg_gray;
    unsigned char *pixel;

    if (pixels == NULL || background == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    index = 0u;
    bg_gray = sixel_dither_background_gray_u8(background);
    pixel = pixels;
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGBA8888:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[3];
            if (alpha != 0xffu) {
                pixel[0] = sixel_dither_blend_channel_u8(pixel[0],
                                                         background[0],
                                                         alpha);
                pixel[1] = sixel_dither_blend_channel_u8(pixel[1],
                                                         background[1],
                                                         alpha);
                pixel[2] = sixel_dither_blend_channel_u8(pixel[2],
                                                         background[2],
                                                         alpha);
            }
            pixel += 4;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_ARGB8888:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[0];
            if (alpha != 0xffu) {
                pixel[1] = sixel_dither_blend_channel_u8(pixel[1],
                                                         background[0],
                                                         alpha);
                pixel[2] = sixel_dither_blend_channel_u8(pixel[2],
                                                         background[1],
                                                         alpha);
                pixel[3] = sixel_dither_blend_channel_u8(pixel[3],
                                                         background[2],
                                                         alpha);
            }
            pixel += 4;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_BGRA8888:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[3];
            if (alpha != 0xffu) {
                pixel[0] = sixel_dither_blend_channel_u8(pixel[0],
                                                         background[2],
                                                         alpha);
                pixel[1] = sixel_dither_blend_channel_u8(pixel[1],
                                                         background[1],
                                                         alpha);
                pixel[2] = sixel_dither_blend_channel_u8(pixel[2],
                                                         background[0],
                                                         alpha);
            }
            pixel += 4;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_ABGR8888:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[0];
            if (alpha != 0xffu) {
                pixel[1] = sixel_dither_blend_channel_u8(pixel[1],
                                                         background[2],
                                                         alpha);
                pixel[2] = sixel_dither_blend_channel_u8(pixel[2],
                                                         background[1],
                                                         alpha);
                pixel[3] = sixel_dither_blend_channel_u8(pixel[3],
                                                         background[0],
                                                         alpha);
            }
            pixel += 4;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_GA88:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[1];
            if (alpha != 0xffu) {
                pixel[0] = sixel_dither_blend_channel_u8(pixel[0],
                                                         bg_gray,
                                                         alpha);
            }
            pixel += 2;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_AG88:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[0];
            if (alpha != 0xffu) {
                pixel[1] = sixel_dither_blend_channel_u8(pixel[1],
                                                         bg_gray,
                                                         alpha);
            }
            pixel += 2;
        }
        return SIXEL_OK;
    default:
        break;
    }

    return SIXEL_BAD_ARGUMENT;
}

static SIXELSTATUS
sixel_dither_composite_alpha_to_rgb(unsigned char *dst,
                                    unsigned char const *src,
                                    size_t total_pixels,
                                    int pixelformat,
                                    unsigned char const *background)
{
    size_t index;
    unsigned char alpha;
    unsigned char gray;
    unsigned char bg_gray;
    unsigned char const *pixel;
    unsigned char *output;

    if (dst == NULL || src == NULL || background == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    index = 0u;
    bg_gray = sixel_dither_background_gray_u8(background);
    pixel = src;
    output = dst;
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGBA8888:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[3];
            output[0] = sixel_dither_blend_channel_u8(pixel[0],
                                                      background[0],
                                                      alpha);
            output[1] = sixel_dither_blend_channel_u8(pixel[1],
                                                      background[1],
                                                      alpha);
            output[2] = sixel_dither_blend_channel_u8(pixel[2],
                                                      background[2],
                                                      alpha);
            pixel += 4;
            output += 3;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_ARGB8888:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[0];
            output[0] = sixel_dither_blend_channel_u8(pixel[1],
                                                      background[0],
                                                      alpha);
            output[1] = sixel_dither_blend_channel_u8(pixel[2],
                                                      background[1],
                                                      alpha);
            output[2] = sixel_dither_blend_channel_u8(pixel[3],
                                                      background[2],
                                                      alpha);
            pixel += 4;
            output += 3;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_BGRA8888:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[3];
            output[0] = sixel_dither_blend_channel_u8(pixel[2],
                                                      background[0],
                                                      alpha);
            output[1] = sixel_dither_blend_channel_u8(pixel[1],
                                                      background[1],
                                                      alpha);
            output[2] = sixel_dither_blend_channel_u8(pixel[0],
                                                      background[2],
                                                      alpha);
            pixel += 4;
            output += 3;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_ABGR8888:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[0];
            output[0] = sixel_dither_blend_channel_u8(pixel[3],
                                                      background[0],
                                                      alpha);
            output[1] = sixel_dither_blend_channel_u8(pixel[2],
                                                      background[1],
                                                      alpha);
            output[2] = sixel_dither_blend_channel_u8(pixel[1],
                                                      background[2],
                                                      alpha);
            pixel += 4;
            output += 3;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_GA88:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[1];
            gray = sixel_dither_blend_channel_u8(pixel[0], bg_gray, alpha);
            output[0] = gray;
            output[1] = gray;
            output[2] = gray;
            pixel += 2;
            output += 3;
        }
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_AG88:
        for (index = 0u; index < total_pixels; ++index) {
            alpha = pixel[0];
            gray = sixel_dither_blend_channel_u8(pixel[1], bg_gray, alpha);
            output[0] = gray;
            output[1] = gray;
            output[2] = gray;
            pixel += 2;
            output += 3;
        }
        return SIXEL_OK;
    default:
        break;
    }

    return SIXEL_BAD_ARGUMENT;
}


SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_get_lookup_configuration(sixel_dither_t const *dither,
    int pixelformat, sixel_lookup_policy_configuration_t *configuration)
{
    sixel_lookup_policy_prepare_request_t request;

    if (dither == NULL || configuration == NULL) return SIXEL_BAD_ARGUMENT;
    memset(configuration, 0, sizeof(*configuration));
    configuration->kind = dither->lut_policy;
    configuration->pixelformat = pixelformat;
    if (dither->lut_policy != SIXEL_LUT_POLICY_FHEDT) return SIXEL_OK;
    memset(&request, 0, sizeof(request));
    request.pixelformat = pixelformat;
    request.fhedt_resolution = dither->lut_policy_fhedt_resolution;
    request.fhedt_resolution_override =
        dither->lut_policy_fhedt_resolution_override;
    request.fhedt_refine = dither->lut_policy_fhedt_refine;
    request.fhedt_refine_override =
        dither->lut_policy_fhedt_refine_override;
    request.fhedt_use_dist2 = dither->lut_policy_fhedt_use_dist2;
    request.fhedt_use_dist2_override =
        dither->lut_policy_fhedt_use_dist2_override;
    request.fhedt_use_cache = dither->lut_policy_fhedt_use_cache;
    request.fhedt_use_cache_override =
        dither->lut_policy_fhedt_use_cache_override;
    memcpy(request.fhedt_weights, dither->lut_policy_fhedt_weights,
        sizeof(request.fhedt_weights));
    request.fhedt_weights_override =
        dither->lut_policy_fhedt_weights_override;
    return sixel_lookup_policy_fhedt_resolve_configuration(&request,
        configuration);
}

/*
 * 8bit applies the palette on the work samples' byte coordinates, so a
 * float palette kept from construction has no consumer: it only hides the
 * byte palette from the component route, whose preparation rejects an
 * authoritative float palette.  Round it once, with the same format the
 * byte apply would use, and release the float entries.  RGB101 output needs
 * those coordinates and reports the conflicting request separately.
 */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_freeze_application_precision(sixel_dither_t *dither)
{
    int pixelformat;

    if (dither == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (dither->apply_8bit == 0 || dither->use_rgb101_palette != 0) {
        return SIXEL_OK;
    }
    /* The float palette shares the work samples' gamma coordinates. */
    pixelformat = SIXEL_WORKFORMAT_IS_FLOAT32(dither->pixelformat)
        ? dither->pixelformat : SIXEL_PIXELFORMAT_RGBFLOAT32;
    return sixel_palette_round_to_bytes(dither->palette, pixelformat);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_prepare_indexed_components(sixel_dither_t *dither,
    int parallel, int prepare_lookup, int include_mask)
{
    sixel_palette_entries_view_t bytes;
    sixel_palette_float32_entries_view_t floats;
    sixel_dither_policy_prepare_request_t configuration;
    int shared;
    int scan;
    SIXELSTATUS status;

    if (dither->pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            dither->prefer_float32 || dither->use_rgb101_palette ||
            (!include_mask && dither->pipeline_transparent_mask != NULL) ||
            dither->gpu_test_hooks != NULL) {
        return SIXEL_FALSE;
    }
    status = sixel_dither_prepare_standalone_palette(dither);
    if (SIXEL_FAILED(status)) return status;
    status = dither->palette->vtbl->get_entries_float32(dither->palette,
        &floats);
    if (SIXEL_FAILED(status)) return status;
    if (floats.entries != NULL) return SIXEL_FALSE;
    status = dither->palette->vtbl->get_entries(dither->palette, &bytes);
    if (SIXEL_FAILED(status)) return status;
    if (bytes.depth != 3 || bytes.entry_count != (unsigned)dither->ncolors) {
        return SIXEL_FALSE;
    }
    shared = sixel_dither_lookup_shared_instance_enabled(dither,
        dither->lut_policy);
    /* CPU-local mutable lookup cannot be shared by parallel workers.
     * Defer this CPU constraint with CPU construction: a GPU plan owns an
     * independent immutable table and does not consume that setting. */
    if (prepare_lookup && parallel && !shared) return SIXEL_FALSE;
    scan = dither->method_for_scan;
    if (scan == SIXEL_SCAN_AUTO) {
        scan = dither->method_for_diffuse == SIXEL_DIFFUSE_LSO2
            ? SIXEL_SCAN_SERPENTINE : SIXEL_SCAN_RASTER;
    }
    status = sixel_dither_prepare_dither_policy(dither, scan,
        SIXEL_PIXELFORMAT_RGB888);
    if (SIXEL_FAILED(status)) return status;
    if (dither->diffuse_on_gpu) {
        if (prepare_lookup) return SIXEL_FEATURE_ERROR;
        return SIXEL_OK;
    }
    /* Preparation must leave either a GPU preparer or a CPU policy.
     * Reject an incomplete component graph before accessing its vtable. */
    if (dither->dither_policy == NULL) return SIXEL_LOGIC_ERROR;
    status = dither->dither_policy->vtbl->get_configuration(
        dither->dither_policy, &configuration);
    if (SIXEL_FAILED(status)) return status;
    if (configuration.options.bluenoise_gradient_factor != 0) {
        return SIXEL_FALSE;
    }
    /* The GPU candidate uses only the requested policy kind. Defer CPU
     * graph construction until PaletteApply rejects that physical plan. */
    if (!prepare_lookup) return SIXEL_OK;
    return sixel_dither_prepare_lookup_policy(&dither->lookup_policy,
        bytes.entries, NULL, bytes.depth, 0,
        sixel_dither_lookup_ncolors(dither),
        dither->optimized, dither->lut_policy, shared, dither,
        SIXEL_PIXELFORMAT_RGB888, parallel, dither->lookup_policy, NULL,
        dither->allocator);
}

#include "dither-lookup-preparer.inc.h"

/* A lookup palette has the same slot numbers as the wire palette. Keep
 * its encoded ICC components private so serialization and map export can
 * continue to use the original, colorimetrically tagged representatives. */
static SIXELSTATUS
sixel_dither_icc_palette(sixel_palette_t **out, sixel_dither_t *dither)
{
    sixel_palette_float32_entries_view_t view;
    sixel_palette_entries_request_t byte_request;
    sixel_palette_float32_entries_request_t float_request;
    unsigned char bytes[SIXEL_PALETTE_MAX * 3];
    float coords[SIXEL_PALETTE_MAX * 3];
    size_t channels;
    size_t i;
    SIXELSTATUS status;

    status = dither->palette->vtbl->get_entries_float32(dither->palette,
                                                        &view);
    if (SIXEL_FAILED(status)) return status;
    channels = (size_t)view.entry_count * 3u;
    if (view.entries == NULL || view.entry_count > SIXEL_PALETTE_MAX ||
            view.depth != (int)(3u * sizeof(float)) ||
            view.entries_size < channels * sizeof(float)) {
        return SIXEL_BAD_INPUT;
    }
    memcpy(coords, view.entries, channels * sizeof(float));
    status = sixel_palette_convert_icc_rgbf32(coords, view.entry_count,
        dither->icc_workspace->linear, dither->icc_workspace->profile);
    if (SIXEL_FAILED(status)) return status;
    for (i = 0; i < channels; ++i) {
        bytes[i] = sixel_pixelformat_float_channel_to_byte(
            SIXEL_PIXELFORMAT_RGBFLOAT32, (int)(i % 3u), coords[i]);
    }
    status = sixel_palette_create_from_factory(out, dither->allocator);
    if (SIXEL_FAILED(status)) return status;
    byte_request.entries = bytes;
    byte_request.colors = view.entry_count;
    byte_request.depth = 3;
    status = (*out)->vtbl->init_entries(*out, &byte_request);
    if (SIXEL_FAILED(status)) return status;
    float_request.entries = coords;
    float_request.colors = view.entry_count;
    float_request.depth = view.depth;
    return (*out)->vtbl->init_entries_float32(*out, &float_request);
}

void
sixel_dither_set_target_color(sixel_dither_t *dither,
                              struct sixel_target_color *target)
{
    if (dither == NULL) {
        sixel_target_color_free(target);
        return;
    }
    if (dither->target_color != target) {
        sixel_target_color_free(dither->target_color);
    }
    dither->target_color = target;
}

/* Only error diffusion has feedback; positional and hard lookup do not
 * consume a target, so the source remains their only input. */
static int
sixel_dither_method_diffuses_error(int method_for_diffuse)
{
    switch (method_for_diffuse) {
    case SIXEL_DIFFUSE_ATKINSON:
    case SIXEL_DIFFUSE_FS:
    case SIXEL_DIFFUSE_JAJUNI:
    case SIXEL_DIFFUSE_STUCKI:
    case SIXEL_DIFFUSE_BURKES:
    case SIXEL_DIFFUSE_LSO2:
    case SIXEL_DIFFUSE_SIERRA1:
    case SIXEL_DIFFUSE_SIERRA2:
    case SIXEL_DIFFUSE_SIERRA3:
        return 1;
    default:
        return 0;
    }
}

/* Finish the Metal NONE result against the same retained wire colors as
 * the CPU float path. Publish rows only after the omission mask is ready. */
static void
sixel_dither_resolve_rgbf32_none(sixel_dither_t *dither,
    sixel_gpu_palette_request_t const *request)
{
    float const *pixels;
    float retained[3];
    size_t pos;
    int x, y, index;

    pixels = (float const *)(void const *)request->pixels;
    for (y = 0, pos = 0; y < request->height; ++y) {
        for (x = 0; x < request->width; ++x, ++pos) {
            index = request->dest[pos];
            if (sixel_dither_6delta_keep_float(dither, pos, x, y,
                    request->pixelformat, pixels + pos * 3,
                    request->palette_float + index * 3, index, 1, retained)) {
                request->dest[pos] =
                    (sixel_index_t)dither->pipeline_accumulation_keycolor;
            }
        }
    }
}

/* apply palette */
SIXEL_INTERNAL_API sixel_index_t *
sixel_dither_apply_palette(
    sixel_dither_t  /* in */ *dither,
    unsigned char   /* in */ *pixels,
    int             /* in */ width,
    int             /* in */ height)
{
    SIXELSTATUS status = SIXEL_FALSE;
    size_t bufsize;
    size_t normalized_size;
    size_t total_pixels;
    sixel_index_t *dest = NULL;
    int ncolors;
    int method_for_scan;
    unsigned char *normalized_pixels = NULL;
    unsigned char *input_pixels;
    float *float_pipeline_pixels = NULL;
    int owns_float_pipeline = 0;
    sixel_palette_t *icc_palette = NULL;
    int reuse_icc_fhedt = 0;
    size_t float_size;
    int pipeline_pixelformat;
    int source_pixelformat;
    int prefer_float_pipeline;
    int float_backend_available;
    int source_has_float;
    int palette_has_float;
    int float_channels;
    sixel_palette_t *palette;
    int dest_owned = 0;
    int palette_entry_limit;
    unsigned char *transparent_mask = NULL;
    unsigned char const *preset_transparent_mask;
    size_t preset_transparent_mask_size;
    int preset_transparent_keycolor;
    int transparent_mask_owned = 0;
    int apply_transparent_mask = 0;
    int keycolor_for_mask = (-1);
    size_t source_depth;
    size_t index;
    int parallel_active = 0;
    sixel_dither_resolve_indexes_request_t resolve_request;
#if SIXEL_ENABLE_THREADS
    int parallel_band_height = 0;
    int parallel_overlap = 0;
    int parallel_threads = 1;
#endif  /* SIXEL_ENABLE_THREADS */
    sixel_timeline_logger_t *logger = NULL;
    int logger_owned = 0;
    int supports_parallel_bands;
    sixel_dither_policy_interface_t *dither_policy;
    size_t palette_entry_capacity;
    sixel_palette_entries_request_t palette_entries_request;
    sixel_palette_entries_view_t entries_view;
    sixel_palette_float32_entries_view_t float32_view;
    sixel_gpu_palette_request_t gpu_request;
    sixel_lookup_policy_configuration_t gpu_configuration;
    sixel_dither_policy_prepare_request_t fp32_configuration;
    unsigned char gpu_comparison_palette[SIXEL_PALETTE_MAX * 3];
    size_t gpu_palette_byte;
    SIXELSTATUS gpu_status;
    int gpu_applied;
    int resolve_rgbf32_none;
    int gpu_float;
    int row_index;
#if SIXEL_ENABLE_THREADS
    int shared_lut;
#endif  /* SIXEL_ENABLE_THREADS */
    int target_needed = 0;
    sixel_target_color_axes_t target_axes;
    int target_nonzero = 0;
    float *target_offset = NULL;
    float *target_pixels = NULL;
    size_t target_index;

    /* ensure dither object is not null */
    if (dither == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither_apply_palette: dither is null.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }

    sixel_dither_ref(dither);
    status = sixel_dither_prepare_standalone_palette(dither);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    sixel_dither_clear_pipeline_accumulation_result_mask(dither);
    sixel_dither_clear_pipeline_accumulation_result_rgb(dither);
    dither->apply_count += 1uL;

    palette = dither->palette;
    if (palette == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither_apply_palette: palette is null.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    if (palette->vtbl == NULL || palette->vtbl->get_entries == NULL ||
        palette->vtbl->get_entries_float32 == NULL ||
        palette->vtbl->init_entries == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither_apply_palette: palette interface is incomplete.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    memset(&entries_view, 0, sizeof(entries_view));
    memset(&float32_view, 0, sizeof(float32_view));
    memset(&palette_entries_request, 0, sizeof(palette_entries_request));
    memset(&gpu_request, 0, sizeof(gpu_request));
    status = palette->vtbl->get_entries(palette, &entries_view);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    source_pixelformat = dither->pixelformat;
    palette_entry_limit = (int)entries_view.entry_count;
    palette_entry_capacity = 0u;
    if (entries_view.depth > 0) {
        palette_entry_capacity =
            entries_view.entries_size / (size_t)entries_view.depth;
    }
    source_depth = 0u;
    index = 0u;
    dither_policy = NULL;
    supports_parallel_bands = 0;
    float_backend_available = 0;
    source_has_float = 0;
    palette_has_float = 0;
    float_channels = 0;
    preset_transparent_mask = NULL;
    preset_transparent_mask_size = 0u;
    preset_transparent_keycolor = (-1);
    parallel_active = dither->pipeline_parallel_active;
    gpu_status = SIXEL_FALSE;
    gpu_applied = 0;
    row_index = 0;
#if defined(__PCC__) || defined(__TINYC__)
    /*
     * pcc and TinyCC builds do not provide the thread-safety guarantees that
     * the parallel palette-application path expects, so keep this path
     * serial.
     */
    parallel_active = 0;
#endif
#if SIXEL_ENABLE_THREADS
    parallel_band_height = dither->pipeline_band_height;
    parallel_overlap = dither->pipeline_band_overlap;
    parallel_threads = dither->pipeline_dither_threads;
#endif  /* SIXEL_ENABLE_THREADS */
    logger = dither->pipeline_logger;
    if (logger == NULL) {
        /* Serial palette application can precede encoder pipeline setup.
         * Open its timeline here so one/two-thread runs are measurable too. */
        sixel_timeline_logger_prepare_env(dither->allocator, &logger);
        if (logger != NULL) {
            logger_owned = 1;
            dither->pipeline_logger = logger;
        }
    }
    if (logger != NULL) {
        sixel_dither_logger_set_frame_context(logger, dither);
        /* This common envelope includes preparation and all worker lanes.
         * Worker spans alone omit the single dither lane in a pipeline. */
        sixel_timeline_logger_logf(logger, "controller", "dither",
            "apply_start", -1);
    }

    /*
     * Resolve shared-instance flags on the caller thread before workers start
     * so policy constructors can reuse parsed environment values when CLI
     * overrides are not active.
     */
    if (dither->lut_policy_shared_instance_override == 0) {
        (void)sixel_lookup_policy_certlut_shared_instance_enabled();
        (void)sixel_lookup_policy_5bit_shared_instance_enabled();
        (void)sixel_lookup_policy_6bit_shared_instance_enabled();
    }

    bufsize = (size_t)(width * height) * sizeof(sixel_index_t);
    total_pixels = (size_t)width * (size_t)height;
    preset_transparent_mask = dither->pipeline_transparent_mask;
    preset_transparent_mask_size = dither->pipeline_transparent_mask_size;
    preset_transparent_keycolor = dither->pipeline_transparent_keycolor;
    sixel_dither_clear_pipeline_transparent_mask_hint(dither);

    /*
     * Prefer caller-provided transparency masks when available.
     * This path avoids alpha extraction and keeps precision for
     * non-8bit sources.
     */
    if (preset_transparent_mask != NULL
            && preset_transparent_mask_size >= total_pixels
            && preset_transparent_keycolor >= 0
            && preset_transparent_keycolor < SIXEL_PALETTE_MAX) {
        transparent_mask = (unsigned char *)preset_transparent_mask;
        keycolor_for_mask = preset_transparent_keycolor;
        apply_transparent_mask = 1;
        transparent_mask_owned = 0;
    } else if (dither->keycolor >= 0
            && sixel_dither_pixelformat_has_alpha(source_pixelformat)
            && total_pixels > 0u) {
        source_depth = (size_t)sixel_helper_compute_depth(source_pixelformat);
        if (source_depth == 0u) {
            sixel_helper_set_additional_message(
                "sixel_dither_apply_palette: invalid source depth.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        transparent_mask = (unsigned char *)sixel_allocator_malloc(
            dither->allocator,
            total_pixels);
        if (transparent_mask == NULL) {
            sixel_helper_set_additional_message(
                "sixel_dither_apply_palette: transparency mask allocation failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        memset(transparent_mask, 0, total_pixels);
        transparent_mask_owned = 1;
        keycolor_for_mask = dither->keycolor;
        for (index = 0u; index < total_pixels; ++index) {
            if (sixel_dither_extract_alpha_u8(
                    pixels + index * source_depth,
                    source_pixelformat) == 0u) {
                transparent_mask[index] = 1u;
                apply_transparent_mask = 1;
            }
        }
    }
    if (apply_transparent_mask && transparent_mask != NULL &&
        keycolor_for_mask >= 0 && keycolor_for_mask < SIXEL_PALETTE_MAX) {
        sixel_dither_set_pipeline_transparent_mask_hint(
            dither,
            transparent_mask,
            total_pixels,
            keycolor_for_mask);
    }

    pipeline_pixelformat = dither->pixelformat;
    /*
     * Reuse the externally allocated index buffer when the pipeline has
     * already provisioned storage for the producer/worker hand-off.
     */
    if (dither->pipeline_index_buffer != NULL &&
            dither->pipeline_index_size >= bufsize) {
        dest = dither->pipeline_index_buffer;
        dest_owned = 0;
    } else {
        dest = (sixel_index_t *)sixel_allocator_malloc(dither->allocator,
                                                       bufsize);
        if (dest == NULL) {
            sixel_helper_set_additional_message(
                "sixel_dither_new: sixel_allocator_malloc() failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        dest_owned = 1;
    }
    dither->pipeline_index_owned = dest_owned;

    /*
     * Disable palette caching when the caller selected the NONE policy so
     * every pixel lookup performs a direct palette scan.  Other quality
     * modes continue to honor the requested LUT policy, including "full".
     */
    if (dither->lut_policy == SIXEL_LUT_POLICY_NONE) {
        dither->optimized = 0;
    }

    pipeline_pixelformat = dither->pixelformat;
    source_has_float = SIXEL_WORKFORMAT_IS_FLOAT32(pipeline_pixelformat);
    float_backend_available =
        sixel_dither_method_supports_float_pipeline(dither);
    /* Byte sources are bounded gamma sRGB. With the same -U definition
     * they are their own aim, so the byte path is kept. A cluster-only
     * policy leaves diffusion on the source. */
    sixel_target_color_get_axes(dither->target_color, &target_axes);
    target_needed = dither->target_color != NULL &&
        target_axes.aim == SIXEL_TARGET_COLOR_AIM_GAMUT &&
        sixel_dither_method_diffuses_error(dither->method_for_diffuse) &&
        (source_has_float || dither->icc_workspace != NULL ||
         !sixel_target_color_is_identity(dither->target_color,
                                         SIXEL_COLORSPACE_SRGB));
    dither->pipeline_last_target_offset = 0;
    if (target_needed &&
            (dither->apply_8bit != 0 || float_backend_available == 0)) {
        sixel_helper_set_additional_message(
            "-U diffusion=aim requires float32 error diffusion; "
            "precision-policy=8bit fixes byte feedback.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    if (target_needed && dither->gpu_policy == SIXEL_GPU_POLICY_FORCE) {
        sixel_helper_set_additional_message(
            "-U diffusion=aim requires CPU error diffusion; "
            "gpu-policy=force cannot apply aim offsets.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    /* Palette lookup uses three color coordinates, including after packed
     * source normalization. An alpha/padding byte is not a fourth palette
     * coordinate and must not hide an authoritative RGB float palette. */
    palette_has_float = sixel_dither_palette_has_float_entries(palette, 3);
    prefer_float_pipeline = 0;
    /*
     * The clamp policy bounds feedback in float coordinates that may leave
     * the byte cube; it never selects float arithmetic by itself.  Byte
     * diffusion keeps its per-tap saturation and has no clamp policy.
     */
    if (float_backend_available != 0
            && dither->apply_8bit == 0
            && (dither->prefer_float32 != 0
                || source_has_float != 0
                || palette_has_float != 0
                || target_needed != 0)) {
        prefer_float_pipeline = 1;
    }
    if (dither->apply_8bit != 0 && dither->use_rgb101_palette != 0) {
        sixel_helper_set_additional_message(
            "precision-policy=8bit cannot apply an RGB101 float palette.");
        status = SIXEL_LOGIC_ERROR;
        goto end;
    }
    if (dither->apply_8bit != 0 && palette_has_float != 0) {
        /* Construction normally freezes this precision already; a direct
         * library caller can still install a float palette afterwards. */
        status = sixel_dither_freeze_application_precision(dither);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        palette_has_float = 0;
    }
    if (dither->use_rgb101_palette != 0 &&
            (!prefer_float_pipeline ||
             (!source_has_float &&
              pipeline_pixelformat != SIXEL_PIXELFORMAT_RGB888) ||
             !palette_has_float)) {
        sixel_helper_set_additional_message(
            "RGB101 output requires authoritative float lookup and palette.");
        status = SIXEL_LOGIC_ERROR;
        goto end;
    }
    if (pipeline_pixelformat == SIXEL_PIXELFORMAT_RGB888) {
        input_pixels = pixels;
    } else if (SIXEL_WORKFORMAT_IS_FLOAT32(pipeline_pixelformat)
               && prefer_float_pipeline) {
        input_pixels = pixels;
    } else {
        normalized_size = (size_t)width * (size_t)height * 3u;
        normalized_pixels
            = (unsigned char *)sixel_allocator_malloc(dither->allocator,
                                                      normalized_size);
        if (normalized_pixels == NULL) {
            sixel_helper_set_additional_message(
                "sixel_dither_new: sixel_allocator_malloc() failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        if (dither->transparent_bgcolor_valid != 0
                && sixel_dither_pixelformat_has_alpha(source_pixelformat)
                && dither->keycolor >= 0) {
            status = sixel_dither_composite_alpha_to_rgb(
                normalized_pixels,
                pixels,
                total_pixels,
                source_pixelformat,
                dither->transparent_bgcolor);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            dither->pixelformat = SIXEL_PIXELFORMAT_RGB888;
        } else {
            status = sixel_helper_normalize_pixelformat(
                normalized_pixels,
                &dither->pixelformat,
                pixels,
                dither->pixelformat,
                width,
                height);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
        }
        input_pixels = normalized_pixels;
        pipeline_pixelformat = SIXEL_PIXELFORMAT_RGB888;
    }
    if (prefer_float_pipeline
        && pipeline_pixelformat == SIXEL_PIXELFORMAT_RGB888
        && total_pixels > 0u) {
        status = sixel_dither_promote_rgb888_to_float32(
            &float_pipeline_pixels,
            input_pixels,
            total_pixels,
            dither->allocator);
        if (SIXEL_FAILED(status)) {
            /* Float palette coordinates and explicit float requests are
             * precision contracts too, even with hard/no diffusion. Memory
             * pressure must not change lookup or feedback arithmetic. */
            goto end;
        }
        input_pixels = (unsigned char *)float_pipeline_pixels;
        pipeline_pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
        owns_float_pipeline = 1;
    } else if (prefer_float_pipeline
               && !SIXEL_WORKFORMAT_IS_FLOAT32(pipeline_pixelformat)) {
        prefer_float_pipeline = 0;
    }

    /*
     * Keep source and palette precision aligned.  Once float32 dither is
     * selected, ensure palette entries are available in float32 too.
     */
    if (prefer_float_pipeline
            && SIXEL_WORKFORMAT_IS_FLOAT32(pipeline_pixelformat)) {
        float_channels = sixel_helper_compute_depth(pipeline_pixelformat);
        if (float_channels <= 0) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        float_channels /= (int)sizeof(float);
        if (float_channels <= 0 || float_channels > SIXEL_MAX_CHANNELS) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        if (!sixel_dither_palette_has_float_entries(palette,
                                                    float_channels)) {
            status = sixel_dither_promote_palette_rgb888_to_float32(
                palette,
                pipeline_pixelformat,
                dither->allocator);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
        }
    }

    if (!dither->use_rgb101_palette) {
        /* A mutable compatibility getter may have changed the byte view.
         * Reconcile before lookup, not only while serializing its result. */
        status = sixel_palette_reconcile_bytes(palette, pipeline_pixelformat);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }

    if (dither->icc_workspace != NULL) {
        /* The frame is staged as linear sRGB. Workers may share it with
         * the next palette job, so convert only application-owned storage. */
        if (!prefer_float_pipeline || float_channels != 3 ||
                total_pixels > SIZE_MAX / (3u * sizeof(float))) {
            sixel_helper_set_additional_message(
                "-W icc requires float32 palette application.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        if (dither->pipeline_readonly_pixels) {
            /* Band workers convert source triplets as they load them. */
            if (target_needed ||
                    sixel_pixelformat_get_colorspace(pipeline_pixelformat) !=
                        SIXEL_COLORSPACE_SRGB_LINEAR) {
                status = SIXEL_LOGIC_ERROR;
                goto end;
            }
        } else {
            if (!owns_float_pipeline) {
                float_size = total_pixels * 3u * sizeof(float);
                float_pipeline_pixels = sixel_allocator_malloc(
                    dither->allocator, float_size);
                if (float_pipeline_pixels == NULL) {
                    status = SIXEL_BAD_ALLOCATION;
                    goto end;
                }
                memcpy(float_pipeline_pixels, input_pixels, float_size);
                owns_float_pipeline = 1;
            }
            if (sixel_pixelformat_get_colorspace(pipeline_pixelformat) !=
                    SIXEL_COLORSPACE_SRGB_LINEAR) {
                status = sixel_color_convert_frame_rgbf32(
                    float_pipeline_pixels, total_pixels,
                    sixel_pixelformat_get_colorspace(pipeline_pixelformat),
                    SIXEL_COLORSPACE_SRGB_LINEAR);
                if (SIXEL_FAILED(status)) goto end;
            }
            if (target_needed) {
                /* The -U round trip is defined outside the working ICC. Map a
                 * linear copy, then express both views through the same ICC
                 * so the offset does not include the profile's own A2B/B2A
                 * asymmetry. */
                target_pixels = sixel_allocator_malloc(dither->allocator,
                    total_pixels * 3u * sizeof(float));
                if (target_pixels == NULL) {
                    status = SIXEL_BAD_ALLOCATION;
                    goto end;
                }
                memcpy(target_pixels, float_pipeline_pixels,
                       total_pixels * 3u * sizeof(float));
                status = sixel_target_color_map_rgbf32(dither->target_color,
                    target_pixels, total_pixels, SIXEL_COLORSPACE_SRGB_LINEAR,
                    dither->pipeline_transparent_mask,
                    dither->pipeline_transparent_mask_size);
                if (SIXEL_FAILED(status)) goto end;
                status = sixel_palette_convert_icc_rgbf32(target_pixels,
                    total_pixels, dither->icc_workspace->linear,
                    dither->icc_workspace->profile);
                if (SIXEL_FAILED(status)) goto end;
            }
            status = sixel_palette_convert_icc_rgbf32(float_pipeline_pixels,
                total_pixels, dither->icc_workspace->linear,
                dither->icc_workspace->profile);
            if (SIXEL_FAILED(status)) goto end;
            input_pixels = (unsigned char *)float_pipeline_pixels;
        }
        status = sixel_dither_icc_palette(&icc_palette, dither);
        if (SIXEL_FAILED(status)) goto end;
        /* Float FHEDT owns its palette coordinates and checks the grid
         * signature on reuse. Other lookup policies may borrow the ICC
         * application palette, whose lifetime ends with this frame. */
        reuse_icc_fhedt = dither->icc_workspace->reuse_fhedt &&
            dither->lut_policy == SIXEL_LUT_POLICY_FHEDT;
        if (!reuse_icc_fhedt && dither->lookup_policy != NULL) {
            dither->lookup_policy->vtbl->unref(dither->lookup_policy);
            dither->lookup_policy = NULL;
        }
        palette = icc_palette;
        /* Use the unit-scale RGB float layout for the three ICC axes.
         * Delta crosses the actual profile before any wire comparison. */
        pipeline_pixelformat = sixel_pixelformat_for_colorspace(
            SIXEL_COLORSPACE_SRGB_LINEAR, 1);
    }

    if (target_needed) {
        if (!prefer_float_pipeline ||
                !SIXEL_WORKFORMAT_IS_FLOAT32(pipeline_pixelformat) ||
                sixel_helper_compute_depth(pipeline_pixelformat) !=
                    (int)(3u * sizeof(float)) ||
                total_pixels > SIZE_MAX / (3u * sizeof(float))) {
            sixel_helper_set_additional_message(
                "-U diffusion=aim requires RGB float32 diffusion.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        target_offset = sixel_allocator_malloc(dither->allocator,
            total_pixels * 3u * sizeof(float));
        if (target_offset == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        if (target_pixels != NULL) {
            for (target_index = 0u; target_index < total_pixels * 3u;
                    ++target_index) {
                target_offset[target_index] = target_pixels[target_index]
                    - ((float const *)(void const *)input_pixels)
                        [target_index];
                if (fabs(target_offset[target_index]) <
                        SIXEL_TARGET_COLOR_OFFSET_EPSILON) {
                    target_offset[target_index] = 0.0f;
                } else {
                    target_nonzero = 1;
                }
            }
        } else {
            status = sixel_target_color_offset_rgbf32(dither->target_color,
                (float const *)(void const *)input_pixels, total_pixels,
                sixel_pixelformat_get_colorspace(pipeline_pixelformat),
                dither->pipeline_transparent_mask,
                dither->pipeline_transparent_mask_size,
                target_offset, &target_nonzero);
            if (SIXEL_FAILED(status)) goto end;
        }
        if (target_nonzero) {
            /* Borrowed by every band through the execution view. */
            dither->pipeline_target_offset = target_offset;
            dither->pipeline_target_offset_size = total_pixels * 3u;
            dither->pipeline_last_target_offset = 1;
        }
    }

    method_for_scan = dither->method_for_scan;
    if (method_for_scan == SIXEL_SCAN_AUTO) {
        /*
         * Keep scan defaults deterministic by diffusion family:
         * - LSO2 prefers serpentine for its variable-coefficient kernel.
         * - All other diffusion families default to raster.
         */
        if (dither->method_for_diffuse == SIXEL_DIFFUSE_LSO2) {
            method_for_scan = SIXEL_SCAN_SERPENTINE;
        } else {
            method_for_scan = SIXEL_SCAN_RASTER;
        }
    }

    status = sixel_dither_prepare_dither_policy(dither,
                                                method_for_scan,
                                                pipeline_pixelformat);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    dither_policy = dither->dither_policy;
    if (dither_policy == NULL || dither_policy->vtbl == NULL) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    ncolors = dither->ncolors;
    supports_parallel_bands =
        dither_policy->vtbl->supports_parallel_bands(dither_policy);
    if (parallel_active && supports_parallel_bands == 0) {
        /*
         * The selected dither class cannot process overlapped bands in
         * parallel.
         */
        parallel_active = 0;
    }
    if (!parallel_active && logger != NULL) {
        sixel_timeline_logger_logf(logger,
                          "worker",
                          "dither",
                          "start",
                          0,
                          0,
                          0,
                          height,
                          0,
                          height,
                          "serial dither begin height=%d",
                          height);
    }

    status = palette->vtbl->get_entries(palette, &entries_view);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = palette->vtbl->get_entries_float32(palette, &float32_view);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    palette_entry_capacity = 0u;
    if (entries_view.depth > 0) {
        palette_entry_capacity =
            entries_view.entries_size / (size_t)entries_view.depth;
    }
    if (pipeline_pixelformat == SIXEL_PIXELFORMAT_RGB888 ||
            pipeline_pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 ||
            (dither->use_rgb101_palette &&
             SIXEL_WORKFORMAT_IS_FLOAT32(pipeline_pixelformat))) {
        if (sixel_dither_has_compatible_accumulation_hint(dither,
                                                          width,
                                                          height,
                                                          total_pixels) &&
            keycolor_for_mask < 0) {
            keycolor_for_mask = dither->pipeline_accumulation_keycolor;
        }
        status = sixel_dither_prepare_delta_mask(
            dither,
            transparent_mask,
            apply_transparent_mask != 0 ? total_pixels : 0u,
            total_pixels);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    gpu_float = pipeline_pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32;
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
    /* The internal format carries the named working geometry. ICC
     * workspaces also use float triples but need their own metric. */
    gpu_float = SIXEL_WORKFORMAT_IS_FLOAT32(pipeline_pixelformat) &&
        !dither->icc_workspace;
    if (dither->icc_workspace && dither->gpu_policy == SIXEL_GPU_POLICY_FORCE) {
        sixel_helper_set_additional_message(
            "Vulkan FP32 mapping does not support ICC workspaces.");
        status = SIXEL_FEATURE_ERROR;
        goto end;
    }
#endif
    /* FP32 offload uses the same publication path as RGB888. Force must
     * reach capability validation even when its candidate is unsupported. */
    if ((pipeline_pixelformat == SIXEL_PIXELFORMAT_RGB888 ||
            (gpu_float &&
             dither->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD &&
             sixel_gpu_palette_supports_rgbf32(dither->lut_policy,
                 dither->method_for_diffuse)) ||
            dither->gpu_policy == SIXEL_GPU_POLICY_FORCE) &&
            dither->gpu_policy != SIXEL_GPU_POLICY_OFF) {
        memset(&gpu_request, 0, sizeof(gpu_request));
        gpu_request.policy = dither->gpu_policy;
        gpu_request.auto_threshold = dither->gpu_palette_threshold;
        gpu_request.dest = dest;
        gpu_request.dest_scratch = dest_owned;
        gpu_request.pixels = input_pixels;
        gpu_request.metal_input = sixel_frame_metal_pixels(
            dither->pipeline_metal_frame, input_pixels);
        gpu_request.pixel_count = total_pixels;
        gpu_request.width = width;
        gpu_request.height = height;
        gpu_request.pixelformat = pipeline_pixelformat;
        gpu_request.palette = entries_view.entries;
        gpu_request.palette_size = entries_view.entries_size;
        gpu_request.palette_depth = entries_view.depth;
        gpu_request.palette_float = float32_view.entries;
        gpu_request.palette_float_size = float32_view.entries_size;
        gpu_request.palette_float_depth = float32_view.depth;
        gpu_request.allocator = dither->allocator;
        /* The reserved omission key is not a paintable color. Selecting it
         * as a nearest color would omit output without marking a keep, so
         * retained RGB would advance to a color never painted. Use the same
         * candidate count as CPU lookup, including for GPU Eytzinger. */
        gpu_request.ncolors = sixel_dither_lookup_ncolors(dither);
        /* Forward the output owner's comparison view to Metal as well as
         * CPU lookup. Project once per palette, never the source samples
         * or the palette used to choose indices and apply blue noise. */
        if (dither->pipeline_6delta_hls_bytes != NULL) {
            gpu_request.sixdelta_comparison_palette =
                dither->pipeline_6delta_hls_bytes;
            gpu_request.sixdelta_comparison_palette_size =
                (size_t)dither->pipeline_6delta_hls_count * 3u;
        } else if (dither->pipeline_6delta_rgb101 &&
                entries_view.entries != NULL && entries_view.depth == 3 &&
                gpu_request.ncolors > 0 &&
                gpu_request.ncolors <= SIXEL_PALETTE_MAX &&
                entries_view.entries_size >=
                    (size_t)gpu_request.ncolors * 3u) {
            for (gpu_palette_byte = 0;
                    gpu_palette_byte < (size_t)gpu_request.ncolors * 3u;
                    ++gpu_palette_byte) {
                gpu_comparison_palette[gpu_palette_byte] = (unsigned char)(
                    (((entries_view.entries[gpu_palette_byte] * 100u + 127u)
                        / 255u) * 255u + 50u) / 100u);
            }
            gpu_request.sixdelta_comparison_palette = gpu_comparison_palette;
            gpu_request.sixdelta_comparison_palette_size =
                (size_t)gpu_request.ncolors * 3u;
        }
        gpu_request.lut_policy = dither->lut_policy;
        status = sixel_dither_get_lookup_configuration(dither,
            pipeline_pixelformat, &gpu_configuration);
        if (SIXEL_FAILED(status)) goto end;
        sixel_gpu_palette_set_lookup_configuration(&gpu_request,
            &gpu_configuration);
        gpu_request.test_hooks = dither->gpu_test_hooks;
        gpu_request.method_for_diffuse = dither->method_for_diffuse;
        gpu_request.method_for_scan = method_for_scan;
#if SIXEL_ENABLE_THREADS
        /* FP32 FS offload solves the entire frame before publishing rows.
         * Keep the CPU band settings for a declined attempt. */
        gpu_request.has_parallel_bands =
            parallel_active && parallel_threads > 1 &&
            parallel_band_height > 0 &&
            !(pipeline_pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 &&
              dither->method_for_diffuse == SIXEL_DIFFUSE_FS &&
              dither->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD);
#else
        gpu_request.has_parallel_bands = 0;
#endif  /* SIXEL_ENABLE_THREADS */
        gpu_request.transparent_mask =
            apply_transparent_mask != 0 ? transparent_mask : NULL;
        gpu_request.transparent_mask_size =
            apply_transparent_mask != 0 ? total_pixels : 0u;
        gpu_request.transparent_keycolor = keycolor_for_mask;
        resolve_rgbf32_none = dither->pipeline_6delta_enabled &&
            pipeline_pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 &&
            dither->use_rgb101_palette && !dither->pipeline_6delta_hls &&
            dither->icc_workspace == NULL && dither->target_color == NULL &&
            sixel_palette_output_is_gamma(palette) &&
            dither->lut_policy == SIXEL_LUT_POLICY_NONE &&
            dither->method_for_diffuse == SIXEL_DIFFUSE_NONE;
        gpu_request.sixdelta_enabled =
            dither->pipeline_6delta_enabled && !resolve_rgbf32_none;
        /* The GPU request validates canvas bounds and packs only the damage
         * rectangle. Preserve the canvas origin rather than treating its
         * first pixel as this frame's first pixel. */
        gpu_request.has_6delta_accumulation =
            gpu_request.sixdelta_enabled &&
            (dither->method_for_diffuse == SIXEL_DIFFUSE_NONE ||
             dither->method_for_diffuse == SIXEL_DIFFUSE_A_DITHER ||
             dither->method_for_diffuse == SIXEL_DIFFUSE_X_DITHER ||
             dither->method_for_diffuse ==
                SIXEL_DIFFUSE_BLUENOISE_DITHER) &&
            dither->pipeline_accumulation_pixels != NULL;
        if (gpu_request.has_6delta_accumulation != 0) {
            gpu_request.accumulation_width =
                dither->pipeline_accumulation_width;
            gpu_request.accumulation_height =
                dither->pipeline_accumulation_height;
            gpu_request.accumulation_origin_x =
                dither->pipeline_accumulation_origin_x;
            gpu_request.accumulation_origin_y =
                dither->pipeline_accumulation_origin_y;
            gpu_request.accumulation_pixels =
                dither->pipeline_accumulation_pixels;
            gpu_request.accumulation_pixels_size =
                dither->pipeline_accumulation_pixels_size;
            gpu_request.accumulation_valid_mask =
                dither->pipeline_accumulation_valid_mask;
            gpu_request.accumulation_valid_mask_size =
                dither->pipeline_accumulation_valid_mask_size;
            gpu_request.accumulation_keycolor =
                dither->pipeline_accumulation_keycolor;
            gpu_request.sixdelta_threshold =
                dither->pipeline_6delta_threshold;
            gpu_request.sixdelta_metric = dither->pipeline_6delta_metric;
            gpu_request.sixdelta_compare = dither->pipeline_6delta_compare;
            gpu_request.residual_mask = &dither->pipeline_residual_mask;
            gpu_request.accumulation_result_mask =
                dither->pipeline_accumulation_result_mask;
            gpu_request.accumulation_result_mask_size =
                dither->pipeline_accumulation_result_mask_size;
        }
        if (dither->method_for_diffuse == SIXEL_DIFFUSE_A_DITHER) {
            gpu_request.positional_strength_override =
                dither->a_dither_strength_override;
            gpu_request.positional_strength = dither->a_dither_strength;
        } else if (dither->method_for_diffuse == SIXEL_DIFFUSE_X_DITHER) {
            gpu_request.positional_strength_override =
                dither->x_dither_strength_override;
            gpu_request.positional_strength = dither->x_dither_strength;
        }
        gpu_request.bluenoise_strength_override =
            dither->bluenoise_strength_override;
        gpu_request.bluenoise_strength = dither->bluenoise_strength;
        gpu_request.bluenoise_phase_override =
            dither->bluenoise_phase_override;
        gpu_request.bluenoise_phase_x = dither->bluenoise_phase_x;
        gpu_request.bluenoise_phase_y = dither->bluenoise_phase_y;
        gpu_request.bluenoise_seed_override =
            dither->bluenoise_seed_override;
        gpu_request.bluenoise_seed = dither->bluenoise_seed;
        gpu_request.bluenoise_channel_override =
            dither->bluenoise_channel_override;
        gpu_request.bluenoise_channel_rgb = dither->bluenoise_channel_rgb;
        gpu_request.bluenoise_size_override =
            dither->bluenoise_size_override;
        gpu_request.bluenoise_size = dither->bluenoise_size;
        gpu_request.bluenoise_gradient_factor_override =
            dither->bluenoise_gradient_factor_override;
        gpu_request.bluenoise_gradient_factor =
            dither->bluenoise_gradient_factor;
        gpu_request.bluenoise_gradient_map = dither->bluenoise_gradient_map;
        gpu_request.bluenoise_gradient_map_size =
            dither->bluenoise_gradient_map_size;
        gpu_request.bluenoise_gradient_width =
            dither->bluenoise_gradient_width;
        gpu_request.bluenoise_gradient_height =
            dither->bluenoise_gradient_height;
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_BLUENOISE_DITHER) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.bluenoise_fp32_options = &fp32_configuration.options;
        }
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_FS) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.fs_fp32_options = &fp32_configuration.options;
            gpu_request.fs_fp32_target_offset = target_nonzero;
        }
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_ATKINSON) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.atkinson_fp32_options = &fp32_configuration.options;
            gpu_request.atkinson_fp32_target_offset = target_nonzero;
        }
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_JAJUNI) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.jajuni_fp32_options = &fp32_configuration.options;
            gpu_request.jajuni_fp32_target_offset = target_nonzero;
        }
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_STUCKI) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.stucki_fp32_options = &fp32_configuration.options;
            gpu_request.stucki_fp32_target_offset = target_nonzero;
        }
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_BURKES) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.burkes_fp32_options = &fp32_configuration.options;
            gpu_request.burkes_fp32_target_offset = target_nonzero;
        }
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_SIERRA1) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.sierra1_fp32_options = &fp32_configuration.options;
            gpu_request.sierra1_fp32_target_offset = target_nonzero;
        }
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_SIERRA2) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.sierra2_fp32_options = &fp32_configuration.options;
            gpu_request.sierra2_fp32_target_offset = target_nonzero;
        }
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_SIERRA3) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.sierra3_fp32_options = &fp32_configuration.options;
            gpu_request.sierra3_fp32_target_offset = target_nonzero;
        }
        if (gpu_float &&
                dither->method_for_diffuse == SIXEL_DIFFUSE_LSO2) {
            status = sixel_dither_policy_get_configuration(dither_policy,
                &fp32_configuration);
            if (SIXEL_FAILED(status)) goto end;
            gpu_request.lso2_fp32_options = &fp32_configuration.options;
            gpu_request.lso2_fp32_target_offset = target_nonzero;
        }
        gpu_status = sixel_gpu_palette_apply(&gpu_request);
        if (gpu_status == SIXEL_OK) {
            if (resolve_rgbf32_none &&
                    dither->pipeline_accumulation_pixels != NULL) {
                sixel_dither_resolve_rgbf32_none(dither, &gpu_request);
            }
            gpu_applied = 1;
            parallel_active = 0;
            status = SIXEL_OK;
            /* These GPU lookups publish every row together. The frame
             * completion event covers the whole indexed plane when there
             * is no row consumer or transparent key to apply. */
            if (dither->pipeline_row_callback != NULL ||
                    dither->pipeline_transparent_mask != NULL ||
                    pipeline_pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32 ||
                    (dither->lut_policy != SIXEL_LUT_POLICY_5BIT &&
                     dither->lut_policy != SIXEL_LUT_POLICY_6BIT &&
                     dither->lut_policy != SIXEL_LUT_POLICY_GRIDLUT &&
                     dither->lut_policy != SIXEL_LUT_POLICY_CERTLUT &&
                     dither->lut_policy != SIXEL_LUT_POLICY_EYTZINGER &&
                     dither->lut_policy != SIXEL_LUT_POLICY_VPTREE &&
                     dither->lut_policy != SIXEL_LUT_POLICY_RBC &&
                     dither->lut_policy != SIXEL_LUT_POLICY_MAHALANOBIS &&
                     dither->lut_policy != SIXEL_LUT_POLICY_DELAUNAY &&
                     dither->lut_policy != SIXEL_LUT_POLICY_FHEDT)) {
                for (row_index = 0; row_index < height; ++row_index) {
                    sixel_dither_pipeline_row_notify(dither, row_index);
                }
            }
        } else if (gpu_status != SIXEL_FALSE) {
            status = gpu_status;
            if (dest != NULL && dest_owned) {
                sixel_allocator_free(dither->allocator, dest);
            }
            dest = NULL;
            goto end;
        } else {
            status = SIXEL_OK;
        }
    }
#if SIXEL_ENABLE_THREADS
    shared_lut = sixel_dither_lookup_shared_instance_enabled(
        dither,
        dither->lut_policy);
    if (!gpu_applied && parallel_active && parallel_threads > 1
            && parallel_band_height > 0) {
        sixel_parallel_dither_plan_t plan;
        int adjusted_overlap;
        int adjusted_height;

        /* The shared table and its workers must index the same paintable
         * entries. An omission-only slot changes the grid signature. */
        memset(&plan, 0, sizeof(plan));
        plan.reqcolor = sixel_dither_lookup_ncolors(dither);
        status = sixel_dither_prepare_lookup_policy(
            &dither->lookup_policy,
            entries_view.entries,
            float32_view.entries,
            entries_view.depth,
            float32_view.depth,
            plan.reqcolor,
            dither->optimized,
            dither->lut_policy,
            shared_lut,
            dither,
            pipeline_pixelformat,
            parallel_active,
            dither->lookup_policy,
            NULL,
            dither->allocator);
        if (SIXEL_FAILED(status)) {
            goto end;
        }

        adjusted_overlap = parallel_overlap;
        if (adjusted_overlap < 0) {
            adjusted_overlap = 0;
        }
        adjusted_height = parallel_band_height;
        if (adjusted_height < 6) {
            adjusted_height = 6;
        }
        if ((adjusted_height % 6) != 0) {
            adjusted_height = ((adjusted_height + 5) / 6) * 6;
        }
        if (adjusted_overlap > adjusted_height / 2) {
            adjusted_overlap = adjusted_height / 2;
        }

        plan.dest = dest;
        plan.pixels = input_pixels;
        plan.palette = palette;
        plan.allocator = dither->allocator;
        plan.dither = dither;
        plan.width = width;
        plan.height = height;
        plan.band_height = adjusted_height;
        /* Spatial diffusion keeps its warm-up rows on borrowed input. */
        plan.overlap = dither->pipeline_readonly_pixels &&
            dither->method_for_diffuse == SIXEL_DIFFUSE_NONE
            ? 0 : adjusted_overlap;
        plan.method_for_scan = method_for_scan;
        plan.lut_policy = dither->lut_policy;
        plan.lookup_shared_instance_enabled = shared_lut;
        plan.pixelformat = pipeline_pixelformat;
        plan.dither_policy = dither_policy;
        /* Carry the pipeline pinning preference as a strict 0/1 flag. */
        plan.pin_threads = dither->pipeline_pin_threads != 0 ? 1 : 0;
        plan.logger = logger;
        if (shared_lut != 0) {
            plan.lookup_policy = dither->lookup_policy;
        } else {
            plan.lookup_policy = NULL;
        }

        status = sixel_dither_apply_palette_parallel(&plan,
                                                     parallel_threads);
        ncolors = dither->ncolors;
    } else
#endif
    if (!gpu_applied) {
        resolve_request.result = dest;
        resolve_request.data = input_pixels;
        resolve_request.width = width;
        resolve_request.height = height;
        resolve_request.depth = 3;
        resolve_request.palette = palette;
        resolve_request.reqcolor = sixel_dither_lookup_ncolors(dither);
        resolve_request.method_for_scan = method_for_scan;
        resolve_request.foptimize = dither->optimized;
        resolve_request.lut_policy = dither->lut_policy;
        resolve_request.ncolors = &ncolors;
        resolve_request.allocator = dither->allocator;
        resolve_request.dither = dither;
        resolve_request.dither_policy = dither_policy;
        resolve_request.pixelformat = pipeline_pixelformat;
        status = sixel_dither_resolve_indexes(&resolve_request);
    }
    if (SIXEL_FAILED(status)) {
        if (dest != NULL && dest_owned) {
            sixel_allocator_free(dither->allocator, dest);
        }
        dest = NULL;
        goto end;
    }

    /*
     * Parallel encode workers may already classify rows from `dest`.  Avoid
     * a final whole-buffer rewrite in that mode; transparent keycolor mapping
     * is applied during index resolution via pipeline_transparent_mask.
     */
    if (!parallel_active &&
        apply_transparent_mask && transparent_mask != NULL &&
        keycolor_for_mask >= 0 &&
        keycolor_for_mask < SIXEL_PALETTE_MAX) {
        for (index = 0u; index < total_pixels; ++index) {
            if (transparent_mask[index] != 0u) {
                dest[index] = (sixel_index_t)keycolor_for_mask;
            }
        }
    }
    if (keycolor_for_mask >= 0 &&
        keycolor_for_mask < palette_entry_limit &&
        ncolors <= keycolor_for_mask) {
        ncolors = keycolor_for_mask + 1;
    }
    if ((dither->force_palette != 0 || dither->use_rgb101_palette != 0) &&
            palette_entry_limit > 0) {
        /*
         * Keep output palette slots stable for forced-palette mode.
         * Index resolution may touch fewer colors per frame, but callers
         * relying on a fixed palette need the original entry count
         * preserved.
         */
        ncolors = palette_entry_limit;
    }

    dither->ncolors = ncolors;
    /* CPU application retains the entry order. Republishing an unchanged
     * byte view is not an assignment and must not invalidate float/output
     * views. A changed count still updates the component metadata. */
    if (dither->use_rgb101_palette == 0 &&
            ncolors >= 0 &&
            (unsigned int)ncolors != entries_view.entry_count &&
            entries_view.entries != NULL &&
            entries_view.depth > 0 &&
            (size_t)ncolors <= palette_entry_capacity) {
        palette_entries_request.entries = entries_view.entries;
        palette_entries_request.colors = (unsigned int)ncolors;
        palette_entries_request.depth = entries_view.depth;
        status = palette->vtbl->init_entries(palette,
                                             &palette_entries_request);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    dither->last_apply_depth =
        sixel_helper_compute_depth(pipeline_pixelformat);

end:
    if (!parallel_active && logger != NULL) {
        int last_row;

        last_row = height > 0 ? height - 1 : 0;
        sixel_timeline_logger_logf(logger,
                          "worker",
                          "dither",
                          "finish",
                          0,
                          last_row,
                          0,
                          height,
                          0,
                          height,
                          "serial status=%d",
                          status);
    }
    if (dither != NULL) {
        /* Setup may fail after the index buffer was allocated, before any
         * lookup ran. Never publish that unfinished buffer as a result.
         * Pipeline-provided storage remains owned by the caller. */
        if (SIXEL_FAILED(status) && dest != NULL) {
            if (dest_owned) {
                sixel_allocator_free(dither->allocator, dest);
            }
            dest = NULL;
        }
        dither->last_apply_status = status;
        if (status == SIXEL_OK) {
            dither->apply_success_count += 1uL;
        }
        if (normalized_pixels != NULL) {
            sixel_allocator_free(dither->allocator, normalized_pixels);
        }
        if (target_offset != NULL) {
            if (dither->pipeline_target_offset == target_offset) {
                dither->pipeline_target_offset = NULL;
                dither->pipeline_target_offset_size = 0u;
            }
            sixel_allocator_free(dither->allocator, target_offset);
        }
        sixel_allocator_free(dither->allocator, target_pixels);
        if (icc_palette != NULL) {
            if (!reuse_icc_fhedt && dither->lookup_policy != NULL) {
                dither->lookup_policy->vtbl->unref(dither->lookup_policy);
                dither->lookup_policy = NULL;
            }
            icc_palette->vtbl->unref(icc_palette);
        }
        if (float_pipeline_pixels != NULL && owns_float_pipeline) {
            sixel_allocator_free(dither->allocator, float_pipeline_pixels);
        }
        /*
         * Frame-owned preset masks are borrowed pointers and must not be
         * released here.
         */
        if (transparent_mask != NULL && transparent_mask_owned != 0) {
            sixel_allocator_free(dither->allocator, transparent_mask);
        }
        if (logger != NULL) {
            sixel_timeline_logger_logf(logger, "controller", "dither",
                "apply_finish", -1);
        }
        if (logger_owned) {
            dither->pipeline_logger = NULL;
            sixel_timeline_logger_clear_frame_context(logger);
            sixel_timeline_logger_unref(logger);
        }
        sixel_dither_cleanup_apply_hints(dither);
        sixel_dither_unref(dither);
    }
    return dest;
}


/*
 * Verify reference counting works when new dithers are created and unrefed
 * multiple times.
 */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
