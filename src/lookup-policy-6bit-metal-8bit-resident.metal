/* SPDX-License-Identifier: MIT */
// The 8-bit resident lookup scores the rounded 6bit cell center.
// A coarse cell bounds four adjacent table coordinates on each axis.
static int3 resident_center2(uint3 cell)
{
    int3 low = max(int3(cell << 2u) - 2, int3(0));
    int3 high = select(int3((cell + 1u) << 2u) - 3, int3(255), cell == 63u);
    return low + high;
}

static uint resident_distance2(int3 left, int3 right)
{
    int3 d = left - right;
    return uint(d.x * d.x + d.y * d.y + d.z * d.z);
}

/* Accel: LOOKUP-6BIT metal */
kernel void lookup_6bit_resident_mask(device uint *masks [[buffer(0)]],
    device const packed_uchar3 *pal [[buffer(1)]],
    constant uint &count [[buffer(2)]],
    uint i [[thread_position_in_grid]])
{
    if (!count || count > 32)
        return;
    uint3 cell = uint3(i >> 8, (i >> 4) & 15u, i & 15u) << 2u;
    int3 low = resident_center2(cell);
    int3 high = resident_center2(cell + 3u);
    int3 center = (low + high) / 2;
    int3 radius = high - center;
    uint best = UINT_MAX, winner = 0;
    for (uint c = 0; c < count; ++c) {
        uint d = resident_distance2(center, 2 * int3(uchar3(pal[c])));
        if (d < best) {
            best = d;
            winner = c;
        }
    }
    int3 seed = 2 * int3(uchar3(pal[winner]));
    uint mask = 1u << winner;
    for (uint c = 0; c < count; ++c) {
        int3 entry = 2 * int3(uchar3(pal[c]));
        int3 gap = 2 * radius * abs(entry - seed);
        // Keep ties so ascending register order still wins.
        if (int(resident_distance2(center, entry)) - int(best) <=
                gap.x + gap.y + gap.z)
            mask |= 1u << c;
    }
    masks[i] = mask;
}

/* Accel: LOOKUP-6BIT metal */
kernel void lookup_6bit_resident_build(device const uint *masks [[buffer(0)]],
    device const packed_uchar3 *pal [[buffer(1)]],
    device uchar *lut [[buffer(3)]],
    constant uint &count [[buffer(2)]],
    uint i [[thread_position_in_grid]])
{
    uint3 cell = uint3(i >> 12, (i >> 6) & 63u, i & 63u);
    int3 center = resident_center2(cell);
    uint best = UINT_MAX, winner = 0;
    if (count <= 32) {
        uint3 coarse = cell >> 2u;
        uint mask = count ? masks[(coarse.x << 8) | (coarse.y << 4) |
                                     coarse.z] : 0u;
        while (mask) {
            uint c = ctz(mask);
            mask &= mask - 1u;
            uint d = resident_distance2(center, 2 * int3(uchar3(pal[c])));
            if (d < best) {
                best = d;
                winner = c;
            }
        }
    } else {
        for (uint c = 0; c < count; ++c) {
            uint d = resident_distance2(center, 2 * int3(uchar3(pal[c])));
            if (d < best) {
                best = d;
                winner = c;
            }
        }
    }
    lut[i] = uchar(winner);
}

/* Accel: KMEANS-RESIDENT-LOOKUP metal */
kernel void lookup_6bit_resident_apply(
    device const uchar *lut [[buffer(3)]],
    device const packed_uchar3 *rgb [[buffer(4)]],
    device uchar *indexes [[buffer(5)]],
    constant uint &pixels [[buffer(6)]],
    uint i [[thread_position_in_grid]])
{
    if (i < pixels)
        indexes[i] = lookup_6bit_palette_lookup(lut, uchar3(rgb[i]));
}
