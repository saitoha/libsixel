/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct chroma_axis { uint pos[2], weight[2]; };
struct parameters {
    uint width, height;
    float ys, cs, offset, rscale, bscale, gu, gv;
    uint steps;
};

/* Match swscale's fixed-point bilinear reconstruction at equal dimensions. */
static uint2 chroma_pair(device const uchar *plane, uint plane_size,
    uint stride, device const chroma_axis &h, device const chroma_axis &v)
{
    uint2 result = uint2(16384u);
    for (uint row = 0; row < 2u; ++row) {
        uint a = v.pos[row] * stride + h.pos[0];
        uint b = v.pos[row] * stride + h.pos[1];
        uint2 first = uint2(plane[a], plane[plane_size + a]);
        uint2 second = uint2(plane[b], plane[plane_size + b]);
        uint2 hsum = first * h.weight[0] + second * h.weight[1];
        result += (hsum >> 3) * v.weight[row];
    }
    return min(result >> 15, uint2(65535u));
}

static float decode(float x, device const float *linear, uint steps)
{
    if (x <= 0.0f) return 0.0f;
    // Eight-bit BT.709 range and matrix coefficients bound the signal below 4.
    float index = x * (float(steps) / 4.0f);
    uint low = min(uint(index), steps - 1u);
    return fma(index - float(low), linear[low + 1] - linear[low], linear[low]);
}

/* Accel: SCALE-YCBCR-RGBF32 metal-fp32 */
kernel void scale_linear_float32(device const uchar *input [[buffer(0)]],
    device packed_float3 *output [[buffer(1)]],
    device const chroma_axis *filters [[buffer(2)]],
    constant parameters &p [[buffer(3)]],
    device const float *linear [[buffer(4)]],
    uint2 at [[thread_position_in_grid]])
{
    if (at.x >= p.width || at.y >= p.height) return;
    uint n = p.width * p.height;
    uint i = at.y * p.width + at.x;
    uint2 uv = chroma_pair(input + n, n / 4u, p.width / 2u,
        filters[at.x], filters[p.width + at.y]);
    float y = (float(uint(input[i]) << 8) - p.offset) * p.ys;
    float cb = (float(uv.x) - 32768.0f) * p.cs;
    float cr = (float(uv.y) - 32768.0f) * p.cs;
    float r = fma(p.rscale, cr, y);
    float g = fma(-p.gv, cr, fma(-p.gu, cb, y));
    float b = fma(p.bscale, cb, y);
    output[i] = packed_float3(decode(r, linear, p.steps),
        decode(g, linear, p.steps), decode(b, linear, p.steps));
}

struct resize_taps {
    int first, count;
    float weights[17];
};

struct resize_params {
    uint sw, cw, width, height;
    uint cb_offset, cr_offset, chroma_step, signed_transfer;
    float offset, scale, matrix[4];
};

static float resize_plane(device const uchar *src, uint stride, uint step,
    device const resize_taps &h, device const resize_taps &v)
{
    float value = 0.0f;
    for (int y = 0; y < v.count; ++y) {
        uint line = (v.first + y) * stride + h.first * step;
        float row = 0.0f;
        for (int x = 0; x < h.count; ++x)
            row += float(src[line + x * step]) * h.weights[x];
        value += row * v.weights[y];
    }
    return value;
}

static float resize_transfer(float signal, device const float *table,
    uint mode)
{
    float x = (mode & 1u) ? abs(signal) : max(signal, 0.0f);
    float position = x * 0.25f;
    if (mode & 2u) position = sqrt(sqrt(position));
    float index = position * 262144.0f;
    uint low = min(uint(index), 262143u);
    float value = fma(index - float(low), table[low + 1] - table[low],
                      table[low]);
    return (mode & 1u) ? copysign(value, signal) : value;
}

/* Accel: SCALE-YCBCR-RGBF32 metal-fp32 */
kernel void resize_linear_float32(device const uchar *src [[buffer(0)]],
    device packed_float3 *dst [[buffer(1)]],
    device const resize_taps *tap [[buffer(2)]],
    constant resize_params &p [[buffer(3)]],
    device const float *table [[buffer(4)]],
    uint2 at [[thread_position_in_grid]])
{
    if (at.x >= p.width || at.y >= p.height) return;
    uint v = 2u * p.width + at.y;
    uint stride = p.cw * p.chroma_step;
    float y = (resize_plane(src, p.sw, 1u, tap[at.x], tap[v]) -
               p.offset) * p.scale;
    float cb = resize_plane(src + p.cb_offset, stride, p.chroma_step,
        tap[p.width + at.x], tap[v + p.height]) - 128.0f;
    float cr = resize_plane(src + p.cr_offset, stride, p.chroma_step,
        tap[p.width + at.x], tap[v + p.height]) - 128.0f;
    float r = y + cr * p.matrix[0];
    float g = y - cb * p.matrix[1] - cr * p.matrix[2];
    float b = y + cb * p.matrix[3];
    dst[at.y * p.width + at.x] = packed_float3(
        resize_transfer(r, table, p.signed_transfer),
        resize_transfer(g, table, p.signed_transfer),
        resize_transfer(b, table, p.signed_transfer));
}
