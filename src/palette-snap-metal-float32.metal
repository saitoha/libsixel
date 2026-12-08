/* SPDX-License-Identifier: MIT */
#pragma clang fp contract(off)
struct ResidentSnapTone {
    float first, value, tail;
};

static float resident_snap_channel(float value,
    constant ResidentSnapTone *tones, uint count, float2 keep,
    thread bool &certain)
{
    uint begin = 0u, end = count;
    while (begin + 1u < end) {
        uint middle = (begin + end) >> 1u;
        if (value >= tones[middle].first)
            begin = middle;
        else
            end = middle;
    }
    float target = tones[begin].value;
    if (all(keep == 0.0f) || (value == 0.0f && target == 0.0f))
        return target;

    // Preserve the product residual with FMA, then add the two endpoints
    // with TwoSum. Certify the final rounding against both midpoints.
    float product = value * keep.x;
    float sum = product + target;
    float recovered = sum - product;
    float residual = ((product - (sum - recovered)) + (target - recovered))
        + (fma(value, keep.x, -product) + value * keep.y) + tones[begin].tail;
    float rounded = sum + residual;
    float offset = (sum - rounded) + residual;
    float below = (rounded - nextafter(rounded, -INFINITY)) * 0.5f;
    float above = (nextafter(rounded, INFINITY) - rounded) * 0.5f;
    float bound = rounded * 0x1p-42f + 0x1p-123f;
    certain &= value >= 0.0f && value <= 1.0f && rounded > 0.0f &&
        offset > -below + bound && offset < above - bound;
    return rounded;
}

/* Accel: KMEANS-RESIDENT-SNAP metal-fp32 */
kernel void resident_snap_float32(
    device packed_float3 *palette [[buffer(0)]],
    device const uint *count [[buffer(1)]],
    device atomic_uint *failure [[buffer(2)]],
    constant ResidentSnapTone *tones [[buffer(3)]],
    constant uint2 &limits [[buffer(4)]],
    constant float2 &keep [[buffer(5)]],
    uint i [[thread_position_in_grid]])
{
    if (atomic_load_explicit(failure, memory_order_relaxed) ||
        *count > limits.x || i >= *count)
        return;
    float3 c = float3(palette[i]);
    bool certain = true;
    for (uint j = 0u; j < 3u; ++j)
        c[j] = resident_snap_channel(c[j], tones, limits.y, keep, certain);
    if (certain)
        palette[i] = packed_float3(c);
    else
        atomic_fetch_or_explicit(failure, 1u, memory_order_relaxed);
}
