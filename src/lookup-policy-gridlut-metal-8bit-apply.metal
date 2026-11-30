/* Accel: LOOKUP-GRIDLUT metal */
kernel void lookup_gridlut_apply(
    device uchar *result [[buffer(0)]],
    device const uchar *pixels [[buffer(1)]],
    constant uchar *palette [[buffer(2)]],
    device const uchar *transparent_mask [[buffer(3)]],
    device const uchar *blue_noise [[buffer(4)]],
    device const uchar *gradient [[buffer(5)]],
    constant Params& params [[buffer(6)]],
    device const uchar *accumulation [[buffer(7)]],
    device const uchar *accumulation_valid_mask [[buffer(8)]],
    device uchar *accumulation_result_mask [[buffer(9)]],
    device const GridCell *grid [[buffer(14)]],
    uint gid [[thread_position_in_grid]])
{
    uchar3 query;
    uchar3 source;
    uint best;
    if (prepare_query(result, pixels, transparent_mask, blue_noise,
                      gradient, params, accumulation,
                      accumulation_valid_mask, accumulation_result_mask,
                      gid, query, source)) {
        return;
    }
    best = grid_palette_lookup(palette, grid, params.ncolors, query);
    finish_pixel(result, params, accumulation, accumulation_valid_mask,
                 accumulation_result_mask, gid, source, best);
}

/* Accel: LOOKUP-GRIDLUT metal */
kernel void lookup_gridlut_apply_plain(
    device uchar *result [[buffer(0)]],
    device const packed_uchar3 *pixels [[buffer(1)]],
    constant uchar *palette [[buffer(2)]],
    constant Params& params [[buffer(6)]],
    device const packed_uchar3 *tail [[buffer(10)]],
    constant uint &source_split [[buffer(11)]],
    device const GridCell *grid [[buffer(14)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= params.pixel_count) return;
    uchar3 query = gid < source_split ? uchar3(pixels[gid])
        : uchar3(tail[gid - source_split]);
    result[gid] = uchar(grid_palette_lookup(palette, grid, params.ncolors,
                                           query));
}
