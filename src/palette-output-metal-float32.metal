/* SPDX-License-Identifier: MIT */
/* Accel: BODY-RESIDENT metal-fp32 */
#include <metal_stdlib>
using namespace metal;

/* Quantize the binary32 input as if the multiply and half-up rounding
 * were performed in double. The scaled 24-bit significand fits in uint. */
static uint palette_rgb101_float32(float value)
{
    if (!(value > 0.0f))
        return 0u;
    uint bits = as_type<uint>(value);
    uint exponent = (bits >> 23u) & 255u;
    if (exponent < 119u)
        return 0u;
    if (exponent >= 127u)
        return 100u;
    uint significand = (bits & 0x7fffffu) | 0x800000u;
    uint shift = 150u - exponent;
    return (significand * 100u + (1u << (shift - 1u))) >> shift;
}
