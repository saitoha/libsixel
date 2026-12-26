/* SPDX-License-Identifier: MIT */
/* Accel: SAMPLE-VARY-POINTS vulkan */
/* Accel: SAMPLE-GRID-GATHER vulkan */
/* The standalone stage uses the same source for runtime and prebuilt SPIR-V.
 * vulkan-stages: sample_solid sample_float32
 */
#version 450
#extension GL_EXT_shader_8bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int8 : require
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_vote : require
#extension GL_KHR_shader_subgroup_arithmetic : require
layout(local_size_x = 512) in;
struct Params {
    int width, height, clip_x, clip_y;
    uint points, rows, tolerance, stride;
};
layout(std430, binding = 0) readonly buffer B0 { uint8_t pixels[]; };
layout(std430, binding = 1) buffer B1 { uint cells[]; };
layout(std430, binding = 2) readonly buffer B2 { Params p; };

/* Match the CPU five-pixel line, including its out-of-frame result. */
int sample_spread(int x, int y, int dx, int dy)
{
    int worst = 0;
    if (x - 2 * dx < 0 || x + 2 * dx >= p.width ||
        y - 2 * dy < 0 || y + 2 * dy >= p.height)
        return 255;
    uint center = (uint(y) * uint(p.width) + uint(x)) * 3u;
    for (int i = -2; i <= 2; ++i) {
        uint at = (uint(y + dy * i) * uint(p.width) +
                   uint(x + dx * i)) * 3u;
        for (int c = 0; c < 3; ++c)
            worst = max(worst, abs(int(pixels[at + uint(c)]) -
                                   int(pixels[center + uint(c)])));
    }
    return worst;
}

/* One lane per stride-three point. Group equal cells within a subgroup
 * before atomic additions, as the Metal SIMD-group implementation does. */
void sample_solid()
{
    uint group = gl_WorkGroupID.y * gl_NumWorkGroups.x + gl_WorkGroupID.x;
    uint gid = group * 512u + gl_LocalInvocationIndex;
    /* Adaptive grid uses the same origin and integer stride as the CPU.
     * Each lane writes one word so adjacent RGB triplets never alias. */
    if (p.stride != 0u) {
        if (gid < p.points * p.rows) {
            uint x = uint(p.clip_x) + (gid % p.points) * p.stride;
            uint y = uint(p.clip_y) + (gid / p.points) * p.stride;
            uint at = (y * uint(p.width) + x) * 3u;
            cells[gid] = uint(pixels[at]) |
                (uint(pixels[at + 1u]) << 8) | (uint(pixels[at + 2u]) << 16);
        }
        return;
    }
    bool pending = false;
    uint key = 0xffffffffu;
    uvec3 rgb = uvec3(0);
    if (gid < p.points * p.rows) {
        int x = p.clip_x + int(3u * (gid % p.points));
        int y = p.clip_y + int(3u * (gid / p.points));
        if (sample_spread(x, y, 1, 0) <= int(p.tolerance) ||
            sample_spread(x, y, 0, 1) <= int(p.tolerance)) {
            uint at = (uint(y) * uint(p.width) + uint(x)) * 3u;
            rgb = uvec3(uint(pixels[at]), uint(pixels[at + 1]),
                        uint(pixels[at + 2]));
            key = ((rgb.x >> 4) << 8) | ((rgb.y >> 4) << 4) |
                (rgb.z >> 4);
            pending = true;
        }
    }
    while (subgroupAny(pending)) {
        uint lead = subgroupMin(pending ? key : 0xffffffffu);
        bool mine = pending && key == lead;
        uint count = subgroupAdd(mine ? 1u : 0u);
        uint r = subgroupAdd(mine ? rgb.x : 0u);
        uint g = subgroupAdd(mine ? rgb.y : 0u);
        uint b = subgroupAdd(mine ? rgb.z : 0u);
        if (subgroupElect()) {
            atomicAdd(cells[lead * 5], count);
            atomicAdd(cells[lead * 5 + 1], r);
            atomicAdd(cells[lead * 5 + 2], g);
            atomicAdd(cells[lead * 5 + 3], b);
        }
        pending = pending && !mine;
    }
}

/* The FP32 entry binds packed 32-bit words at the same input slot as
 * the byte entry. A gather copies all bits, even NaN payloads and -0. */
layout(std430, binding = 0) readonly buffer Native { uint words[]; };

vec3 sample_native(int x, int y)
{
    uint at = (uint(y) * uint(p.width) + uint(x)) * 3u;
    return uintBitsToFloat(uvec3(words[at], words[at + 1u], words[at + 2u]));
}

bool solid_line(int x, int y, int dx, int dy, vec3 center)
{
    if (x - 2 * dx < 0 || x + 2 * dx >= p.width ||
        y - 2 * dy < 0 || y + 2 * dy >= p.height) return false;
    for (int i = -2; i <= 2; ++i) {
        vec3 d = sample_native(x + i * dx, y + i * dy) - center;
        if (!all(lessThanEqual(abs(d), vec3(uintBitsToFloat(p.tolerance)))))
            return false;
    }
    return true;
}

/* Accel: SAMPLE-GRID-GATHER vulkan-fp32 */
/* Accel: SAMPLE-VARY-POINTS vulkan-fp32 */
void sample_float32()
{
    uint group = gl_WorkGroupID.y * gl_NumWorkGroups.x + gl_WorkGroupID.x;
    uint gid = group * 512u + gl_LocalInvocationIndex;
    if (gid >= p.points * p.rows) return;
    uint step = p.stride != 0u ? p.stride : 3u;
    int x = p.clip_x + int((gid % p.points) * step);
    int y = p.clip_y + int((gid / p.points) * step);
    if (p.stride != 0u) {
        uint at = (uint(y) * uint(p.width) + uint(x)) * 3u;
        for (uint c = 0u; c < 3u; ++c)
            cells[3u * gid + c] = words[at + c];
        return;
    }
    vec3 center = sample_native(x, y);
    if (!all(greaterThanEqual(center, vec3(0.0))) ||
        !all(lessThanEqual(center, vec3(1.0))) ||
        !(solid_line(x, y, 1, 0, center) || solid_line(x, y, 0, 1, center)))
        return;
    uvec3 value = uvec3(center * 16777216.0);
    uvec3 key = min(value >> 20u, uvec3(15u));
    uint cell = 7u * ((key.x << 8u) | (key.y << 4u) | key.z);
    /* Each successful low-word wrap owns one carry. No 64-bit atomic
     * extension is needed since the host observes only completed cells. */
    atomicAdd(cells[cell], 1u);
    for (uint c = 0u; c < 3u; ++c) {
        uint old = atomicAdd(cells[cell + c + 1u], value[c]);
        if (old + value[c] < old) atomicAdd(cells[cell + c + 4u], 1u);
    }
}
