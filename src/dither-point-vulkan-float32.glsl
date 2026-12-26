#version 450
/* SPDX-License-Identifier: MIT
 * vulkan-stages: map_none map_a_dither map_x_dither map_bluenoise
 */
/* Accel: PALETTE-MAP vulkan-fp32 */
/* Accel: LOOKUP-NONE vulkan-fp32 */
/* Accel: DITHER-BLUENOISE vulkan-fp32 */
/* Accel: DITHER-NONE vulkan-fp32 */
/* Accel: DITHER-A-DITHER vulkan-fp32 */
/* Accel: DITHER-X-DITHER vulkan-fp32 */

layout(local_size_x = 128) in;
/* Scalar arrays preserve the caller's packed three-float stride in std430. */
layout(std430, binding = 0) readonly buffer Pixels { float pixels[]; };
layout(std430, binding = 1) readonly buffer Palette { float palette[]; };
layout(std430, binding = 2) readonly buffer Params {
    uint count, colors, width;
    float strength;
};
layout(std430, binding = 3) writeonly buffer Result { uint indexes[]; };

uint position()
{
    /* The common dispatcher folds long rows of workgroups into Y. */
    return gl_GlobalInvocationID.x +
        gl_WorkGroupID.y * gl_NumWorkGroups.x * gl_WorkGroupSize.x;
}

void nearest(uint id, vec3 shift)
{
    uint p = id * 3u;
    vec3 rgb = vec3(pixels[p], pixels[p + 1u], pixels[p + 2u]);
    vec3 query = rgb + shift;
    /* Allow for contraction of the CPU multiply-add and denormal flushing.
     * Plain mapping has no perturbation and no query rounding. */
    vec3 error = (abs(rgb) + abs(shift)) * exp2(-21.0) + exp2(-116.0);
    if (all(equal(shift, vec3(0.0)))) error = vec3(0.0);
    float minimum = uintBitsToFloat(0x7f800000u);
    float bestLower = minimum, bestUpper = minimum, otherLower = minimum;
    uint best = 256u;
    for (uint i = 0u; i < colors; ++i) {
        uint k = i * 3u;
        vec3 gap = query - vec3(palette[k], palette[k + 1u], palette[k + 2u]);
        float distance2 = dot(gap, gap);
        /* Enclose the squared distance at the CPU query. Eight FP32
         * epsilons cover subtraction, products, sums and endpoints. */
        float margin = distance2 * exp2(-20.0) + exp2(-118.0) +
            2.0 * dot(2.0 * abs(gap) + error, error);
        float lower = distance2 - margin;
        float upper = distance2 + margin;
        if (isnan(upper) || isinf(upper)) {
            indexes[id] = 256u;
            return;
        }
        if (distance2 < minimum) {
            otherLower = min(otherLower, bestLower);
            minimum = distance2;
            bestLower = lower;
            bestUpper = upper;
            best = i;
        } else {
            otherLower = min(otherLower, lower);
        }
    }
    /* Register 255 is valid. Reserve 256 for exact host rechecks. */
    indexes[id] = bestUpper < otherLower ? best : 256u;
}

void map_none()
{
    uint id = position();
    if (id < count) nearest(id, vec3(0.0));
}

void map_a_dither()
{
    uint id = position();
    if (id >= count) return;
    uint x = id % width, y = id / width;
    uvec3 phase = (x + uvec3(0u, 67u, 134u) + y * 236u) * 119u;
    vec3 noise = (vec3(phase & 255u) / 128.0 - 1.0) * strength;
    nearest(id, noise * (32.0 / 255.0));
}

void map_x_dither()
{
    uint id = position();
    if (id >= count) return;
    uint x = id % width, y = id / width;
    uvec3 phase = ((x + uvec3(0u, 29u, 58u)) ^ (y * 149u)) * 1234u;
    vec3 noise = (vec3(phase & 511u) / 256.0 - 1.0) * strength;
    nearest(id, noise * (32.0 / 255.0));
}

/* Only the blue-noise entry uses this binding. Four gradient codes share
 * one word so no optional 8-bit storage extension is required. */
layout(std430, binding = 4) readonly buffer BlueNoise {
    uint rgbChannels, gradientWidth, gradientHeight, gradientSize;
    float tile[4096], weights[256];
    uint gradient[];
};

void map_bluenoise()
{
    uint id = position();
    if (id >= count) return;
    uint x = id % width, y = id / width;
    float weight = 1.0;
    if (x < gradientWidth && y < gradientHeight) {
        uint offset = y * gradientWidth + x;
        if (offset < gradientSize) {
            uint word = gradient[offset >> 2u];
            weight = weights[(word >> ((offset & 3u) * 8u)) & 255u];
        }
    }
    uvec3 channel = rgbChannels * uvec3(1u, 2u, 3u);
    uvec3 ix = (x + channel * 17u) & 63u;
    uvec3 iy = (y + channel * 31u) & 63u;
    uvec3 pos = 64u * iy + ix;
    vec3 noise = vec3(tile[pos.x], tile[pos.y], tile[pos.z]);
    nearest(id, (noise * strength * weight) * (32.0 / 255.0));
}
