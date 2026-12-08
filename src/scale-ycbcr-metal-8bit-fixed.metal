#include <metal_stdlib>
using namespace metal;

constant bool four_taps [[function_constant(0)]];
constant bool apply_transfer [[function_constant(1)]];

struct axis_filter { int pos, count, weight[16]; };
struct parameters {
    uint sw, sh, dw, dh;
    float ys, cs, offset, rscale, bscale, gu, gv;
    uint linear_steps, encode_steps;
    float linear_limit;
    int linear_dense;
};

/* Preserve the horizontal 19-bit and final 16-bit rounding boundaries.
 * Sampling texture hardware would use a different filter and precision. */
static uint plane_value(device const uchar *source, uint stride,
    device const axis_filter &h, device const axis_filter &v)
{
    uint total, horizontal;
    int i, j;
    total = 16384;
    #pragma unroll
    for (j = 0; j < (four_taps ? 4 : v.count); ++j) {
        if (j >= v.count) continue;
        horizontal = 0;
        #pragma unroll
        for (i = 0; i < (four_taps ? 4 : h.count); ++i) {
            horizontal += source[uint(v.pos + j) * stride +
                uint(h.pos + i)] * uint(h.weight[i]);
        }
        total += (horizontal >> 3) * uint(v.weight[j]);
    }
    return min(total >> 15, 65535u);
}

static uchar pack(float x)
{
    return uchar(clamp(x * 255.0f + 0.5f, 0.0f, 255.0f));
}

/* Match the CPU's two interpolated tables and byte rounding. The first
 * table includes tone and super-white signals. Clip only its light output;
 * a negative exposure can bring signal excursions back below white. */
static uchar transfer_pack(float x, device const float *linear,
    device const float *encode, constant parameters &p)
{
    float position, fraction;
    uint low;
    if (!(x > 0)) return 0;
    position = p.linear_dense ?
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
    return uchar(encode[low] + fraction * (encode[low + 1] - encode[low]) +
        0.5f);
}

/* Accel: SCALE-YCBCR-RGB8 metal */
kernel void scale_rgb(device const uchar *input [[buffer(0)]],
    device uchar *rgb [[buffer(1)]],
    device const axis_filter *filters [[buffer(2)]],
    constant parameters &p [[buffer(3)]],
    device const float *linear [[buffer(4)]],
    device const float *encode [[buffer(5)]],
    uint index [[thread_position_in_grid]])
{
    uint x, y, luma_size, chroma_size, yy, uu, vv, pixels;
    float yf, cb, cr, r, g, b;
    pixels = p.dw * p.dh;
    if (index >= pixels) return;
    x = index % p.dw;
    y = index / p.dw;
    luma_size = p.sw * p.sh;
    chroma_size = luma_size / 4;
    /* The equal-size luma filter is the identity before widening to 16 bit. */
    yy = p.sw == p.dw && p.sh == p.dh ? uint(input[index]) << 8 :
        plane_value(input, p.sw, filters[x], filters[2 * p.dw + y]);
    uu = plane_value(input + luma_size, p.sw / 2,
        filters[p.dw + x], filters[2 * p.dw + p.dh + y]);
    vv = plane_value(input + luma_size + chroma_size, p.sw / 2,
        filters[p.dw + x], filters[2 * p.dw + p.dh + y]);
    yf = (float(yy) - p.offset) * p.ys;
    cb = (float(uu) - 32768.0f) * p.cs;
    cr = (float(vv) - 32768.0f) * p.cs;
    r = yf + p.rscale * cr;
    g = yf - p.gu * cb - p.gv * cr;
    b = yf + p.bscale * cb;
    rgb[3 * index] = apply_transfer ? transfer_pack(r, linear, encode, p) :
        pack(r);
    rgb[3 * index + 1] = apply_transfer ? transfer_pack(g, linear, encode, p) :
        pack(g);
    rgb[3 * index + 2] = apply_transfer ? transfer_pack(b, linear, encode, p) :
        pack(b);
}
