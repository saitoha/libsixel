// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct JajuniFloat32Params {
    uint width, height, colors, serpentine;
    uint step, tiles_x, clamp_policy, source_tail;
    float margin, deadzone_squared;
    uint index_tail, capture_query;
};

constant int2 jajuni_float32_offsets[] = {
    { 1, 0 }, { 2, 0 }, { -2, 1 }, { -1, 1 }, { 0, 1 }, { 1, 1 }, { 2, 1
    }, { -2, 2 }, { -1, 2 }, { 0, 2 }, { 1, 2 }, { 2, 2 }
};
constant float jajuni_float32_weights[] = {
    0x1.2aaaaap-3f, 0x1.aaaaaap-4f, 0x1.0p-4f, 0x1.aaaaaap-4f,
    0x1.2aaaaap-3f, 0x1.aaaaaap-4f, 0x1.0p-4f, 0x1.555556p-6f, 0x1.0p-4f,
    0x1.aaaaaap-4f, 0x1.0p-4f, 0x1.555556p-6f
};

#if defined(SIXEL_RGBF32_TILE_LOOKUP)
#define JAJUNI_FP32_LOOKUP_BUFFER \
    device const packed_float3 *tail [[buffer(10)]],
#define JAJUNI_FP32_NEAREST(q) \
    lookup_rgbf32_tile_nearest(q, palette, p.colors, candidates[group], \
                              simd, true)
#elif defined(JAJUNI_FP32_CELL_LOOKUP)
#if defined(SIXEL_RGBF32_LOOKUP_CONFIG)
#define JAJUNI_FP32_CONFIG constant uchar *config [[buffer(13)]],
#define JAJUNI_FP32_NEAREST(q) \
    lookup_rgbf32(q, palette, p.colors, lookup, config)
#elif defined(JAJUNI_FP32_LOOKUP_PROGRAM)
#define JAJUNI_FP32_CONFIG
#define JAJUNI_FP32_NEAREST(q) lookup_rgbf32(q, palette, p.colors, lookup)
#else
#define JAJUNI_FP32_CONFIG
#define JAJUNI_FP32_NEAREST(q) jajuni_float32_nearest(q, lookup, p.colors)
#endif
#ifdef JAJUNI_FP32_LOOKUP_PROGRAM
#define JAJUNI_FP32_TABLE device const uchar *lookup [[buffer(10)]],
#else
#define JAJUNI_FP32_TABLE constant float4 *lookup [[buffer(10)]],
#endif
#define JAJUNI_FP32_LOOKUP_BUFFER JAJUNI_FP32_TABLE \
    device const packed_float3 *tail [[buffer(11)]], \
    device uchar *index_tail [[buffer(12)]], JAJUNI_FP32_CONFIG
#elif defined(JAJUNI_FP32_LOOKUP_PROGRAM)
#define JAJUNI_FP32_LOOKUP_BUFFER device const uchar *lookup [[buffer(10)]],
#define JAJUNI_FP32_NEAREST(q) lookup_rgbf32(q, palette, p.colors, lookup)
#else
#define JAJUNI_FP32_LOOKUP_BUFFER constant float4 *lookup [[buffer(10)]],
#define JAJUNI_FP32_NEAREST(q) jajuni_float32_nearest(q, lookup, p.colors)
#endif

#if !defined(JAJUNI_FP32_LOOKUP_PROGRAM)
/* Score four palette entries at once. Lane minima keep the earliest
 * entry on ties, then the final reduction resolves ties across lanes. */
static uint
jajuni_float32_nearest(float3 query, constant float4 *palette,
                     uint colors)
{
    float4 best = float4(INFINITY);
    uint4 index = uint4(colors);
    const uint4 lanes = uint4(0u, 1u, 2u, 3u);
    for (uint i = 0; i < (colors + 3u) / 4u; ++i) {
        float4 r = query.x - palette[i * 3u];
        float4 g = query.y - palette[i * 3u + 1u];
        float4 b = query.z - palette[i * 3u + 2u];
        float4 distance = (r * r + g * g) + b * b;
        bool4 better = distance < best;
        best = select(best, distance, better);
        index = select(index, i * 4u + lanes, better);
    }
    float minimum = min(min(best.x, best.y), min(best.z, best.w));
    uint4 tied = select(uint4(colors), index, best == minimum);
    return min(min(tied.x, tied.y), min(tied.z, tied.w));
}

#endif

static float3
jajuni_float32_candidate(float3 source, float3 incoming,
                     constant JajuniFloat32Params &p)
{
    if (dot(incoming, incoming) < p.deadzone_squared) {
        return source;
    }
    float3 value = source + incoming;
    // Signed chroma has the same unit span as lightness.
    uint clamp_policy = p.clamp_policy & 3u;
#if defined(SIXEL_OKLAB_WORKSPACE) && !defined(SIXEL_RGBF32_TILE_LOOKUP)
    const float3 minimum(0.0f, -0.5f, -0.5f);
    const float3 maximum(1.0f, 0.5f, 0.5f);
#elif !defined(JAJUNI_FP32_LOOKUP_PROGRAM) || defined(SIXEL_RGBF32_TILE_LOOKUP)
    // Exhaustive and tiled recorders can use either working space.
    const float chroma_min = (p.clamp_policy & 4u) != 0u ? -0.5f : 0.0f;
    const float3 minimum(0.0f, chroma_min, chroma_min);
    const float3 maximum = minimum + 1.0f;
#else
    const float3 minimum(0.0f);
    const float3 maximum(1.0f);
#endif
    if (clamp_policy == 3u ||
            (all(value >= minimum) && all(value <= maximum))) {
        return value;
    }
    float3 lo = min(source, minimum);
    float3 hi = max(source, maximum);
    if (clamp_policy == 2u) {
        return clamp(value, lo, hi);
    }
    lo -= p.margin;
    hi += p.margin;
    if (all(value >= lo) && all(value <= hi)) {
        return value;
    }
    float scale = 1.0f;
    for (uint channel = 0; channel < 3u; ++channel) {
        if (value[channel] < lo[channel]) {
            scale = min(scale, (lo[channel] - source[channel]) /
                               incoming[channel]);
        } else if (value[channel] > hi[channel]) {
            scale = min(scale, (hi[channel] - source[channel]) /
                               incoming[channel]);
        }
    }
    return source + incoming * scale;
}

/* Accel: DITHER-JAJUNI metal-fp32 */
kernel void
sixel_gpu_palette_rgbf32_jajuni(
    device const packed_float3 *source [[buffer(0)]],
    constant packed_float3 *palette [[buffer(1)]],
    device packed_float3 *a [[buffer(2)]],
    device packed_float3 *b [[buffer(3)]],
    device uchar *indexes [[buffer(4)]],
    constant uint2 *positions [[buffer(6)]],
    constant JajuniFloat32Params &p [[buffer(7)]],
    device atomic_uint *invalid [[buffer(8)]],
    JAJUNI_FP32_LOOKUP_BUFFER
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    uint lane [[thread_position_in_grid]],
    uint group [[simdgroup_index_in_threadgroup]],
    uint simd [[thread_index_in_simdgroup]])
#else
    uint lane [[thread_position_in_grid]])
#endif
{
#if defined(SIXEL_RGBF32_LOOKUP_CONFIG)
    // FHEDT feedback consumes the separately rounded CPU tap sum.
#pragma clang fp contract(off)
#endif
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    threadgroup uchar candidates[4][256];
#endif
    bool initialize = p.step == 8u;
    uint x;
    uint y;
    uint earlier = 0u;
    if (initialize) {
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
        if (p.colors > 32u) {
            /* Give each SIMD group a compact 8x4 source rectangle. */
            uint columns = (p.width + 7u) / 8u;
            uint tile = lane / 32u;
            x = (tile % columns) * 8u + lane % 8u;
            y = (tile / columns) * 4u + (lane % 32u) / 8u;
        } else
#endif
        {
            x = lane % p.width;
            y = lane / p.width;
        }
    } else {
        uint tile = lane / 1024u;
        uint2 entry = positions[(p.step % 4u) * 1024u + lane % 1024u];
        uint packed = p.serpentine != 0u ? entry.y : entry.x;
        uint position = packed & 4095u;
        earlier = packed >> 12u;
        x = (tile % p.tiles_x) * 64u + position % 64u;
        y = (tile / p.tiles_x) * 64u + position / 64u;
    }

    bool active = x < p.width && y < p.height;
#if !defined(SIXEL_RGBF32_TILE_LOOKUP)
    if (!active) return;
#endif
    // Each phase reads the old residuals for its own phase and the new
    // ones of earlier phases. No thread reads a same-dispatch write.
    uint cycle = p.step / 4u;
    uint pos = y * p.width + x;
    float3 incoming = float3(0.0f);
    if (active && !initialize) {
#if defined(SIXEL_RGBF32_LOOKUP_CONFIG) || defined(JAJUNI_FP32_CELL_LOOKUP)
        if (x >= 2u && x + 2u < p.width && y >= 2u) {
            // Check the whole stencil once for interior pixels.
            int direction = p.serpentine && (y & 1u) ? -1 : 1;
            int previous = p.serpentine ? -direction : direction;
#pragma clang loop unroll(full)
            for (uint i = 0; i < 12u; ++i) {
                int2 offset = jajuni_float32_offsets[i];
                int dx = offset.x * (offset.y == 1 ? previous : direction);
                uint sender = pos - uint(offset.y) * p.width - uint(dx);
                uint version = cycle ^ ((earlier >> i) & 1u);
                device const packed_float3 *state = version == 0u ? a : b;
                float3 residual = float3(state[sender]);
                if (version == 0u && cycle != 0u && p.capture_query)
                    residual -= float3(palette[indexes[sender]]);
                incoming += residual * jajuni_float32_weights[i];
            }
        } else
#endif
        {
#pragma clang loop unroll(full)
            for (uint i = 0; i < 12u; ++i) {
                int sy = int(y) - jajuni_float32_offsets[i].y;
                int direction = (p.serpentine != 0 && (sy & 1)) ? -1 : 1;
                int sx = int(x) - direction * jajuni_float32_offsets[i].x;
                if (sy < 0 || sx < 0 || sx >= int(p.width)) continue;
                uint sender = uint(sy) * p.width + uint(sx);
                uint version = cycle ^ ((earlier >> i) & 1u);
                device const packed_float3 *state = version == 0u ? a : b;
                float3 residual = float3(state[sender]);
                if (version == 0u && cycle != 0u && p.capture_query)
                    residual -= float3(palette[indexes[sender]]);
                incoming += residual * jajuni_float32_weights[i];
            }
        }
    }
    float3 query = float3(INFINITY);
    if (active) {
#if defined(SIXEL_RGBF32_TILE_LOOKUP) || defined(JAJUNI_FP32_CELL_LOOKUP)
        float3 src = pos < p.source_tail ? float3(source[pos])
                                       : float3(tail[pos - p.source_tail]);
#else
        float3 src = float3(source[pos]);
#endif
        query = initialize ? src : jajuni_float32_candidate(src, incoming, p);
        if (!all(isfinite(query))) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
            query = float3(0.0f);
        }
    }
    uint index = JAJUNI_FP32_NEAREST(query);
    if (!active) return;
    if (index == p.colors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        index = 0u;
    }
    if (initialize) {
        a[pos] = query - float3(palette[index]);
        return;
    }
    if (cycle == 0u) {
        b[pos] = query - float3(palette[index]);
    } else {
#if defined(JAJUNI_FP32_CELL_LOOKUP)
        // Earlier phases recover the carry from the stored query and index.
        if (p.capture_query)
            a[pos] = packed_float3(query);
        else if (p.step != 7u)
#endif
        {
            a[pos] = query - float3(palette[index]);
        }
#if defined(JAJUNI_FP32_CELL_LOOKUP) && !defined(SIXEL_RGBF32_TILE_LOOKUP)
        device uchar *out = pos < p.index_tail ? indexes + pos
            : index_tail + (pos - p.index_tail);
        *out = uchar(index);
#else
        indexes[pos] = uchar(index);
#endif
    }
}
