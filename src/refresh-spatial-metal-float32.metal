/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct SpatialActivityParams {
    uint width, height, columns, rows, space;
};

static float3 activity_gamma(float3 p, uint space)
{
    if (space == 0u) return p;  // Encoded sRGB.
    float3 rgb;
    if (space == 2u) {
        float3 lms(
            (p.x + 0.3963377774f * p.y) + 0.2158037573f * p.z,
            (p.x - 0.1055613458f * p.y) - 0.0638541728f * p.z,
            (p.x - 0.0894841775f * p.y) - 1.2914855480f * p.z);
        lms = (lms * lms) * lms;
        rgb = float3(
            dot(lms, float3(4.0767416621f, -3.3077115913f, 0.2309699292f)),
            dot(lms, float3(-1.2684380046f, 2.6097574011f, -0.3413193965f)),
            dot(lms, float3(-0.0041960863f, -0.7034186147f, 1.7076147010f)));
    } else {
        rgb = native_work_to_linear(p, space);
    }
    float3 a = abs(rgb);
    return copysign(select(
        1.055f * powr(a, float3(1.0f / 2.4f)) - 0.055f,
        12.92f * a, a <= 0.0031308f), rgb);
}

/* Accel: REFRESH-ACTIVITY metal-fp32 */
kernel void spatial_activity_luma(
    device const packed_float3 *source [[buffer(0)]],
    device uchar *luma [[buffer(1)]],
    constant SpatialActivityParams &p [[buffer(4)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.width * p.height) return;
    float3 q = activity_gamma(float3(source[gid]), p.space);
    // The activity operator uses rounded output codes. Preserve the low
    // rounding bits at half codes rather than using float(x * 255 + 0.5).
    q = select(float3(0.0f), min(q, 1.0f), q > 0.0f);
    float3 scaled = q * 255.0f;
    float3 error = fma(q, float3(255.0f), -scaled);
    float3 lower = floor(scaled);
    float3 fraction = scaled - lower;
    uint3 code = uint3(lower) + uint3((fraction > 0.5f) |
        ((fraction == 0.5f) & (error >= 0.0f)));
    luma[gid] = uchar(
        (54u * code.x + 183u * code.y + 19u * code.z + 128u) >> 8u);
}

/* Accel: REFRESH-ACTIVITY metal-fp32 */
kernel void spatial_activity_coarse(
    device const uchar *luma [[buffer(1)]],
    device uchar *coarse [[buffer(2)]],
    constant SpatialActivityParams &p [[buffer(4)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.columns * p.rows) return;
    uint x0 = (gid % p.columns) * 4u, y0 = (gid / p.columns) * 4u;
    uint x1 = min(x0 + 4u, p.width), y1 = min(y0 + 4u, p.height);
    uint sum = 0u;
    for (uint y = y0; y < y1; ++y) {
        uint a = (y - uint(y > 0u)) * p.width;
        uint b = min(y + 1u, p.height - 1u) * p.width;
        uint r = y * p.width;
        for (uint x = x0; x < x1; ++x) {
            uint left = x - uint(x > 0u), right = min(x + 1u, p.width - 1u);
            int dx = int(luma[a + right]) + 2 * int(luma[r + right]) +
                int(luma[b + right]) - int(luma[a + left]) -
                2 * int(luma[r + left]) - int(luma[b + left]);
            int dy = int(luma[a + left]) + 2 * int(luma[a + x]) +
                int(luma[a + right]) - int(luma[b + left]) -
                2 * int(luma[b + x]) - int(luma[b + right]);
            sum += uint(abs(dx) + abs(dy) + 4) / 8u;
        }
    }
    uint count = (x1 - x0) * (y1 - y0);
    coarse[gid] = uchar((sum + count / 2u) / count);
}

/* Accel: REFRESH-ACTIVITY metal-fp32 */
kernel void spatial_activity_blur(
    device const uchar *source [[buffer(2)]],
    device uchar *dest [[buffer(3)]],
    constant SpatialActivityParams &p [[buffer(4)]],
    constant uint &vertical [[buffer(5)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.columns * p.rows) return;
    int x = int(gid % p.columns), y = int(gid / p.columns);
    int position = vertical ? y : x;
    int maximum = int(vertical ? p.rows : p.columns) - 1;
    uint stride = vertical ? p.columns : 1u;
    uint base = vertical ? uint(x) : uint(y) * p.columns;
    uint sum = 0u;
    for (int tap = -4; tap <= 4; ++tap)
        sum += source[base + uint(clamp(position + tap, 0, maximum)) * stride];
    dest[gid] = uchar((sum + 4u) / 9u);
}

/* Accel: REFRESH-ACTIVITY metal-fp32 */
kernel void spatial_activity_pack(
    device const uchar *coarse [[buffer(2)]],
    device atomic_uint *activity [[buffer(6)]],
    constant SpatialActivityParams &p [[buffer(4)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= 4096u) return;
    uint x = gid & 63u, y = gid >> 6u;
    uint x0 = x * p.columns / 64u, y0 = y * p.rows / 64u;
    uint x1 = max(x0 + 1u, (x + 1u) * p.columns / 64u);
    uint y1 = max(y0 + 1u, (y + 1u) * p.rows / 64u);
    uchar minimum = 255u;
    for (uint j = y0; j < y1; ++j)
        for (uint i = x0; i < x1; ++i)
            minimum = min(minimum, coarse[j * p.columns + i]);
    if (minimum >= 8u)
        atomic_fetch_or_explicit(activity + (gid >> 5u),
            1u << (gid & 31u), memory_order_relaxed);
}
