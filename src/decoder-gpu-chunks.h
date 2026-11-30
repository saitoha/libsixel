/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DECODER_GPU_CHUNKS_H
#define LIBSIXEL_DECODER_GPU_CHUNKS_H

/* The amalgamation emits this header even when both decoders are disabled. */
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)

#include "bit-scan.h"
#include "simd-config.h"
#if SIXEL_SIMD_NEON_A64 && SIXEL_SIMD_LITTLE_ENDIAN
# include <arm_neon.h>
#endif
#include <stdint.h>
#include <string.h>
#include "decoder-prescan.h"

typedef struct decoder_gpu_segment {
    uint32_t start, end, band, seg;
} decoder_gpu_segment_t;

typedef struct decoder_gpu_params {
    uint32_t segments, width, height, bands, initial_color;
} decoder_gpu_params_t;

enum {
    DECODER_GPU_NEEDS_CPU = 1u,
    DECODER_GPU_OUTSIDE = 2u,
    DECODER_GPU_TRANSPARENT = 4u
};

/* Chunk tags keep 24 bits of order above the 8-bit color. */
#define DECODER_GPU_MAX_SEGMENTS ((1u << 24) - 1u)

/* A thread per segment leaves the device mostly idle, since a frame has
 * only about a thousand of them; long segments are cut into chunks of
 * about this many bytes so their parses overlap. */
#define DECODER_GPU_CHUNK_BYTES SIXEL_PRESCAN_CHUNK_BYTES

static void
decoder_gpu_add_chunk(decoder_gpu_segment_t *segments, uint32_t *count,
                      uint32_t start, uint32_t end, uint32_t band,
                      uint32_t seg)
{
    segments[*count].start = start;
    segments[*count].end = end;
    segments[*count].band = band;
    segments[*count].seg = seg;
    ++*count;
}

/* Split BODY[0, LENGTH) at '$' and '-', cut long segments into chunks, and
 * stop at the string terminator.  Returns the chunk count, or 0 when the
 * body needs the CPU parser. */
/* Accel: DECODE-BODY-SPLIT neon */
static uint32_t
decoder_gpu_split(unsigned char const *body, uint32_t length,
                  decoder_gpu_segment_t *segments, uint32_t capacity,
                  uint32_t *end, uint32_t *bands)
{
    uint32_t count;
    uint32_t band;
    uint32_t seg;
    uint32_t start;
    uint32_t p;
    uint32_t i;
    unsigned char ch;
#if SIXEL_SIMD_NEON_A64 && SIXEL_SIMD_LITTLE_ENDIAN
    uint8x16_t dollar;
    uint8x16_t dash;
    uint8x16_t escape;
    uint8x16_t low;
    uint8x16_t high;
    uint8x16_t v;
    uint64_t hits;
    uint64_t data;
#endif

    count = 0u;
    band = 0u;
    seg = 0u;
    start = 0u;
    p = 0u;
#if SIXEL_SIMD_NEON_A64 && SIXEL_SIMD_LITTLE_ENDIAN
    dollar = vdupq_n_u8('$');
    dash = vdupq_n_u8('-');
    escape = vdupq_n_u8(0x1b);
    low = vdupq_n_u8(63);
    high = vdupq_n_u8(126);
    for (; p + 16u <= length; p += 16u) {
        v = vld1q_u8(body + p);
        hits = vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(
            vreinterpretq_u16_u8(vorrq_u8(vorrq_u8(vceqq_u8(v, dollar),
                vceqq_u8(v, dash)), vceqq_u8(v, escape))), 4)), 0);
        while (hits != 0u) {
            i = p + (sixel_bit_scan_forward64(hits) >> 2);
            hits &= ~(UINT64_C(0xf) << ((i - p) * 4u));
            ch = body[i];
            if (ch == 0x1b) {
                if (i + 1u < length && body[i + 1u] == '\\')
                    goto terminated;
                continue;
            }
            if (count + 1u >= capacity)
                return 0u;
            decoder_gpu_add_chunk(segments, &count, start, i, band, seg++);
            band += ch == '-';
            start = i + 1u;
        }
        /* Cut after the block's last sixel byte, which ends a token. */
        if (p + 16u - start >= DECODER_GPU_CHUNK_BYTES) {
            data = vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(
                vreinterpretq_u16_u8(vandq_u8(vcgeq_u8(v, low),
                    vcleq_u8(v, high))), 4)), 0);
            if (data != 0u) {
                i = p + (sixel_bit_scan_reverse64(data) >> 2);
                if (i >= start) {
                    if (count + 1u >= capacity)
                        return 0u;
                    decoder_gpu_add_chunk(segments, &count, start, i + 1u,
                                          band, seg);
                    start = i + 1u;
                }
            }
        }
    }
#endif
    for (; p < length; ++p) {
        ch = body[p];
        if (ch == 0x1b) {
            if (p + 1u < length && body[p + 1u] == '\\') {
                i = p;
                goto terminated;
            }
        } else if (ch == '$' || ch == '-') {
            if (count + 1u >= capacity)
                return 0u;
            decoder_gpu_add_chunk(segments, &count, start, p, band, seg++);
            band += ch == '-';
            start = p + 1u;
        } else if (ch >= 63u && ch <= 126u &&
                p + 1u - start >= DECODER_GPU_CHUNK_BYTES) {
            if (count + 1u >= capacity)
                return 0u;
            decoder_gpu_add_chunk(segments, &count, start, p + 1u, band, seg);
            start = p + 1u;
        }
    }
    i = length;
terminated:
    /* Bytes after the terminator take the legacy CPU path. */
    if (i < length && i + 2u < length)
        return 0u;
    decoder_gpu_add_chunk(segments, &count, start, i, band, seg);
    *end = i;
    *bands = band + 1u;
    return count;
}

/* The caller scanned from the DCS final byte, while the workers start
 * after the prefix parsed by the CPU. Translate the offsets once here. */
static uint32_t
decoder_gpu_rebase(sixel_decode_prescan_t const *plan,
                   unsigned char const *input, size_t length, size_t body,
                   decoder_gpu_segment_t *segments, uint32_t capacity,
                   uint32_t *end, uint32_t *bands)
{
    unsigned char const *final;
    uint32_t const *cuts;
    size_t prefix;
    size_t cut_count;
    size_t i;
    uint32_t band;
    uint32_t seg;
    uint32_t start;
    uint32_t offset;
    uint32_t kind;
    uint32_t count;
    uint32_t bias;

    if (length < 5u || body < 2u || input[length - 2u] != 0x1bu ||
            input[length - 1u] != '\\')
        return 0u;
    if (input[0] == 0x1bu && input[1] == 'P')
        prefix = 2u;
    else if (input[0] == 0x90u)
        prefix = 1u;
    else
        return 0u;
    final = (unsigned char const *)memchr(input + prefix, 'q', body - prefix);
    if (final == NULL || (size_t)(final - input) >= length - 2u)
        return 0u;

    prefix = (size_t)(final - input) + 1u;
    cuts = sixel_decode_prescan_cuts(plan, length - 2u - prefix, &cut_count);
    if (cuts == NULL || cut_count >= capacity)
        return 0u;
    bias = (uint32_t)(body - prefix);
    count = 0u;
    band = 0u;
    seg = 0u;
    start = 0u;
    for (i = 0; i < cut_count; ++i) {
        offset = cuts[i] & SIXEL_PRESCAN_CUT_OFFSET;
        if (offset < bias)
            continue;
        offset -= bias;
        kind = cuts[i] >> SIXEL_PRESCAN_CUT_SHIFT;
        if (kind == SIXEL_PRESCAN_CUT_GRAPHIC && offset <= start)
            continue;
        decoder_gpu_add_chunk(segments, &count, start, offset, band, seg);
        start = offset + (kind != SIXEL_PRESCAN_CUT_GRAPHIC);
        band += kind == SIXEL_PRESCAN_CUT_NL;
        seg += kind != SIXEL_PRESCAN_CUT_GRAPHIC;
    }
    *end = (uint32_t)(length - 2u - body);
    *bands = band + 1u;
    decoder_gpu_add_chunk(segments, &count, start, *end, band, seg);
    return count;
}

#endif /* HAVE_METAL || HAVE_VULKAN */
#endif
