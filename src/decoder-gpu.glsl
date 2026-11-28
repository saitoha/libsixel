/* SPDX-License-Identifier: MIT */
/* Accel: DECODE-BAND-PARSE vulkan
 * vulkan-stages: decoder_gpu_measure decoder_gpu_parse decoder_gpu_pack
 */
#version 450
#extension GL_EXT_shader_8bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int8 : require

layout(local_size_x = 64) in;
struct DecoderGpuSegment {
    uint start, end, band, seg;
};
layout(std430, set = 0, binding = 0) readonly buffer Body { uint8_t body[]; };
layout(std430, set = 0, binding = 1) readonly buffer Segments {
    DecoderGpuSegment segments[];
};
layout(std430, set = 0, binding = 2) buffer Info { uvec2 info[]; };
layout(std430, set = 0, binding = 3) readonly buffer Params {
    uint count, width, height, bands, initial_color;
} params;
layout(std430, set = 0, binding = 4) buffer Flags { uint flags; };
layout(std430, set = 0, binding = 5) buffer Pixels { uint pixels[]; };
layout(std430, set = 0, binding = 6) writeonly buffer Columns {
    uvec2 columns[];
};

const uint DECODER_GPU_NEEDS_CPU = 1u;
const uint DECODER_GPU_OUTSIDE = 2u;
const uint DECODER_GPU_TRANSPARENT = 4u;

/* Digits from P, as the CPU workers read them; nonzero when the number
 * exceeds the 16-bit limit at which they give up. */
uint
decoder_gpu_number(inout uint p, uint end, out uint value) // codespell:ignore inout
{
    uint d;

    value = 0u;
    while (p < end) {
        d = uint(body[p]) - 48u;
        if (d > 9u)
            break;
        value = value * 10u + d;
        ++p;
        if (value > 65535u)
            return 1u;
    }
    return 0u;
}

/* Pass one: the columns a chunk advances and the last selection it makes,
 * with bit 8 set when it makes one. */
void
decoder_gpu_measure()
{
    uint index = gl_GlobalInvocationID.x;
    DecoderGpuSegment segment;
    uint advance;
    uint color;
    uint repeat;
    uint value;
    uint p;
    uint ch;

    if (index >= params.count)
        return;
    segment = segments[index];
    advance = 0u;
    color = 0u;
    repeat = 1u;
    p = segment.start;
    while (p < segment.end) {
        ch = uint(body[p]);
        ++p;
        if (ch - 63u <= 63u) {
            advance = min(advance + repeat, 0x80000000u);
            repeat = 1u;
        } else if (ch == 35u || ch == 33u) {
            /* Overflow and wide indexes stop pass two, which reads the
             * same digits. */
            decoder_gpu_number(p, segment.end, value);
            if (ch == 35u)
                color = 0x100u | (value & 255u);
            else
                repeat = value > 0u ? value : 1u;
        }
    }
    info[index] = uvec2(advance, color);
}

void
decoder_gpu_parse()
{
    uint index = gl_GlobalInvocationID.x;
    DecoderGpuSegment segment;
    uint start;
    uint band;
    uint width;
    uint color;
    uint order;
    uint x;
    uint repeat;
    uint p;
    uint q;
    uint ch;
    uint bits;
    uint n;
    uint end;
    uint tag;
    uint value;
    uint top;
    uint row;
    uint i;
    uint k;
    uint found;

    if (index >= params.count)
        return;
    segment = segments[index];
    width = params.width;
    /* Earlier chunks of the segment give the start column and the nearest
     * selection; without one there, it is the nearest 35u before the
     * segment. */
    color = params.initial_color;
    start = 0u;
    found = 0u;
    for (k = index; k > 0u && segments[k - 1u].seg == segment.seg; ) {
        --k;
        start += min(info[k].x, 0x80000000u - start);
        if (found == 0u && (info[k].y & 0x100u) != 0u) {
            color = info[k].y & 255u;
            found = 1u;
        }
    }
    if (start > 0x7fffffffu) {
        atomicOr(flags, DECODER_GPU_NEEDS_CPU);
        return;
    }
    for (q = found != 0u ? 0u : segments[k].start; q > 0u; ) {
        --q;
        if (uint(body[q]) == 35u) {
            p = q + 1u;
            decoder_gpu_number(p, segment.start, value);
            color = value;
            break;
        }
    }
    /* Later chunks of a band paint over earlier ones; the largest tag of a
     * pixel is the last write the serial parser would keep. */
    order = (index + 1u) << 8;
    band = segment.band * 6u * width;
    x = start;
    repeat = 1u;
    p = segment.start;
    while (p < segment.end) {
        ch = uint(body[p]);
        bits = ch - 63u;
        if (bits <= 63u) {
            ++p;
            n = repeat;
            repeat = 1u;
            if (bits != 0u) {
                top = uint(findMSB(bits));
                if (x + n > width || segment.band >= params.bands ||
                        segment.band * 6u + top >= params.height) {
                    atomicOr(flags, DECODER_GPU_OUTSIDE);
                }
                if (segment.band < params.bands && x < width) {
                    end = min(x + n, width);
                    tag = order | color;
                    for (i = x; i < end; ++i) {
                        for (row = 0u; row < 6u; ++row) {
                            if (((bits >> row) & 1u) != 0u) {
                                atomicMax(pixels[band + row * width + i], tag);
                            }
                        }
                    }
                }
            }
            if (x > 0x7fffffffu - n) {
                atomicOr(flags, DECODER_GPU_NEEDS_CPU);
                return;
            }
            x += n;
        } else if (ch == 35u || ch == 33u) {
            ++p;
            if (decoder_gpu_number(p, segment.end, value) != 0u) {
                atomicOr(flags, DECODER_GPU_NEEDS_CPU);
                return;
            }
            if (ch == 35u) {
                /* Palette definitions and wide indexes stay on the CPU. */
                if ((p < segment.end && uint(body[p]) == 59u) || value >= 256u) {
                    atomicOr(flags, DECODER_GPU_NEEDS_CPU);
                    return;
                }
                color = value;
            } else {
                repeat = value > 0u ? value : 1u;
            }
        } else {
            /* Leave control bytes and extension syntax to the CPU. */
            atomicOr(flags, DECODER_GPU_NEEDS_CPU);
            return;
        }
    }
    /* A repeat carried across a delimiter belongs to the next segment;
     * chunk cuts follow a sixel byte, which consumes it. */
    if (repeat != 1u) {
        atomicOr(flags, DECODER_GPU_NEEDS_CPU);
    }
}

/* Each column contains six color bytes followed by the coverage bits. */
void
decoder_gpu_pack()
{
    uint index = gl_GlobalInvocationID.x;
    uint band, rows, base, need, value;
    uvec2 word = uvec2(0u);

    if (index >= params.width * params.bands)
        return;
    band = index / params.width;
    base = band * 6u * params.width + index % params.width;
    for (uint r = 0u; r < 6u; ++r) {
        value = pixels[base + r * params.width];
        if (value != 0u) {
            word[r / 4u] |= (value & 255u) << (8u * (r % 4u));
            word.y |= 1u << (16u + r);
        }
    }
    columns[index] = word;
    rows = min(params.height - band * 6u, 6u);
    need = ((1u << rows) - 1u) << 16u;
    if ((word.y & need) != need)
        atomicOr(flags, DECODER_GPU_TRANSPARENT);
}
