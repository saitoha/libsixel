// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct Lso2Float32Params {
    uint width, height, colors, serpentine;
    uint step, tiles_x, clamp_policy, source_tail;
    float margin;
    uint index_tail, capture_query;
};

constant int2 lso2_float32_offsets[] = {
    { 1, 0 }, { 4, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 }, { 0, 4 }
};

#if defined(SIXEL_RGBF32_TILE_LOOKUP)
#define LSO2_FP32_LOOKUP_BUFFER \
    device const packed_float3 *tail [[buffer(10)]],
#define LSO2_FP32_NEAREST(q) \
    lookup_rgbf32_tile_nearest(q, palette, p.colors, candidates[group], \
                              simd, true)
#elif defined(LSO2_FP32_CELL_LOOKUP)
#if defined(SIXEL_RGBF32_LOOKUP_CONFIG)
#define LSO2_FP32_CONFIG constant uchar *config [[buffer(13)]],
#define LSO2_FP32_NEAREST(q) lookup_rgbf32(q, palette, p.colors, lookup, config)
#else
#define LSO2_FP32_CONFIG
#define LSO2_FP32_NEAREST(q) lookup_rgbf32(q, palette, p.colors, lookup)
#endif
#define LSO2_FP32_LOOKUP_BUFFER \
    device const uchar *lookup [[buffer(10)]], \
    device const packed_float3 *tail [[buffer(11)]], \
    device uchar *index_tail [[buffer(12)]], LSO2_FP32_CONFIG
#elif defined(LSO2_FP32_LOOKUP_PROGRAM)
#define LSO2_FP32_LOOKUP_BUFFER device const uchar *lookup [[buffer(10)]],
#define LSO2_FP32_NEAREST(q) lookup_rgbf32(q, palette, p.colors, lookup)
#else
#define LSO2_FP32_LOOKUP_BUFFER constant float4 *lookup [[buffer(10)]],
#define LSO2_FP32_NEAREST(q) lso2_float32_nearest(q, lookup, p.colors)
/* Score four palette entries at once. Lane minima keep the earliest
 * entry on ties, then the final reduction resolves ties across lanes. */
static uint
lso2_float32_nearest(float3 query, constant float4 *palette,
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

#if defined(SIXEL_RGBF32_LOOKUP_CONFIG)
template <bool Interior>
static float3
lso2_float32_incoming(device const packed_float3 *a,
    device const packed_float3 *b, constant float *weights,
    uint x, uint y, uint pos, uint earlier, uint cycle,
    constant Lso2Float32Params &p)
{
#pragma clang fp contract(off)
    int direction = p.serpentine && (y & 1u) ? -1 : 1;
    int previous = p.serpentine ? -direction : direction;
    float3 incoming(0.0f);
#pragma clang loop unroll(full)
    for (uint i = 0u; i < 6u; ++i) {
        int2 offset = lso2_float32_offsets[i];
        int dx = offset.x * (offset.y == 1 ? previous : direction);
        int sx = int(x) - dx;
        if (!Interior && (y < uint(offset.y) || sx < 0 || sx >= int(p.width)))
            continue;
        uint from = pos - uint(offset.y) * p.width - uint(dx);
        device const packed_float3 *state =
            (cycle ^ ((earlier >> i) & 1u)) != 0u ? b : a;
        float3 residue = float3(state[from]);
        uint3 row = uint3(min(abs(residue) * 255.0f + 0.5f, 255.0f));
        uint coeff = i * 256u;
        incoming += residue * float3(weights[coeff + row.x],
                                    weights[coeff + row.y],
                                    weights[coeff + row.z]);
    }
    return incoming;
}
#endif

static float3
lso2_float32_candidate(float3 source, float3 incoming,
                     constant Lso2Float32Params &p)
{
#if defined(SIXEL_RGBF32_LOOKUP_CONFIG)
#pragma clang fp contract(off)
#endif
    float3 value = source + incoming;
    // Signed chroma has the same unit span as lightness.
    uint clamp_policy = p.clamp_policy & 3u;
#if defined(SIXEL_OKLAB_WORKSPACE) && !defined(SIXEL_RGBF32_TILE_LOOKUP)
    const float3 minimum(0.0f, -0.5f, -0.5f);
    const float3 maximum(1.0f, 0.5f, 0.5f);
#elif !defined(LSO2_FP32_LOOKUP_PROGRAM) || defined(SIXEL_RGBF32_TILE_LOOKUP)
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

/* Accel: DITHER-LSO2 metal-fp32 */
kernel void
sixel_gpu_palette_rgbf32_lso2(
    device const packed_float3 *source [[buffer(0)]],
    constant packed_float3 *palette [[buffer(1)]],
    device packed_float3 *a [[buffer(2)]],
    device packed_float3 *b [[buffer(3)]],
    device uchar *indexes [[buffer(4)]],
    constant uchar *phase [[buffer(5)]],
#if defined(SIXEL_RGBF32_TILE_LOOKUP) || defined(LSO2_FP32_CELL_LOOKUP)
    constant uint2 *positions [[buffer(6)]],
#else
    constant uint *positions [[buffer(6)]],
#endif
    constant Lso2Float32Params &p [[buffer(7)]],
    device atomic_uint *invalid [[buffer(8)]],
    constant float *weights [[buffer(9)]],
    LSO2_FP32_LOOKUP_BUFFER
    device packed_float3 *queries [[buffer(14)]],
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    uint lane [[thread_position_in_grid]],
    uint group [[simdgroup_index_in_threadgroup]],
    uint simd [[thread_index_in_simdgroup]])
#else
    uint lane [[thread_position_in_grid]])
#endif
{
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    threadgroup uchar candidates[4][256];
#endif
    bool initialize = p.step == 8u;
    uint x;
    uint y;
#if defined(SIXEL_RGBF32_TILE_LOOKUP) || defined(LSO2_FP32_CELL_LOOKUP)
    uint earlier = 0U;
#endif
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
        uint entry = (p.step % 4u) * 1024u + lane % 1024u;
#if defined(SIXEL_RGBF32_TILE_LOOKUP) || defined(LSO2_FP32_CELL_LOOKUP)
        uint packed = p.serpentine != 0U ? positions[entry].y
                                        : positions[entry].x;
        uint position = packed & 4095U;
        earlier = packed >> 12U;
#else
        uint position = positions[entry];
#endif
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
#if defined(SIXEL_RGBF32_LOOKUP_CONFIG)
        // Avoid six bounds checks when the entire stencil fits.
        if (x >= 4u && x + 4u < p.width && y >= 4u)
            incoming = lso2_float32_incoming<true>(a, b, weights, x, y,
                                                  pos, earlier, cycle, p);
        else
            incoming = lso2_float32_incoming<false>(a, b, weights, x, y,
                                                   pos, earlier, cycle, p);
#else
#pragma clang loop unroll(full)
        for (uint i = 0; i < 6u; ++i) {
            int sy = int(y) - lso2_float32_offsets[i].y;
            int direction = (p.serpentine != 0 && (sy & 1)) ? -1 : 1;
            int sx = int(x) - direction * lso2_float32_offsets[i].x;
            if (sy < 0 || sx < 0 || sx >= int(p.width)) continue;
            uint sender = uint(sy) * p.width + uint(sx);
#if defined(SIXEL_RGBF32_TILE_LOOKUP) || defined(LSO2_FP32_CELL_LOOKUP)
            uint version = cycle ^ ((earlier >> i) & 1U);
#else
            uint bucket = phase[(uint(sy) & 63u) * 64u + (uint(sx) & 63u)];
            uint version = (cycle + uint(bucket < p.step % 4u)) & 1u;
#endif
            float3 error = version == 0 ? float3(a[sender]) : float3(b[sender]);
            // Only coefficient row selection uses normalized byte units.
            uint3 row = uint3(clamp(floor(abs(error) * 255.0f + 0.5f),
                                    0.0f, 255.0f));
            incoming += error * float3(weights[8u * row.x + i],
                                       weights[8u * row.y + i],
                                       weights[8u * row.z + i]);
        }
#endif
    }
    float3 query = float3(INFINITY);
    if (active) {
#if defined(SIXEL_RGBF32_TILE_LOOKUP) || defined(LSO2_FP32_CELL_LOOKUP)
        float3 src = pos < p.source_tail ? float3(source[pos])
                                       : float3(tail[pos - p.source_tail]);
#else
        float3 src = float3(source[pos]);
#endif
        query = initialize ? src : lso2_float32_candidate(src, incoming, p);
        if (!all(isfinite(query))) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
            query = float3(0.0f);
        }
    }
    uint index = LSO2_FP32_NEAREST(query);
    if (!active) return;
    if (index == p.colors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        index = 0u;
    }
    if (initialize) {
        a[pos] = packed_float3(query - float3(palette[index]));
        return;
    }
    if (cycle == 0u) {
        b[pos] = packed_float3(query - float3(palette[index]));
    } else {
        // Retained comparisons consume the same corrected query as lookup.
        if (p.capture_query != 0u)
            queries[pos] = packed_float3(query);
        // No phase reads residuals produced by the final dispatch.
        if (p.step != 7u)
        {
            a[pos] = packed_float3(query - float3(palette[index]));
        }
#if defined(LSO2_FP32_CELL_LOOKUP)
        device uchar *out = pos < p.index_tail ? indexes + pos
            : index_tail + (pos - p.index_tail);
        *out = uchar(index);
#else
        indexes[pos] = uchar(index);
#endif
    }
}
