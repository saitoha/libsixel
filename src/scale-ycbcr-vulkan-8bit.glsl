/* SPDX-License-Identifier: MIT */
/* Accel: SCALE-YCBCR-RGB8 vulkan */
#version 450
#extension GL_EXT_shader_8bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int8 : require
/* Standalone compute program.
 * vulkan-stages: ycbcr_rgb8 ycbcr_rgbf32
 */
layout(local_size_x = 256) in;

struct YcbcrTaps {
    int first, count;
    float weights[17];
};
struct YcbcrParams {
    uint sw, cw, width, height;
    uint cb_offset, cr_offset, chroma_step, transfer;
    float offset, scale, matrix[4];
};

layout(std430, binding = 0) readonly buffer Source { uint8_t src[]; };
layout(std430, binding = 1) writeonly buffer Output { uint8_t dst[]; };
layout(std430, binding = 2) readonly buffer Filters { YcbcrTaps tap[]; };
layout(std430, binding = 3) readonly buffer Params { YcbcrParams p; };

float ycbcr_luma(uint stride, uint hx, uint vy)
{
    float value = 0;
    for (int j = 0; j < tap[vy].count; ++j) {
        uint line = uint(tap[vy].first + j) * stride + uint(tap[hx].first);
        float sum = 0;
        for (int i = 0; i < tap[hx].count; ++i) {
            sum += float(src[line + i]) * tap[hx].weights[i];
        }
        value += sum * tap[vy].weights[j];
    }
    return value;
}

vec2 ycbcr_chroma(uint hx, uint vy)
{
    vec2 value = vec2(0.0);
    for (int j = 0; j < tap[vy].count; ++j) {
        uint k = (uint(tap[vy].first + j) * p.cw +
                  uint(tap[hx].first)) * p.chroma_step;
        vec2 sum = vec2(0.0);
        for (int i = 0; i < tap[hx].count; ++i, k += p.chroma_step) {
            sum += vec2(float(src[p.cb_offset + k]),
                        float(src[p.cr_offset + k])) *
                tap[hx].weights[i];
        }
        value += sum * tap[vy].weights[j];
    }
    return value;
}

uint8_t ycbcr_pack(float x)
{
    if (p.transfer == 2u) {
        uint base = 2u * (p.width + p.height);
        uint bucket = min(uint(clamp(x, 0.0, 4.0) * 64.0), 255u);
        uint next = bucket + 1u;
        uint lower = uint(tap[base + 16u + (bucket >> 4u)]
                               .weights[bucket & 15u]);
        uint upper = uint(tap[base + 16u + (next >> 4u)].weights[next & 15u]);
        while (lower < upper) {
            uint mid = (lower + upper) / 2u;
            if (x >= tap[base + (mid >> 4u)].weights[mid & 15u])
                lower = mid + 1u;
            else
                upper = mid;
        }
        return uint8_t(lower);
    }
    if (p.transfer == 1u && x > 0) {
        /* Compose x^2.4 with the matching nonlinear sRGB inverse power.
         * Only the linear toe of the sRGB encoder still needs a power. */
        x = x <= 0.090473846f ? 12.92f * pow(x, 2.4f) : 1.055f * x - 0.055f;
    }
    return uint8_t(clamp(x * 255.0f + 0.5f, 0.0f, 255.0f));
}

void ycbcr_rgb8()
{
    uint i = gl_GlobalInvocationID.x;
    if (i >= p.width * p.height) return;
    uint x = i % p.width, y = i / p.width;
    uint vertical = 2 * p.width + y;
    float luma = (ycbcr_luma(p.sw, x, vertical) - p.offset) * p.scale;
    vec2 uv = ycbcr_chroma(p.width + x, vertical + p.height) - 128.0f;
    dst[3 * i] = ycbcr_pack(luma + uv.y * p.matrix[0]);
    dst[3 * i + 1] = ycbcr_pack(luma - uv.x * p.matrix[1] -
        uv.y * p.matrix[2]);
    dst[3 * i + 2] = ycbcr_pack(luma + uv.x * p.matrix[3]);
}

/* Accel: SCALE-YCBCR-RGBF32 vulkan-fp32 */
layout(std430, binding = 1) writeonly buffer Linear { float rgb[]; };
layout(std430, binding = 4) readonly buffer Transfer { float curve[]; };

/* Even-size center-sited I420 uses quarter-phase bilinear taps. Preserve
 * both integer shifts and the single rounding bias of the fixed pipeline. */
vec2 fixed_chroma(uint x, uint y)
{
    int left = int(x / 2u) - int((x & 1u) == 0u);
    int top = int(y / 2u) - int((y & 1u) == 0u);
    uint h = (x & 1u) != 0u ? 4096u : 12288u;
    uint v = (y & 1u) != 0u ? 1024u : 3072u;
    uvec2 sum = uvec2(16384u);
    for (int j = 0; j < 2; ++j) {
        uint row = uint(clamp(top + j, 0, int(p.height / 2u) - 1)) * p.cw;
        uint a = row + uint(max(left, 0));
        uint b = row + min(uint(left + 1), p.cw - 1u);
        uvec2 first = uvec2(src[p.cb_offset + a], src[p.cr_offset + a]);
        uvec2 last = uvec2(src[p.cb_offset + b], src[p.cr_offset + b]);
        sum += ((first * (16384u - h) + last * h) >> 3u) *
            (j == 0 ? 4096u - v : v);
    }
    return vec2(min(sum >> 15u, uvec2(65535u)));
}

float linear_value(float signal)
{
    bool signed_mode = (p.transfer & 1u) != 0u;
    float pos = (signed_mode ? abs(signal) : max(signal, 0.0)) * 0.25;
    if ((p.transfer & 2u) != 0u) pos = sqrt(sqrt(pos));
    float index = pos * 262144.0;
    uint low = min(uint(index), 262143u);
    float value = fma(index - float(low), curve[low + 1u] - curve[low],
                      curve[low]);
    return signed_mode && signal < 0.0 ? -value : value;
}

void ycbcr_rgbf32()
{
    uint i = (gl_WorkGroupID.y * gl_NumWorkGroups.x + gl_WorkGroupID.x)
        * 256u + gl_LocalInvocationIndex;
    if (i >= p.width * p.height) return;
    uint x = i % p.width, y = i / p.width;
    vec3 value;
    if ((p.transfer & 4u) != 0u) {
        const float kr = 0.2126, kb = 0.0722, kg = 1.0 - kr - kb;
        bool full = p.offset == 0.0;
        float luma = (float(src[i]) * 256.0 - p.offset * 256.0) *
            (full ? 1.0 / 65535.0 : 1.0 / 56064.0);
        vec2 uv = (fixed_chroma(x, y) - 32768.0) *
            (full ? 1.0 / 65535.0 : 1.0 / 57344.0);
        value.r = fma(2.0 * (1.0 - kr), uv.y, luma);
        value.g = fma(-2.0 * kr * (1.0 - kr) / kg, uv.y,
            fma(-2.0 * kb * (1.0 - kb) / kg, uv.x, luma));
        value.b = fma(2.0 * (1.0 - kb), uv.x, luma);
    } else {
        uint v = 2u * p.width + y;
        float luma = (ycbcr_luma(p.sw, x, v) - p.offset) * p.scale;
        vec2 uv = ycbcr_chroma(p.width + x, v + p.height) - 128.0;
        value.r = luma + uv.y * p.matrix[0];
        value.g = luma - uv.x * p.matrix[1] - uv.y * p.matrix[2];
        value.b = luma + uv.x * p.matrix[3];
    }
    for (uint k = 0; k < 3; ++k) rgb[3u * i + k] = linear_value(value[k]);
}
