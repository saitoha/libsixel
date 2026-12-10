// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct FsFloat32Params {
    uint width, height, colors, serpentine;
    uint step, tiles_x, clamp_policy, source_tail;
    float margin, deadzone_squared;
    uint index_tail, original_count, exact_limit, capture_query;
};

constant int2 fs_float32_offsets[] = {
    { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 }
};
constant float fs_float32_weights[] = {
    7.0f / 16.0f, 3.0f / 16.0f, 5.0f / 16.0f, 1.0f / 16.0f
};

#if defined(SIXEL_RGBF32_TILE_LOOKUP) || defined(FS_FP32_CELL_LOOKUP)
#define FS_FP32_PACKED_RESIDUALS 1
#endif

#if defined(SIXEL_RGBF32_TILE_LOOKUP)
#define FS_FP32_LOOKUP_BUFFER device const packed_float3 *tail [[buffer(9)]],
#define FS_FP32_NEAREST(q) \
    lookup_rgbf32_tile_nearest(q, palette, p.colors, candidates[group], simd)
#else
#if defined(FS_FP32_LOOKUP_PROGRAM)
#if defined(FS_FP32_CELL_LOOKUP)
#if defined(SIXEL_RGBF32_LOOKUP_CONFIG)
#define FS_FP32_CONFIG constant uchar *configuration [[buffer(12)]],
#else
#define FS_FP32_CONFIG
#endif
#define FS_FP32_LOOKUP_BUFFER \
    device const uchar *workspace [[buffer(9)]], \
    device const packed_float3 *tail [[buffer(10)]], \
    device uchar *index_tail [[buffer(11)]], FS_FP32_CONFIG
#else
#define FS_FP32_LOOKUP_BUFFER device const uchar *workspace [[buffer(9)]],
#endif
#if defined(SIXEL_FHEDT_OKLAB_DELTA)
#define FS_FP32_NEAREST(q) \
    lookup_rgbf32_certified(q, palette, p.colors, workspace, 0.0f)
#elif defined(SIXEL_RGBF32_LOOKUP_CONFIG)
#define FS_FP32_NEAREST(q) \
    lookup_rgbf32(q, palette, p.colors, workspace, configuration)
#else
#define FS_FP32_NEAREST(q) lookup_rgbf32(q, palette, p.colors, workspace)
#endif
#else
#define FS_FP32_LOOKUP_BUFFER
#define FS_FP32_NEAREST(q) fs_float32_nearest(q, palette, p.colors)
static uint
fs_float32_nearest(float3 query, constant packed_float3 *palette, uint colors)
{
    uint index = colors;
    float best = INFINITY;
    for (uint i = 0; i < colors; ++i) {
        float3 gap = query - float3(palette[i]);
        float distance = dot(gap, gap);
        if (distance < best) {
            best = distance;
            index = i;
        }
    }
    return index;
}

#endif
#endif

static float3
fs_float32_candidate(float3 source, float3 incoming,
                     constant FsFloat32Params &p)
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
#elif !defined(FS_FP32_LOOKUP_PROGRAM) || defined(SIXEL_RGBF32_TILE_LOOKUP)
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
    // The common in-bounds path keeps the correction at unit scale.
    if (all(value >= lo) && all(value <= hi)) return value;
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

#if defined(FS_FP32_PACKED_RESIDUALS)
template <bool Interior>
static float3
fs_float32_incoming(device const packed_float3 *a,
    device const packed_float3 *b, device const packed_float3 *queries,
    device const uchar *indexes, constant packed_float3 *palette,
    uint x, uint y, uint earlier, uint cycle, constant FsFloat32Params &p)
{
    int direction = p.serpentine && (y & 1u) ? -1 : 1;
    int above = p.serpentine ? -direction : direction;
    uint pos = y * p.width + x;
    float3 incoming(0.0f);
#pragma clang loop unroll(full)
    for (uint i = 0u; i < 4u; ++i) {
        int2 offset = fs_float32_offsets[i];
        int dx = offset.x * (offset.y == 0 ? direction : above);
        int sx = int(x) - dx;
        if (!Interior && (y < uint(offset.y) || sx < 0 || sx >= int(p.width)))
            continue;
        uint sender = pos - uint(offset.y) * p.width - uint(dx);
        uint version = cycle ^ ((earlier >> i) & 1u);
        float3 error;
        if (version != 0u)
            error = float3(b[sender]);
        else if (cycle != 0u && p.capture_query)
            error = float3(queries[sender]) - float3(palette[indexes[sender]]);
        else
            error = float3(a[sender]);
        incoming += error * fs_float32_weights[i];
    }
    return incoming;
}
#endif

/* Accel: DITHER-FS metal-fp32 */
kernel void
sixel_gpu_palette_rgbf32_fs(
    device const packed_float3 *source [[buffer(0)]],
    constant packed_float3 *palette [[buffer(1)]],
#if defined(FS_FP32_PACKED_RESIDUALS)
    device packed_float3 *a [[buffer(2)]],
    device packed_float3 *b [[buffer(3)]],
#else
    device float4 *a [[buffer(2)]],
    device float4 *b [[buffer(3)]],
#endif
    device uchar *indexes [[buffer(4)]],
    constant uchar *phase [[buffer(5)]],
#if defined(FS_FP32_PACKED_RESIDUALS)
    constant uint2 *positions [[buffer(6)]],
#else
    constant uint *positions [[buffer(6)]],
#endif
    constant FsFloat32Params &p [[buffer(7)]],
    device atomic_uint *invalid [[buffer(8)]],
    FS_FP32_LOOKUP_BUFFER
    device packed_float3 *queries [[buffer(13)]],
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
    if (p.colors == 0u ||
        (p.exact_limit != 0u && p.original_count <= p.exact_limit))
        return;
    bool initialize = p.step == 8u;
    uint x;
    uint y;
#if defined(FS_FP32_PACKED_RESIDUALS)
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
#if defined(FS_FP32_PACKED_RESIDUALS)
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
    float3 incoming = float3(0.0f);
    if (active && !initialize) {
#if defined(FS_FP32_PACKED_RESIDUALS)
        if (x > 0u && x + 1u < p.width && y > 0u)
            incoming = fs_float32_incoming<true>(a, b, queries, indexes,
                palette, x, y, earlier, cycle, p);
        else
            incoming = fs_float32_incoming<false>(a, b, queries, indexes,
                palette, x, y, earlier, cycle, p);
#else
#pragma clang loop unroll(full)
        for (uint i = 0; i < 4u; ++i) {
            int sy = int(y) - fs_float32_offsets[i].y;
            int direction = (p.serpentine != 0 && (sy & 1)) ? -1 : 1;
            int sx = int(x) - direction * fs_float32_offsets[i].x;
            if (sy < 0 || sx < 0 || sx >= int(p.width)) continue;
            uint sender = uint(sy) * p.width + uint(sx);
            uint bucket = phase[(uint(sy) & 63u) * 64u + (uint(sx) & 63u)];
            uint version = (cycle + uint(bucket < p.step % 4u)) & 1u;
            float3 error = version == 0 ? a[sender].xyz : b[sender].xyz;
            incoming += error * fs_float32_weights[i];
        }
#endif
    }
    uint pos = y * p.width + x;
    float3 query = float3(INFINITY);
    if (active) {
#if defined(FS_FP32_PACKED_RESIDUALS) && defined(FS_FP32_LOOKUP_PROGRAM)
        float3 src = pos < p.source_tail ? float3(source[pos])
                                       : float3(tail[pos - p.source_tail]);
#else
        float3 src = float3(source[pos]);
#endif
        query = initialize ? src : fs_float32_candidate(src, incoming, p);
        if (!all(isfinite(query))) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
            query = float3(0.0f);
        }
    }
    uint index = FS_FP32_NEAREST(query);
    if (!active) return;
    if (index >= p.colors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        index = 0u;
    }
    if (!initialize && cycle != 0u && p.capture_query)
        queries[pos] = query;
    float3 residual = query - float3(palette[index]);
#if defined(FS_FP32_PACKED_RESIDUALS)
    // The final pass only needs the index. No later phase reads its carry.
    if (p.step != 7u) {
        if (!initialize && cycle == 0u) b[pos] = residual;
        // The second cycle's output query and index also contain the exact
        // operands of the outgoing carry when retained comparison is active.
        else if (initialize || !p.capture_query) a[pos] = residual;
    }
    if (!initialize && cycle != 0u) {
#if defined(FS_FP32_CELL_LOOKUP) && defined(FS_FP32_LOOKUP_PROGRAM)
        if (pos >= p.index_tail) {
            index_tail[pos - p.index_tail] = uchar(index);
        } else
#endif
        {
            indexes[pos] = uchar(index);
        }
    }
#else
    if (initialize) {
        a[pos] = float4(residual, 0.0f);
        return;
    }
    if (cycle == 0u) {
        b[pos] = float4(residual, 0.0f);
    } else {
        a[pos] = float4(residual, 0.0f);
        indexes[pos] = uchar(index);
    }
#endif
}
