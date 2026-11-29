// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct FsFloat32Params {
    uint width, height, colors, serpentine;
    uint step, tiles_x, clamp_policy;
    float margin, deadzone_squared;
};

constant int2 fs_float32_offsets[] = {
    { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 }
};
constant float fs_float32_weights[] = {
    7.0f / 16.0f, 3.0f / 16.0f, 5.0f / 16.0f, 1.0f / 16.0f
};

#if defined(FS_FP32_LOOKUP_PROGRAM)
#define FS_FP32_LOOKUP_BUFFER device const uchar *workspace [[buffer(9)]],
#define FS_FP32_NEAREST(q) lookup_rgbf32(q, palette, p.colors, workspace)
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

static float3
fs_float32_candidate(float3 source, float3 incoming,
                     constant FsFloat32Params &p)
{
    if (dot(incoming, incoming) < p.deadzone_squared) {
        return source;
    }
    float3 value = source + incoming;
    if (p.clamp_policy == 3u) {
        return value;
    }
    float3 lo = min(source, 0.0f);
    float3 hi = max(source, 1.0f);
    if (p.clamp_policy == 2u) {
        return clamp(value, lo, hi);
    }
    lo -= p.margin;
    hi += p.margin;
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

/* Accel: DITHER-FS metal-fp32 */
kernel void
sixel_gpu_palette_rgbf32_fs(
    device const packed_float3 *source [[buffer(0)]],
    constant packed_float3 *palette [[buffer(1)]],
    device float4 *a [[buffer(2)]],
    device float4 *b [[buffer(3)]],
    device uchar *indexes [[buffer(4)]],
    constant uchar *phase [[buffer(5)]],
    constant uint *positions [[buffer(6)]],
    constant FsFloat32Params &p [[buffer(7)]],
    device atomic_uint *invalid [[buffer(8)]],
    FS_FP32_LOOKUP_BUFFER
    uint lane [[thread_position_in_grid]])
{
    if (p.step == 8u) {
        if (lane >= p.width * p.height) return;
        float3 query = float3(source[lane]);
        if (!all(isfinite(query))) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
            query = float3(0.0f);
        }
        uint index = FS_FP32_NEAREST(query);
        if (index == p.colors) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
            index = 0u;
        }
        a[lane] = float4(query - float3(palette[index]), 0.0f);
        return;
    }

    uint tile = lane / 1024u;
    uint position = positions[(p.step % 4u) * 1024u + lane % 1024u];
    uint x = (tile % p.tiles_x) * 64u + position % 64u;
    uint y = (tile / p.tiles_x) * 64u + position / 64u;
    if (x >= p.width || y >= p.height) return;

    // Each phase reads the old residuals for its own phase and the new
    // ones of earlier phases. No thread reads a same-dispatch write.
    uint cycle = p.step / 4u;
    float3 incoming = float3(0.0f);
    for (uint i = 0; i < 4u; ++i) {
        int sy = int(y) - fs_float32_offsets[i].y;
        int direction = (p.serpentine != 0 && (sy & 1)) ? -1 : 1;
        int sx = int(x) - direction * fs_float32_offsets[i].x;
        if (sy < 0 || sx < 0 || sx >= int(p.width)) continue;
        uint sender = uint(sy) * p.width + uint(sx);
        uint bucket = phase[(uint(sy) & 63u) * 64u + (uint(sx) & 63u)];
        uint version = (cycle + uint(bucket < p.step % 4u)) & 1u;
        incoming += (version == 0 ? a[sender].xyz : b[sender].xyz)
                    * fs_float32_weights[i];
    }
    uint pos = y * p.width + x;
    float3 query = fs_float32_candidate(float3(source[pos]), incoming, p);
    if (!all(isfinite(query))) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        query = float3(0.0f);
    }
    uint index = FS_FP32_NEAREST(query);
    if (index == p.colors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        index = 0u;
    }
    if (cycle == 0u) {
        b[pos] = float4(query - float3(palette[index]), 0.0f);
    } else {
        a[pos] = float4(query - float3(palette[index]), 0.0f);
        indexes[pos] = uchar(index);
    }
}
