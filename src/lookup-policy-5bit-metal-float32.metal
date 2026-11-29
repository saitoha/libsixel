/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

constant uint dense5_side = 32U;
constant uint dense5_parent_side = 8U;
constant uint dense5_overflow = 0U;
constant uint dense5_repair_limit = 4096U;

struct Dense5Parent {
    uint count;
    uchar index[256];
};

struct Dense5Cell {
    uint4 first, rest;
};

struct Dense5Params {
    uint count, colors, input_tail, bounded_palette;
    uint output_tail, fine_grid;
};

static uint3 dense5_coordinates(uint cell, uint side)
{
    return uint3(cell / (side * side), (cell / side) % side, cell % side);
}

static uint dense5_address(float3 q, uint side)
{
    uint3 cell = min(uint3(q * float(side)), side - 1U);
    return (cell.x * side + cell.y) * side + cell.z;
}

static float dense5_squared(float3 gap)
{
    return (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
}

/* The squared-distance difference relative to the seed is affine.
 * Its largest change from the cell center is the diameter times the
 * L1 distance between the two palette entries. Round the bound outward
 * to cover both FP32 distances and subnormal flush-to-zero. */
static bool dense5_may_win(float3 p, float d, float3 seed,
    float best, float diameter)
{
    float3 gap = abs(p - seed);
    float error = max(d, best) * 0x1p-15f + 0x1p-112f;
    return d - best <= diameter * (gap.x + gap.y + gap.z) + error;
}

/* Accel: LOOKUP-5BIT metal-fp32 */
kernel void dense5_fp32_parents(
    constant packed_float3 *palette [[buffer(0)]],
    device Dense5Parent *parents [[buffer(1)]],
    constant uint &colors [[buffer(3)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= 512U) return;
    uint3 xyz = dense5_coordinates(gid, dense5_parent_side);
    float3 center = (float3(xyz) + 0.5f) * 0.125f;
    float best = INFINITY;
    float3 seed = float3(0.0f);
    for (uint c = 0; c < colors; ++c) {
        float3 p = float3(palette[c]);
        float d = dense5_squared(center - p);
        if (d < best) {
            best = d;
            seed = p;
        }
    }
    uint count = 0;
    for (uint c = 0; c < colors; ++c) {
        float3 p = float3(palette[c]);
        float d = dense5_squared(center - p);
        if (dense5_may_win(p, d, seed, best, 0.125f)) {
            parents[gid].index[count++] = uchar(c);
        }
    }
    parents[gid].count = count;
}

/* Accel: LOOKUP-5BIT metal-fp32 */
kernel void dense5_fp32_cells(
    constant packed_float3 *palette [[buffer(0)]],
    device const Dense5Parent *parents [[buffer(1)]],
    device Dense5Cell *cells [[buffer(2)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= dense5_side * dense5_side * dense5_side) return;
    uint3 xyz = dense5_coordinates(gid, dense5_side);
    uint3 parent_xyz = xyz / (dense5_side / dense5_parent_side);
    uint parent = (parent_xyz.x * 8U + parent_xyz.y) * 8U + parent_xyz.z;
    uint n = parents[parent].count;
    if (n <= 3U) {
        /* A short parent list is already cheap to evaluate. */
        uint word = n;
        for (uint i = 1U; i <= n; ++i)
            word |= uint(parents[parent].index[i - 1U]) << (8U * i);
        cells[gid].first.x = word;
        return;
    }
    const float diameter = 1.0f / float(dense5_side);
    float3 center = (float3(xyz) + 0.5f) * diameter;
    float best = INFINITY;
    float3 seed = float3(0.0f);
    for (uint i = 0; i < n; ++i) {
        uint c = parents[parent].index[i];
        float3 p = float3(palette[c]);
        float d = dense5_squared(center - p);
        if (d < best) {
            best = d;
            seed = p;
        }
    }
    uint count = 0;
    uint packed[8] = {};
    for (uint i = 0; i < n; ++i) {
        uint c = parents[parent].index[i];
        float3 p = float3(palette[c]);
        float d = dense5_squared(center - p);
        if (dense5_may_win(p, d, seed, best, diameter)) {
            if (++count == 32U) {
                cells[gid].first.x = 0U;
                return;
            }
            packed[count >> 2U] |= c << (8U * (count & 3U));
        }
    }
    packed[0] |= count;
    cells[gid].first = uint4(packed[0], packed[1], packed[2], packed[3]);
    if (count >= 16U)
        cells[gid].rest = uint4(packed[4], packed[5], packed[6], packed[7]);
}

/* Accel: LOOKUP-5BIT metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_5bit(
    constant packed_float3 *palette [[buffer(0)]],
    device const Dense5Parent *parents [[buffer(1)]],
    device const Dense5Cell *cells [[buffer(2)]],
    constant Dense5Params &params [[buffer(3)]],
    device const packed_float3 *pixels [[buffer(4)]],
    device const packed_float3 *tail [[buffer(5)]],
    device uchar *indexes [[buffer(6)]],
    device atomic_uint *repair_count [[buffer(7)]],
    device uint *repairs [[buffer(8)]],
    device uchar *indexes_tail [[buffer(9)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= params.count) return;
    device uchar *out = gid < params.output_tail ? indexes + gid
        : indexes_tail + (gid - params.output_tail);
    float3 q = gid < params.input_tail ? float3(pixels[gid])
                                      : float3(tail[gid - params.input_tail]);
    if (!all(isfinite(q))) {
        *out = 0U;
        return;
    }
    bool grid = params.bounded_palette != 0U &&
        all(q >= 0.0f) && all(q <= 1.0f);
    uint cell = grid ? dense5_address(q, dense5_side) : 0U;
    uint first = grid && params.fine_grid ? cells[cell].first.x : 0U;
    uint count = first & 255U;
    if (count == 1U) {
        *out = uchar(first >> 8U);
        return;
    }

    uint index = 0;
    float minimum = INFINITY, second = INFINITY;
    if (count != 0U) {
        device const uchar *list = (device const uchar *)(cells + cell) + 1U;
        for (uint i = 0; i < count; ++i) {
            uint c = list[i];
            float d = dense5_squared(q - float3(palette[c]));
            bool better = d < minimum;
            second = min(second, better ? minimum : d);
            minimum = better ? d : minimum;
            index = better ? c : index;
        }
    } else {
        uint parent = grid ? dense5_address(q, dense5_parent_side) : 0U;
        count = grid ? parents[parent].count : dense5_overflow;
        bool parent_list = count != dense5_overflow;
        if (!parent_list) count = params.colors;
        for (uint i = 0; i < count; ++i) {
            uint c = parent_list ? uint(parents[parent].index[i]) : i;
            float d = dense5_squared(q - float3(palette[c]));
            bool better = d < minimum;
            second = min(second, better ? minimum : d);
            minimum = better ? d : minimum;
            index = better ? c : index;
        }
    }
    *out = uchar(index);
    if (isfinite(minimum) && (count == 1U ||
            (isfinite(second) &&
             second - minimum > second * 0x1p-19f + 0x1p-118f))) return;
    uint slot = atomic_fetch_add_explicit(repair_count, 1u,
                                          memory_order_relaxed);
    if (slot < dense5_repair_limit) repairs[slot] = gid;
}
