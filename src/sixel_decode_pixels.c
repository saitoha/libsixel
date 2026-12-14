/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2025 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
/*
 * Shared SIXEL memory decoding helper for packed pixel output.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if HAVE_STDINT_H
# include <stdint.h>
#endif  /* HAVE_STDINT_H */

#ifndef SIZE_MAX
# define SIZE_MAX ((size_t)-1)
#endif  /* SIZE_MAX */

#include <sixel.h>

#include "sixel_decode_pixels.h"

#define SIXEL_DECODE_MAX_SIZE SIXEL_DECODE_PIXELS_MAX_SIZE

static int
sixel_decode_pixels_depth(int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
    case SIXEL_PIXELFORMAT_BGR888:
        return 3;
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
    case SIXEL_PIXELFORMAT_XRGB8888:
    case SIXEL_PIXELFORMAT_RGBX8888:
    case SIXEL_PIXELFORMAT_XBGR8888:
    case SIXEL_PIXELFORMAT_BGRX8888:
        return 4;
    default:
        break;
    }

    return 0;
}

static int
sixel_decode_pixels_format_has_alpha(int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
        return 1;
    default:
        break;
    }

    return 0;
}

static int
sixel_decode_pixels_alpha_is_opaque(unsigned char const *rgba,
                                    size_t total)
{
    size_t i;

    for (i = 0u; i < total; ++i) {
        if (rgba[i * 4u + 3u] != 0xffu) {
            return 0;
        }
    }

    return 1;
}

static unsigned char
sixel_decode_pixels_blend(unsigned char src,
                          unsigned char bg,
                          unsigned int alpha)
{
    return (unsigned char)(((unsigned int)src * alpha +
                            (unsigned int)bg * (255u - alpha)) / 255u);
}

static void
sixel_decode_pixels_store(unsigned char *dst,
                          unsigned char const *src,
                          int pixelformat,
                          unsigned char const *bg)
{
    unsigned int alpha;
    unsigned char r;
    unsigned char g;
    unsigned char b;

    alpha = src[3];
    if (!sixel_decode_pixels_format_has_alpha(pixelformat)) {
        r = sixel_decode_pixels_blend(src[0], bg[0], alpha);
        g = sixel_decode_pixels_blend(src[1], bg[1], alpha);
        b = sixel_decode_pixels_blend(src[2], bg[2], alpha);
    } else {
        r = src[0];
        g = src[1];
        b = src[2];
    }

    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
        dst[0] = r;
        dst[1] = g;
        dst[2] = b;
        break;
    case SIXEL_PIXELFORMAT_BGR888:
        dst[0] = b;
        dst[1] = g;
        dst[2] = r;
        break;
    case SIXEL_PIXELFORMAT_RGBA8888:
        dst[0] = r;
        dst[1] = g;
        dst[2] = b;
        dst[3] = src[3];
        break;
    case SIXEL_PIXELFORMAT_ARGB8888:
        dst[0] = src[3];
        dst[1] = r;
        dst[2] = g;
        dst[3] = b;
        break;
    case SIXEL_PIXELFORMAT_BGRA8888:
        dst[0] = b;
        dst[1] = g;
        dst[2] = r;
        dst[3] = src[3];
        break;
    case SIXEL_PIXELFORMAT_ABGR8888:
        dst[0] = src[3];
        dst[1] = b;
        dst[2] = g;
        dst[3] = r;
        break;
    case SIXEL_PIXELFORMAT_XRGB8888:
        dst[0] = 0xffu;
        dst[1] = r;
        dst[2] = g;
        dst[3] = b;
        break;
    case SIXEL_PIXELFORMAT_RGBX8888:
        dst[0] = r;
        dst[1] = g;
        dst[2] = b;
        dst[3] = 0xffu;
        break;
    case SIXEL_PIXELFORMAT_XBGR8888:
        dst[0] = 0xffu;
        dst[1] = b;
        dst[2] = g;
        dst[3] = r;
        break;
    case SIXEL_PIXELFORMAT_BGRX8888:
        dst[0] = b;
        dst[1] = g;
        dst[2] = r;
        dst[3] = 0xffu;
        break;
    default:
        break;
    }
}

static SIXELSTATUS
sixel_decode_pixels_convert(unsigned char *decoded,
                            int width,
                            int height,
                            int pixelformat,
                            unsigned char const *bg,
                            unsigned char **out_pixels,
                            unsigned int *result_flags,
                            sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    unsigned char *converted;
    unsigned char const *src;
    unsigned char *dst;
    size_t total;
    size_t i;
    int depth;
    int alpha_opaque;

    status = SIXEL_FALSE;
    converted = NULL;
    src = NULL;
    dst = NULL;
    total = 0u;
    i = 0u;
    depth = 0;
    alpha_opaque = 0;

    if (decoded == NULL || out_pixels == NULL || result_flags == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (width <= 0 || height <= 0) {
        return SIXEL_BAD_INPUT;
    }

    depth = sixel_decode_pixels_depth(pixelformat);
    if (depth == 0) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels: unsupported output pixelformat.");
        return SIXEL_BAD_ARGUMENT;
    }

    total = (size_t)width * (size_t)height;
    if (total > SIZE_MAX / (size_t)depth) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels: image is too large to convert.");
        return SIXEL_BAD_ALLOCATION;
    }

    if ((*result_flags & SIXEL_DECODE_PIXELS_RESULT_ALPHA_KNOWN_INTERNAL) !=
            0u) {
        alpha_opaque = (*result_flags &
            SIXEL_DECODE_PIXELS_RESULT_ALPHA_OPAQUE_INTERNAL) != 0u;
    } else {
        alpha_opaque = sixel_decode_pixels_alpha_is_opaque(decoded, total);
    }
    *result_flags &= ~SIXEL_DECODE_PIXELS_RESULT_INTERNAL_MASK;
    if (!sixel_decode_pixels_format_has_alpha(pixelformat) || alpha_opaque) {
        *result_flags |= SIXEL_DECODE_PIXELS_RESULT_ALPHA_OPAQUE;
    }

    if (pixelformat == SIXEL_PIXELFORMAT_RGBA8888) {
        *out_pixels = decoded;
        return SIXEL_OK;
    }

    converted = (unsigned char *)sixel_allocator_malloc(
        allocator, total * (size_t)depth);
    if (converted == NULL) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels: allocation failed for pixel output.");
        return SIXEL_BAD_ALLOCATION;
    }

    src = decoded;
    dst = converted;
    for (i = 0u; i < total; ++i) {
        sixel_decode_pixels_store(dst, src, pixelformat, bg);
        src += 4;
        dst += depth;
    }

    *out_pixels = converted;
    status = SIXEL_OK;

    return status;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_pixels_finish_rgba(unsigned char **decoded,
                                int width,
                                int height,
                                int pixelformat,
                                unsigned char const *bg,
                                unsigned int result_flags,
                                sixel_decode_result_t *result,
                                sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    unsigned char *converted;
    unsigned char const default_bg[3] = { 0u, 0u, 0u };
    unsigned char const *output_bg;
    int depth;

    converted = NULL;
    output_bg = bg;
    depth = 0;

    if (decoded == NULL || *decoded == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (output_bg == NULL) {
        output_bg = default_bg;
    }
    if (pixelformat == SIXEL_PIXELFORMAT_BANDCOLUMNS) {
        /* The decoder could not keep its columns; RGBA says so. */
        pixelformat = SIXEL_PIXELFORMAT_RGBA8888;
    }

    depth = sixel_decode_pixels_depth(pixelformat);
    if (depth == 0) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels: unsupported output pixelformat.");
        return SIXEL_BAD_ARGUMENT;
    }

    /* Guard against runaway inputs before exposing the buffer. */
    if (width > SIXEL_DECODE_MAX_SIZE || height > SIXEL_DECODE_MAX_SIZE) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels: image exceeds 6000x6000 pixels.");
        return SIXEL_BAD_INPUT;
    }

    status = sixel_decode_pixels_convert(*decoded,
                                         width,
                                         height,
                                         pixelformat,
                                         output_bg,
                                         &converted,
                                         &result_flags,
                                         allocator);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (converted != *decoded) {
        if (allocator != NULL) {
            sixel_allocator_free(allocator, *decoded);
        } else {
            free(*decoded);
        }
    }
    *decoded = NULL;

    result->pixels = converted;
    result->width = width;
    result->height = height;
    result->pixelformat = pixelformat;
    result->stride = width * depth;
    result->flags = result_flags;

    return SIXEL_OK;
}

/* Hand out a kept band-column buffer as it is. */
static void
sixel_decode_pixels_finish_columns(unsigned char **decoded, int width,
                                   int height, unsigned int result_flags,
                                   sixel_decode_result_t *result)
{
    unsigned int flags;

    flags = result_flags & ~SIXEL_DECODE_PIXELS_RESULT_INTERNAL_MASK;
    if ((result_flags & SIXEL_DECODE_PIXELS_RESULT_ALPHA_OPAQUE_INTERNAL) !=
            0u) {
        flags |= SIXEL_DECODE_PIXELS_RESULT_ALPHA_OPAQUE;
    }
    result->pixels = *decoded;
    result->width = width;
    result->height = height;
    result->pixelformat = SIXEL_PIXELFORMAT_BANDCOLUMNS;
    result->stride = width * 8;
    result->flags = flags;
    *decoded = NULL;
}

static int
sixel_decode_pixels_request_depth(int pixelformat, unsigned int *decode_flags)
{
    if (pixelformat == SIXEL_PIXELFORMAT_BANDCOLUMNS) {
        *decode_flags |= SIXEL_DECODE_PIXELS_OPTION_BANDCOLUMNS_INTERNAL;
        return 4;
    }
    return sixel_decode_pixels_depth(pixelformat);
}

SIXELAPI SIXELSTATUS
sixel_bandcolumns_to_rgba(unsigned char const *buffer, int width, int height,
                          unsigned char *dst, size_t dst_stride,
                          int keep_unpainted)
{
    uint64_t const *columns;
    uint32_t lut[256];
    uint32_t value;
    uint64_t word;
    unsigned char *row;
    size_t w;
    int band;
    int rows;
    int r;
    int x;

    if (buffer == NULL || dst == NULL || width <= 0 || height <= 0 ||
            dst_stride < (size_t)width * 4u) {
        return SIXEL_BAD_ARGUMENT;
    }
    memcpy(lut, buffer, sizeof(lut));
    columns = (uint64_t const *)(void const *)(buffer +
        SIXEL_BANDCOLUMNS_PALETTE_BYTES);
    w = (size_t)width;
    for (band = 0; band * 6 < height; ++band) {
        rows = height - band * 6 < 6 ? height - band * 6 : 6;
        for (r = 0; r < rows; ++r) {
            row = dst + ((size_t)band * 6u + (size_t)r) * dst_stride;
            for (x = 0; x < width; ++x) {
                word = columns[(size_t)band * w + (size_t)x];
                if ((word >> (48 + r)) & 1u) {
                    value = lut[(word >> (r * 8)) & 255u];
                } else if (keep_unpainted) {
                    continue;
                } else {
                    value = 0u;
                }
                memcpy(row + (size_t)x * 4u, &value, sizeof(value));
            }
        }
    }
    return SIXEL_OK;
}

static SIXELSTATUS sixel_decode_pixels_try(
    unsigned char const *data, size_t size, unsigned int decode_flags,
    sixel_palette_transform_t const *transform, unsigned char **out_pixels,
    int *out_width, int *out_height, unsigned int *result_flags,
    sixel_allocator_t *allocator, sixel_decode_prescan_t const *plan)
{
    SIXELSTATUS status;
    unsigned char *buffer;

    if (data == NULL || out_pixels == NULL || out_width == NULL ||
            out_height == NULL || result_flags == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (size == 0 || size > (size_t)(INT_MAX - 2)) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels: invalid input size.");
        return SIXEL_BAD_INPUT;
    }

    /*
     * The historical decoder entry points take mutable buffers, but the parser
     * only reads input bytes.  Keep the public memory decoder zero-copy on the
     * normal path and allocate a mutable work buffer only for terminator retry.
     */
    buffer = (unsigned char *)(void const *)data;
    status = sixel_decode_direct_prescanned(
        buffer, (int)size, decode_flags, transform, 0, NULL, 0u, out_pixels,
        out_width, out_height, NULL, NULL, result_flags, allocator, plan);

    return status;
}

static SIXELSTATUS sixel_decode_pixels_terminated_attempts(
    unsigned char *workbuf, size_t size, unsigned int decode_flags,
    sixel_palette_transform_t const *transform, unsigned char **out_pixels,
    int *out_width, int *out_height, unsigned int *result_flags,
    sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    unsigned int second_flags;
    unsigned int third_flags;

    second_flags = 0u;
    third_flags = 0u;

    /* Retry with a synthetic BEL terminator for truncated streams. */
    workbuf[size] = 0x07u;
    status = sixel_decode_pixels_try(workbuf, size + 1u, decode_flags,
                                     transform, out_pixels, out_width,
                                     out_height, &second_flags, allocator, NULL);
    if (status == SIXEL_OK) {
        *result_flags = second_flags;
        return status;
    }

    /* Retry with ESC \ (ST) in case BEL is not accepted. */
    workbuf[size] = 0x1bu;
    workbuf[size + 1u] = '\\';
    status = sixel_decode_pixels_try(workbuf, size + 2u, decode_flags,
                                     transform, out_pixels, out_width,
                                     out_height, &third_flags, allocator, NULL);
    if (status == SIXEL_OK) {
        *result_flags = third_flags;
    }

    return status;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_pixels_mapped_prescan(
    unsigned char const *data, size_t size,
    sixel_decode_options_t const *options,
    sixel_palette_transform_t const *transform,
    sixel_decode_prescan_t const *plan, sixel_decode_result_t *result,
    sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    sixel_allocator_t *work_allocator;
    unsigned char *workbuf;
    unsigned char *decoded;
    unsigned char const default_bg[3] = { 0u, 0u, 0u };
    unsigned char const *bg;
    unsigned int decode_flags;
    unsigned int result_flags;
    unsigned int first_flags;
    int width;
    int height;
    int pixelformat;
    int depth;

    status = SIXEL_FALSE;
    work_allocator = allocator;
    workbuf = NULL;
    decoded = NULL;
    bg = default_bg;
    decode_flags = 0u;
    result_flags = 0u;
    first_flags = 0u;
    width = 0;
    height = 0;
    pixelformat = SIXEL_PIXELFORMAT_RGBA8888;
    depth = 0;

    if (data == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    result->pixels = NULL;
    result->width = 0;
    result->height = 0;
    result->pixelformat = 0;
    result->stride = 0;
    result->flags = 0u;
    if (transform != NULL && transform->map_rgb == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (options != NULL) {
        decode_flags = options->flags;
        if (options->preferred_pixelformat != 0) {
            pixelformat = options->preferred_pixelformat;
        }
        bg = options->bgcolor;
    }

    depth = sixel_decode_pixels_request_depth(pixelformat, &decode_flags);
    if (depth == 0) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels: unsupported output pixelformat.");
        return SIXEL_BAD_ARGUMENT;
    }

    if (size == 0 || size > (size_t)(INT_MAX - 2) ||
            size > (SIZE_MAX - 2u)) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels: invalid input size.");
        return SIXEL_BAD_INPUT;
    }

    if (work_allocator != NULL) {
        sixel_allocator_ref(work_allocator);
    } else {
        status = sixel_allocator_new(&work_allocator,
                                     NULL,
                                     NULL,
                                     NULL,
                                     NULL);
        if (SIXEL_FAILED(status)) {
            work_allocator = NULL;
            goto cleanup;
        }
    }

    status =
        sixel_decode_pixels_try(data, size, decode_flags, transform, &decoded,
                                &width, &height, &first_flags, work_allocator, plan);
    if (status == SIXEL_OK) {
        result_flags = first_flags;
    } else {
        workbuf = (unsigned char *)sixel_allocator_malloc(work_allocator,
                                                          size + 2u);
        if (workbuf == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            sixel_helper_set_additional_message(
                "sixel_decode_pixels: allocation failed for input copy.");
            goto cleanup;
        }
        memcpy(workbuf, data, size);

        status = sixel_decode_pixels_terminated_attempts(
            workbuf, size, decode_flags, transform, &decoded, &width, &height,
            &result_flags, work_allocator);
        if (SIXEL_FAILED(status)) {
            goto cleanup;
        }
    }

    if ((result_flags & SIXEL_DECODE_PIXELS_RESULT_BANDCOLUMNS_INTERNAL) !=
            0u) {
        sixel_decode_pixels_finish_columns(&decoded, width, height,
                                           result_flags, result);
        status = SIXEL_OK;
        goto cleanup;
    }
    status = sixel_decode_pixels_finish_rgba(&decoded,
                                             width,
                                             height,
                                             pixelformat,
                                             bg,
                                             result_flags,
                                             result,
                                             work_allocator);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    status = SIXEL_OK;

cleanup:
    if (decoded != NULL) {
        sixel_allocator_free(work_allocator, decoded);
        decoded = NULL;
    }
    if (workbuf != NULL) {
        sixel_allocator_free(work_allocator, workbuf);
        workbuf = NULL;
    }
    if (work_allocator != NULL) {
        sixel_allocator_unref(work_allocator);
    }

    return status;
}

SIXELAPI SIXELSTATUS
sixel_decode_pixels_mapped(
    unsigned char const *data, size_t size,
    sixel_decode_options_t const *options,
    sixel_palette_transform_t const *transform, sixel_decode_result_t *result,
    sixel_allocator_t *allocator)
{
    return sixel_decode_pixels_mapped_prescan(data, size, options, transform,
                                             NULL, result, allocator);
}

SIXELAPI SIXELSTATUS
sixel_decode_pixels_body_mapped(
    unsigned char const *body, size_t body_size, int const *params,
    size_t nparams, sixel_decode_options_t const *options,
    sixel_palette_transform_t const *transform, sixel_decode_result_t *result,
    sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    sixel_allocator_t *work_allocator;
    unsigned char *decoded;
    unsigned char *buffer;
    unsigned char empty_body;
    unsigned char const default_bg[3] = { 0u, 0u, 0u };
    unsigned char const *bg;
    unsigned int decode_flags;
    unsigned int result_flags;
    int width;
    int height;
    int pixelformat;
    int depth;

    status = SIXEL_FALSE;
    work_allocator = allocator;
    decoded = NULL;
    buffer = NULL;
    empty_body = 0u;
    bg = default_bg;
    decode_flags = 0u;
    result_flags = 0u;
    width = 0;
    height = 0;
    pixelformat = SIXEL_PIXELFORMAT_RGBA8888;
    depth = 0;

    if ((body == NULL && body_size != 0u) || result == NULL ||
            (params == NULL && nparams != 0u)) {
        return SIXEL_BAD_ARGUMENT;
    }

    result->pixels = NULL;
    result->width = 0;
    result->height = 0;
    result->pixelformat = 0;
    result->stride = 0;
    result->flags = 0u;
    if (transform != NULL && transform->map_rgb == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (options != NULL) {
        decode_flags = options->flags;
        if (options->preferred_pixelformat != 0) {
            pixelformat = options->preferred_pixelformat;
        }
        bg = options->bgcolor;
    }

    depth = sixel_decode_pixels_request_depth(pixelformat, &decode_flags);
    if (depth == 0) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels_body: unsupported output pixelformat.");
        return SIXEL_BAD_ARGUMENT;
    }

    if (body_size > (size_t)INT_MAX) {
        sixel_helper_set_additional_message(
            "sixel_decode_pixels_body: invalid input size.");
        return SIXEL_BAD_INPUT;
    }

    if (work_allocator != NULL) {
        sixel_allocator_ref(work_allocator);
    } else {
        status = sixel_allocator_new(&work_allocator,
                                     NULL,
                                     NULL,
                                     NULL,
                                     NULL);
        if (SIXEL_FAILED(status)) {
            work_allocator = NULL;
            goto cleanup;
        }
    }

    buffer = body_size == 0u ?
        &empty_body : (unsigned char *)(void const *)body;
    status = sixel_decode_direct_mapped(
        buffer, (int)body_size, decode_flags, transform, 1, params, nparams,
        &decoded, &width, &height, NULL, NULL, &result_flags, work_allocator);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }

    if ((result_flags & SIXEL_DECODE_PIXELS_RESULT_BANDCOLUMNS_INTERNAL) !=
            0u) {
        sixel_decode_pixels_finish_columns(&decoded, width, height,
                                           result_flags, result);
        status = SIXEL_OK;
        goto cleanup;
    }
    status = sixel_decode_pixels_finish_rgba(&decoded,
                                             width,
                                             height,
                                             pixelformat,
                                             bg,
                                             result_flags,
                                             result,
                                             work_allocator);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    status = SIXEL_OK;

cleanup:
    if (decoded != NULL) {
        sixel_allocator_free(work_allocator, decoded);
        decoded = NULL;
    }
    if (work_allocator != NULL) {
        sixel_allocator_unref(work_allocator);
    }

    return status;
}

/* Preserve the original ABI and its unmapped behavior. */
SIXELAPI SIXELSTATUS
sixel_decode_pixels(unsigned char const *data,
                    size_t size,
                    sixel_decode_options_t const *options,
                    sixel_decode_result_t *result,
                    sixel_allocator_t *allocator)
{
    return sixel_decode_pixels_mapped(data, size, options, NULL, result,
                                      allocator);
}

SIXELAPI SIXELSTATUS
sixel_decode_pixels_body(
    unsigned char const *body, size_t body_size, int const *params,
    size_t nparams, sixel_decode_options_t const *options,
    sixel_decode_result_t *result, sixel_allocator_t *allocator)
{
    return sixel_decode_pixels_body_mapped(body, body_size, params, nparams,
                                           options, NULL, result, allocator);
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
