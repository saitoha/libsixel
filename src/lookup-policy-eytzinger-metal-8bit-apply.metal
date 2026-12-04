/* Accel: LOOKUP-EYTZINGER metal */
kernel void lookup_eytzinger_apply(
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
    constant EytzingerEntry *eytzinger_sorted [[buffer(11)]],
    constant uint *eytzinger_rank [[buffer(10)]],
    constant EytzingerParams& eytzinger_params [[buffer(12)]],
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
    best = eytzinger_palette_lookup(palette, eytzinger_sorted,
        eytzinger_rank, eytzinger_params, query);
    finish_pixel(result, params, accumulation, accumulation_valid_mask,
                 accumulation_result_mask, gid, source, best);
}

/* Accel: LOOKUP-EYTZINGER metal */
kernel void lookup_eytzinger_apply_direct(
    device uchar *result [[buffer(0)]],
    device const packed_uchar3 *pixels [[buffer(1)]],
    constant uchar *palette [[buffer(2)]],
#if defined(EYTZINGER_DIRECT_POSITIONAL)
    device const uchar *blue_noise [[buffer(4)]],
    device const uchar *gradient [[buffer(5)]],
#endif
    constant Params& params [[buffer(6)]],
    constant uint *ranks [[buffer(10)]],
    constant EytzingerEntry *sorted [[buffer(11)]],
    constant EytzingerParams& configuration [[buffer(12)]],
    device const uchar *tail [[buffer(13)]],
    constant uint &split [[buffer(14)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= params.pixel_count) return;
    // The runtime binds its one-byte dummy when there is no staged tail.
    device const packed_uchar3 *staged = (device const packed_uchar3 *)tail;
    uchar3 q = gid < split ? uchar3(pixels[gid]) : uchar3(staged[gid - split]);
#if defined(EYTZINGER_DIRECT_POSITIONAL)
    // Preserve the selected dither's RGB888 query before the search.
    q = positional_query(q, blue_noise, gradient, params,
        gid % params.width, gid / params.width, gid);
#endif
    result[gid] = uchar(eytzinger_palette_lookup(palette, sorted, ranks,
                                               configuration, q));
}
