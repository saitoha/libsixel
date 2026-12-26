/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "frame.h"
#include "gpu-palette.h"
#include "gpu-ycbcr.h"
#include "scale-ycbcr-8bit-fixed.h"

struct sixel_ycbcr_rgb8_fixed {
    sixel_ycbcr_fixed_ops_t const *ops;
    void *backend;
    int width, height; /* output size of the last successful prepare */
};

static sixel_ycbcr_rgb8_fixed_t *
sixel_ycbcr_fixed_new(sixel_ycbcr_fixed_ops_t const *ops)
{
    sixel_ycbcr_rgb8_fixed_t *scaler;

    if (ops == NULL) return NULL;
    scaler = malloc(sizeof(*scaler));
    if (scaler == NULL) return NULL;
    scaler->backend = ops->create();
    if (scaler->backend == NULL) {
        free(scaler);
        return NULL;
    }
    scaler->ops = ops;
    scaler->width = scaler->height = 0;
    return scaler;
}

SIXELAPI sixel_ycbcr_rgb8_fixed_t *
sixel_ycbcr_rgb8_fixed_new(int backend)
{
    sixel_ycbcr_fixed_ops_t const *ops = NULL;

#if defined(HAVE_METAL)
    if (backend == SIXEL_YCBCR_GPU_METAL) ops = &sixel_ycbcr_fixed_metal_ops;
#endif
#if defined(HAVE_VULKAN)
    if (backend == SIXEL_YCBCR_GPU_VULKAN) ops = &sixel_ycbcr_fixed_vulkan_ops;
#endif
    (void)backend;
    return sixel_ycbcr_fixed_new(ops);
}

SIXELAPI sixel_ycbcr_rgb8_fixed_t *
sixel_ycbcr_rgb8_fixed_new_vulkan_frame(void)
{
#if defined(HAVE_VULKAN)
    return sixel_ycbcr_fixed_new(&sixel_ycbcr_fixed_vulkan_frame_ops);
#else
    return NULL;
#endif
}

SIXELAPI SIXELSTATUS
sixel_ycbcr_rgb8_fixed_run_frame(sixel_ycbcr_rgb8_fixed_t *scaler,
    float kr, float kb, int full_range, sixel_frame_t **out)
{
    if (out == NULL)
        return SIXEL_BAD_ARGUMENT;
    *out = NULL;
    if (scaler == NULL || !isfinite(kr) || !isfinite(kb) ||
        kr < 0.0f || kb < 0.0f || kr + kb >= 1.0f)
        return SIXEL_BAD_ARGUMENT;
    if (scaler->ops->run_frame == NULL)
        return SIXEL_NOT_IMPLEMENTED;
    return scaler->ops->run_frame(scaler->backend, kr, kb, full_range, out);
}

SIXELAPI void
sixel_ycbcr_rgb8_fixed_free(sixel_ycbcr_rgb8_fixed_t *scaler)
{
    if (scaler != NULL) {
        scaler->ops->destroy(scaler->backend);
        free(scaler);
    }
}

SIXELAPI int
sixel_ycbcr_rgb8_fixed_prepare(sixel_ycbcr_rgb8_fixed_t *scaler,
    int sw, int sh, int dw, int dh,
    sixel_ycbcr_rgb8_fixed_transfer_t const *transfer)
{
    if (scaler == NULL) return -1;
    scaler->width = scaler->height = 0;
    if (scaler->ops->prepare(scaler->backend, sw, sh, dw, dh, transfer) != 0)
        return -1;
    scaler->width = dw;
    scaler->height = dh;
    return 0;
}

static int
sixel_ycbcr_fixed_run_valid(sixel_ycbcr_rgb8_fixed_t const *scaler,
    unsigned char const *const planes[3], int const strides[3], float kr,
    float kb)
{
    return scaler != NULL && isfinite(kr) && isfinite(kb) &&
        kr >= 0.0f && kb >= 0.0f && kr + kb < 1.0f &&
        (planes == NULL ||
         (strides != NULL && planes[0] != NULL && planes[1] != NULL));
}

SIXELAPI int
sixel_ycbcr_rgb8_fixed_run(sixel_ycbcr_rgb8_fixed_t *scaler,
    unsigned char const *const planes[3], int const strides[3], float kr,
    float kb, int full, unsigned char *rgb)
{
    if (rgb == NULL || !sixel_ycbcr_fixed_run_valid(scaler, planes, strides,
            kr, kb)) return -1;
    return scaler->ops->run(scaler->backend, planes, strides, kr, kb, full,
                            rgb);
}

SIXELAPI SIXELSTATUS
sixel_ycbcr_rgb8_fixed_write_frame(sixel_ycbcr_rgb8_fixed_t *scaler,
    unsigned char const *const planes[3], int const strides[3], float kr,
    float kb, int full, sixel_frame_t *target)
{
    unsigned char *rgb;
    void *native;
    int result;

    if (!sixel_ycbcr_fixed_run_valid(scaler, planes, strides, kr, kb))
        return SIXEL_BAD_ARGUMENT;
    rgb = sixel_frame_get_rgb8_target(target, scaler->width, scaler->height);
    if (rgb == NULL) return SIXEL_BAD_ARGUMENT;
    result = 1;
    native = sixel_frame_get_metal_input(sixel_frame_as_interface(target),
                                         rgb);
    if (native != NULL && scaler->ops->run_native != NULL) {
        result = scaler->ops->run_native(scaler->backend, planes, strides,
                                         kr, kb, full, native);
    }
    if (result > 0) {
        result = scaler->ops->run(scaler->backend, planes, strides, kr, kb,
                                  full, rgb);
    }
    return result == 0 ? SIXEL_OK : SIXEL_RUNTIME_ERROR;
}

SIXELAPI unsigned char *
sixel_ycbcr_rgb8_fixed_input(sixel_ycbcr_rgb8_fixed_t *scaler,
    int sw, int sh, int dw, int dh, unsigned int *generation)
{
    if (scaler == NULL || scaler->ops->input == NULL) return NULL;
    return scaler->ops->input(scaler->backend, sw, sh, dw, dh, generation);
}

SIXELAPI int
sixel_ycbcr_rgb8_fixed_input_export(sixel_ycbcr_rgb8_fixed_t *scaler,
    int sw, int sh, int dw, int dh, sixel_ycbcr_rgb8_fixed_export_t *out)
{
    if (scaler == NULL || scaler->ops->input_export == NULL) return -1;
    return scaler->ops->input_export(scaler->backend, sw, sh, dw, dh, out);
}

/* Build triangle samples on the compatibility scaler's doubled 16.16
 * grid. Keep the cutoff and coefficient alignment independent of the
 * GPU program, so both backends see the same fixed-point footprint. */
int
sixel_ycbcr_fixed_axis(sixel_ycbcr_fixed_axis_t *out, int src, int dst,
    int alignment, int unit)
{
    int64_t (*rows)[16], clipped[16], *row;
    int64_t increment, center, precision, scale, delta, cutoff;
    int64_t total, denominator, error, weight;
    int ratio, log_ratio, count, longest, used, x, i, first, from, to;

    /* Keep the rounded 16.16 source step even when the exact ratio
     * would give a different phase at the far edge. */
    increment = (((int64_t)src << 16) + dst / 2) / dst;
    count = increment <= 65536 ? 3 : 1 + (2 * src + dst - 1) / dst;
    if (count > src - 2) count = src - 2;
    if (src < 16 || count > 16) return -1;
    rows = calloc((size_t)dst, sizeof(*rows));
    if (rows == NULL) return -1;
    ratio = src / dst;
    log_ratio = 0;
    for (; ratio > 1 && log_ratio < 8; ratio >>= 1) ++log_ratio;
    precision = INT64_C(1) << (54 - log_ratio);
    scale = precision >> 30;
    longest = 0;
    for (x = dst - 1; x >= 0; --x) {
        center = (2 * (int64_t)x + 1) * increment - 65536;
        first = (int)((center - (count - 2) * INT64_C(65536)) / 131072);
        row = rows[x];
        for (i = 0; i < count; ++i) {
            delta = llabs((first + i) * INT64_C(131072) - center) * 8192;
            if (increment > 65536) delta = delta * dst / src;
            if (delta < INT64_C(1073741824))
                row[i] = (INT64_C(1073741824) - delta) * scale;
        }
        /* Trim insignificant taps, keeping successive base positions
         * monotonic before the common coefficient width is chosen. */
        cutoff = 0;
        for (from = 0; from < count; ++from) {
            cutoff += row[from];
            if (cutoff > 0.002 * precision ||
                    (x < dst - 1 && first + from >= out[x + 1].pos))
                break;
        }
        out[x].pos = first + from;
        /* Compact toward zero while retaining the full extent of the row. */
        for (i = from; i < count; ++i)
            row[i - from] = row[i];
        for (i = count - from; i < count; ++i)
            row[i] = 0;
        cutoff = 0;
        used = count;
        while (used > 1) {
            cutoff += row[used - 1];
            if (cutoff > 0.002 * precision) break;
            --used;
        }
        if (longest < used) longest = used;
    }
    if (longest == 1 && alignment == 2) alignment = 1;
    used = (longest + alignment - 1) & ~(alignment - 1);
    if (used < 1 || used > 16) {
        free(rows);
        return -1;
    }

    for (x = 0; x < dst; ++x) {
        first = out[x].pos;
        row = rows[x];
        memset(clipped, 0, sizeof(clipped));
        if (first < 0) {
            /* The negative left edge folds recursively toward index zero. */
            for (i = 1; i < used; ++i) {
                to = i + first;
                row[to > 0 ? to : 0] += row[i];
                row[i] = 0;
            }
            first = 0;
        }
        out[x].pos = first <= src - used ? first : src - used;
        out[x].count = used;
        total = 0;
        for (i = 0; i < used; ++i) {
            from = first + i;
            to = (from < src ? from : src - 1) - out[x].pos;
            clipped[to] += row[i];
            total += row[i];
        }
        denominator = (total + unit / 2) / unit;
        if (denominator == 0) {
            free(rows);
            return -1;
        }
        /* Carry the residual into the next tap. Rounding coefficients
         * independently changes the accumulated chroma near byte ties. */
        error = 0;
        for (i = 0; i < used; ++i) {
            weight = clipped[i] + error;
            out[x].weight[i] = (int)((weight + denominator / 2) /
                                    denominator);
            error = weight - out[x].weight[i] * denominator;
        }
    }
    free(rows);
    return 0;
}

int
sixel_ycbcr_fixed_pack_planes(unsigned char *dst,
    unsigned char const *const planes[3], int const strides[3], int sw, int sh)
{
    unsigned char const *row;
    size_t chroma;
    int c, y, x, width, height;

    if (planes == NULL || strides == NULL || planes[0] == NULL ||
            planes[1] == NULL) return -1;
    for (c = 0; c < 3 && planes[c] != NULL; ++c) {
        width = c == 0 || planes[2] == NULL ? sw : sw / 2;
        height = c == 0 ? sh : sh / 2;
        if (llabs((long long)strides[c]) < width) return -1;
        if (c != 0 && planes[2] == NULL) {
            chroma = (size_t)sw * sh / 4u;
            for (y = 0; y < height; ++y) {
                row = planes[c] + (ptrdiff_t)y * strides[c];
                for (x = 0; x < width / 2; ++x) {
                    dst[x] = row[2 * x];
                    dst[chroma + x] = row[2 * x + 1];
                }
                dst += width / 2;
            }
        } else {
            for (y = 0; y < height; ++y) {
                memcpy(dst, planes[c] + (ptrdiff_t)y * strides[c], width);
                dst += width;
            }
        }
    }
    return 0;
}
