#version 450
/* Standalone fixed-point scaler.
 * vulkan-stages: ycbcr_rgb8_fixed
 */
/* Integer storage avoids optional 8-bit shader/storage extensions. */
layout(local_size_x = 64) in;
layout(set=0,binding=0,std430) readonly buffer Input { uint input_words[]; };
layout(set=0,binding=1,std430) writeonly buffer Output { uint rgb[]; };
struct Axis { int pos, count, weight[16]; };
layout(set=0,binding=2,std430) readonly buffer Filters { Axis filters[]; };
layout(set=0,binding=3,std430) readonly buffer Linear { float linear[]; };
layout(set=0,binding=4,std430) readonly buffer Encode { float encode[]; };
layout(push_constant) uniform Parameters {
    uint sw, sh, dw, dh;
    float ys, cs, offset, rscale, bscale, gu, gv;
    uint linear_steps, encode_steps;
    float linear_limit;
    int linear_dense, use_transfer, nv12;
    uint first, end;
} p;

uint sample_byte(uint offset)
{
    return (input_words[offset / 4] >> ((offset % 4) * 8)) & 255u;
}

/* Match host/Metal integer filter rounding, without texture interpolation. */
uint plane_value(uint base, uint stride, uint step, Axis h, Axis v)
{
    uint total = 16384u;
    for (int j = 0; j < v.count; ++j) {
        uint horizontal = 0;
        for (int i = 0; i < h.count; ++i)
            horizontal += sample_byte(base + uint(v.pos + j) * stride +
                uint(h.pos + i) * step) * uint(h.weight[i]);
        total += (horizontal >> 3) * uint(v.weight[j]);
    }
    return min(total >> 15, 65535u);
}

uint pack(float x)
{
    return uint(clamp(x * 255.0 + 0.5, 0.0, 255.0));
}

uint transfer_pack(float x)
{
    precise float position, fraction;
    uint low;
    if (!(x > 0)) return 0;
    position = p.linear_dense != 0 ?
        sqrt(sqrt(min(x, p.linear_limit) / p.linear_limit)) * p.linear_steps :
        min(x, p.linear_limit) * (float(p.linear_steps) / p.linear_limit);
    low = min(uint(position), p.linear_steps - 1);
    fraction = position - low;
    x = linear[low] + fraction * (linear[low + 1] - linear[low]);
    if (!(x > 0)) return 0;
    if (x >= 1) return 255;
    position = x * p.encode_steps;
    low = min(uint(position), p.encode_steps - 1);
    fraction = position - low;
    return uint(encode[low] + fraction * (encode[low + 1] - encode[low]) +
        0.5);
}

uint pixel_rgb(uint index)
{
    uint x = index % p.dw, y = index / p.dw;
    uint luma = p.sw * p.sh, chroma = luma / 4;
    /* NV12 keeps CbCr interleaved in rows of SW bytes; planar input has
     * separate Cb and Cr planes of SW/2 bytes per row. */
    uint cstride = p.nv12 != 0 ? p.sw : p.sw / 2;
    uint cstep = p.nv12 != 0 ? 2u : 1u;
    uint yy = plane_value(0, p.sw, 1u, filters[x], filters[2 * p.dw + y]);
    uint uu = plane_value(luma, cstride, cstep,
        filters[p.dw + x], filters[2 * p.dw + p.dh + y]);
    uint vv = plane_value(p.nv12 != 0 ? luma + 1u : luma + chroma, cstride,
        cstep, filters[p.dw + x], filters[2 * p.dw + p.dh + y]);
    precise float yf = (float(yy) - p.offset) * p.ys;
    precise float cb = (float(uu) - 32768.0) * p.cs;
    precise float cr = (float(vv) - 32768.0) * p.cs;
    precise float r = yf + p.rscale * cr;
    precise float g = yf - p.gu * cb - p.gv * cr;
    precise float b = yf + p.bscale * cb;
    uint rr = p.use_transfer != 0 ? transfer_pack(r) : pack(r);
    uint gg = p.use_transfer != 0 ? transfer_pack(g) : pack(g);
    uint bb = p.use_transfer != 0 ? transfer_pack(b) : pack(b);
    return rr | (gg << 8) | (bb << 16);
}

/* Each invocation writes four row-major pixels as three words of packed
 * RGB, so the host copies the picture without unpacking it. A dispatch
 * covers the quads [first, end) of one band; its grid may wrap into a
 * second dimension, and invocations past the band or the picture stop. */
/* Accel: SCALE-YCBCR-RGB8 vulkan */
void ycbcr_rgb8_fixed()
{
    uint quad = p.first + gl_GlobalInvocationID.y * gl_NumWorkGroups.x * 64u +
        gl_GlobalInvocationID.x;
    uint pixels = p.dw * p.dh, first = quad * 4u;
    uint c0, c1, c2, c3;
    if (quad >= p.end || first >= pixels) return;
    c0 = pixel_rgb(first);
    c1 = first + 1u < pixels ? pixel_rgb(first + 1u) : 0u;
    c2 = first + 2u < pixels ? pixel_rgb(first + 2u) : 0u;
    c3 = first + 3u < pixels ? pixel_rgb(first + 3u) : 0u;
    rgb[quad * 3u] = c0 | (c1 << 24);
    rgb[quad * 3u + 1u] = (c1 >> 8) | (c2 << 16);
    rgb[quad * 3u + 2u] = (c2 >> 16) | (c3 << 8);
}
