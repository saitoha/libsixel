struct GridCell {
    uchar count;
    uchar indexes[64];
};
/* Accel: LOOKUP-GRIDLUT metal */
kernel void sixel_gpu_grid_build(
    constant uchar *palette [[buffer(2)]],
    constant Params& params [[buffer(6)]],
    device GridCell *grid [[buffer(14)]],
    uint cell [[thread_position_in_grid]])
{
    if (cell >= 4096u) return;
    int3 center2 = int3(cell >> 8u, (cell >> 4u) & 15u, cell & 15u)
        * 32 + 15;
    int3 seed = int3(0);
    int minimum = 0x7fffffff;
    for (uint i = 0u; i < params.ncolors; ++i) {
        int3 color = int3(palette[i * 3u], palette[i * 3u + 1u],
                          palette[i * 3u + 2u]);
        int3 gap = center2 - 2 * color;
        int distance = gap.x * gap.x + gap.y * gap.y + gap.z * gap.z;
        if (distance < minimum) {
            minimum = distance;
            seed = color;
        }
    }
    uint count = 0u;
    for (uint i = 0u; i < params.ncolors; ++i) {
        int3 color = int3(palette[i * 3u], palette[i * 3u + 1u],
                          palette[i * 3u + 2u]);
        int3 gap = center2 - 2 * color;
        int distance = gap.x * gap.x + gap.y * gap.y + gap.z * gap.z;
        // Four times the distance difference is affine in the query.
        // Its slope in each doubled coordinate is four times the
        // palette difference, and the coordinate moves at most 15.
        // Retain equality for the lowest-index tie rule.
        int3 delta = max(color - seed, seed - color);
        if (distance - minimum <= 60 * (delta.x + delta.y + delta.z)) {
            if (count == 64u) {
                grid[cell].count = 0u;
                return;
            }
            grid[cell].indexes[count++] = uchar(i);
        }
    }
    grid[cell].count = uchar(count);
}
static uint grid_palette_lookup(constant uchar *palette,
                                device const GridCell *grid,
                                uint ncolors, uchar3 q)
{
    uint cell;
    uint count;
    uint best;
    uint best_dist;
    uint index;
    uint dist;
    uint i;
    cell = (uint(q.x >> 4) << 8) | (uint(q.y >> 4) << 4) | (q.z >> 4);
    count = grid[cell].count;
    if (count == 1u) {
        return grid[cell].indexes[0];
    }
    best = 0u;
    best_dist = 0xffffffffu;
    for (i = 0u; i < (count != 0u ? count : ncolors); ++i) {
        index = count != 0u ? uint(grid[cell].indexes[i]) : i;
        dist = palette_distance(palette, q, index);
        if (dist < best_dist) {
            best_dist = dist;
            best = index;
        }
    }
    return best;
}
