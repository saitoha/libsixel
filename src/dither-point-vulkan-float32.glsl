#version 450
/* SPDX-License-Identifier: MIT
 * vulkan-stages: map_none map_a_dither map_x_dither map_bluenoise diffuse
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
layout(std430, binding = 3) buffer Result { uint indexes[]; };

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

/* Accel: DITHER-FS vulkan-fp32 */
/* Accel: DITHER-ATKINSON vulkan-fp32 */
/* Accel: DITHER-JAJUNI vulkan-fp32 */
/* Accel: DITHER-STUCKI vulkan-fp32 */
/* Accel: DITHER-BURKES vulkan-fp32 */
/* Accel: DITHER-SIERRA1 vulkan-fp32 */
/* Accel: DITHER-SIERRA2 vulkan-fp32 */
/* Accel: DITHER-SIERRA3 vulkan-fp32 */
/* Accel: DITHER-LSO2 vulkan-fp32 */
layout(push_constant) uniform Pass { uint step; };
layout(std430, binding = 6) readonly buffer Diffusion {
    uint taps, serpentine, clampPolicy, lso;
    float margin, deadzone2, perturb;
    uint seed;
    int dx[12], dy[12];
    float coefficients[12], adaptive[1536];
    uint phases[4096], positions[4096];
};
layout(std430, binding = 7) buffer ResidualA { float a[]; };
layout(std430, binding = 8) buffer ResidualB { float b[]; };

uint scramble(uint value)
{
    value = (value ^ (value >> 16u)) * 0x7feb352du;
    value = (value ^ (value >> 15u)) * 0x846ca68bu;
    return value ^ (value >> 16u);
}

vec3 tapWeight(uint tap, uint x, uint y, vec3 error)
{
    if (lso != 0u) {
        precise vec3 row = abs(error) * 255.0 + 0.5;
        uvec3 k = tap * 256u + uvec3(min(row, vec3(255.0)));
        return vec3(adaptive[k.r], adaptive[k.g], adaptive[k.b]);
    }
    float w = coefficients[tap];
    if (perturb != 0.0) {
        /* FS pairs share a hash and opposite signs to conserve weight. */
        uint pair = tap & 1u;
        uint h = scramble(scramble(x + seed * 0x9e3779b9u) + y);
        h = scramble(h + (pair + 1u) * 0x9e3779b9u);
        float amplitude = pair == 0u ? perturb * 5.0 : perturb;
        float delta = float(int(h >> 16u) - 32768) * amplitude / 524288.0;
        w += tap < 2u ? delta : -delta;
    }
    return vec3(w);
}

vec3 corrected(vec3 source, vec3 incoming)
{
    if (dot(incoming, incoming) < deadzone2) return source;
    precise vec3 value = source + incoming;
    if (clampPolicy == 3u) return value;
    vec3 lo = min(source, vec3(0.0)), hi = max(source, vec3(1.0));
    if (clampPolicy == 2u) return clamp(value, lo, hi);
    lo -= margin;
    hi += margin;
    /* Soft clamp keeps the direction, including for extended RGB. */
    float scale = 1.0;
    for (int c = 0; c < 3; ++c) {
        if (value[c] < lo[c])
            scale = min(scale, (lo[c] - source[c]) / incoming[c]);
        if (value[c] > hi[c])
            scale = min(scale, (hi[c] - source[c]) / incoming[c]);
    }
    precise vec3 result = source + scale * incoming;
    return result;
}

vec3 colorAt(uint i)
{
    uint k = i * 3u;
    return vec3(palette[k], palette[k + 1u], palette[k + 2u]);
}

void diffuse()
{
    uint id = position();
    uint phase = (step - 1u) & 3u;
    bool second = step > 4u;
    precise vec3 incoming = vec3(0.0);
    if (step == 0u) {
        if (id >= count) return;
    } else {
        /* A phase contains exactly 1024 positions per 64 x 64 tile. */
        uint tileId = id / 1024u, across = (width + 63u) / 64u;
        uint local = positions[phase * 1024u + id % 1024u];
        uint x = (tileId % across) * 64u + local % 64u;
        uint y = (tileId / across) * 64u + local / 64u;
        if (x >= width || y >= count / width) return;
        id = y * width + x;
        for (uint t = 0u; t < taps; ++t) {
            uint sy = y - uint(dy[t]);
            int dir = serpentine != 0u && (sy & 1u) != 0u ? -1 : 1;
            uint sx = x - uint(dir * dx[t]);
            if (sy > y || sx >= width) continue;
            uint s = (sy * width + sx) * 3u;
            /* Earlier phases have switched banks. Same-phase neighbors
             * still read the old bank, independent of scheduling order. */
            bool earlier = phases[(sy & 63u) * 64u + (sx & 63u)] < phase;
            vec3 error = earlier != second
                ? vec3(b[s], b[s + 1u], b[s + 2u])
                : vec3(a[s], a[s + 1u], a[s + 2u]);
            incoming += error * tapWeight(t, sx, sy, error);
        }
    }
    uint p = 3u * id;
    vec3 source = vec3(pixels[p], pixels[p + 1u], pixels[p + 2u]);
    vec3 q = step == 0u ? source : corrected(source, incoming);
    float minimum = uintBitsToFloat(0x7f800000u);
    uint best = 0u;
    for (uint i = 0u; i < colors; ++i) {
        precise vec3 gap = q - colorAt(i);
        precise float d = gap.x * gap.x + gap.y * gap.y + gap.z * gap.z;
        if (d < minimum) {
            minimum = d;
            best = i;
        }
    }
    /* An invalid intermediate selection affects later pixels. Reject the
     * whole frame instead of repairing one index after propagation. */
    if (isinf(minimum)) atomicOr(indexes[count], 1u);
    vec3 e = isinf(minimum) ? vec3(0.0) : q - colorAt(best);
    if (second) indexes[id] = best;
    for (uint c = 0u; c < 3u; ++c) {
        if (second || step == 0u) a[p + c] = e[c];
        else b[p + c] = e[c];
    }
}
