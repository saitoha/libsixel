/* Accel: DITHER-BLUENOISE metal */
kernel void sixel_gpu_fused_lookup(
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
    device const uchar *workspace [[buffer(15)]],
    constant uchar *configuration [[buffer(16)]],
    device atomic_uint *invalid [[buffer(17)]],
    constant uint2 &range [[buffer(18)]],
    uint gid [[thread_position_in_grid]])
{
    uchar3 query, source;
    uint best;

    /* Keep dither phase, delta selection and source addressing in the
     * original image coordinates while dispatching only this row range. */
    if (gid >= range.y) return;
    gid += range.x;
    if (prepare_query(result, pixels, transparent_mask, blue_noise,
            gradient, params, accumulation, accumulation_valid_mask,
            accumulation_result_mask, gid, query, source)) return;
    best = lookup_rgb8(query, palette, params.ncolors,
        configuration, workspace);
    if (best >= params.ncolors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        return;
    }
    finish_pixel(result, params, accumulation, accumulation_valid_mask,
        accumulation_result_mask, gid, source, best);
}

#ifdef SIXEL_BYTE_OPAQUE_LOOKUP
/* The source and destination planes are both directly addressable.
 * Keep positions in two dimensions to avoid division for dither phase. */
/* Accel: DITHER-BLUENOISE metal */
kernel void sixel_gpu_fused_opaque_lookup(
    device uchar *result [[buffer(0)]],
    device const packed_uchar3 *pixels [[buffer(1)]],
    constant uchar *palette [[buffer(2)]],
    device const uchar *blue_noise [[buffer(4)]],
    device const uchar *gradient [[buffer(5)]],
    constant Params &params [[buffer(6)]],
    device const uchar *workspace [[buffer(15)]],
    constant uchar *configuration [[buffer(16)]],
    device atomic_uint *invalid [[buffer(17)]],
    constant uint2 &rows [[buffer(18)]],
    uint2 pos [[thread_position_in_grid]])
{
    if (pos.x >= params.width || pos.y >= rows.y) return;
    uint y = pos.y + rows.x;
    uint index = y * params.width + pos.x;
    uchar3 query = positional_query(uchar3(pixels[index]), blue_noise,
        gradient, params, pos.x, y, index);
    uint best = lookup_rgb8(query, palette, params.ncolors, configuration,
                           workspace);
    if (best >= params.ncolors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        return;
    }
    result[index] = uchar(best);
}
#endif
