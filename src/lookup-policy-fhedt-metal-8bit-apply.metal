/* Accel: LOOKUP-FHEDT metal */
kernel void lookup_fhedt_apply(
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
    device const uint *lookup_storage [[buffer(15)]],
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
    best = fhedt_palette_lookup(palette, lookup_storage, query, params);
    finish_pixel(result, params, accumulation, accumulation_valid_mask,
                 accumulation_result_mask, gid, source, best);
}

/* Accel: LOOKUP-FHEDT metal */
/* Positional and refined opaque frames share the byte query without
 * carrying the legacy kernel's transparency or retained-frame state. */
kernel void lookup_fhedt_apply_opaque(
    device uchar *result [[buffer(0)]],
    device const uchar *pixels [[buffer(1)]],
    constant uchar *palette [[buffer(2)]],
    device const uchar *blue_noise [[buffer(4)]],
    device const uchar *gradient [[buffer(5)]],
    constant Params &params [[buffer(6)]],
    device const uint *table [[buffer(15)]],
    uint2 xy [[thread_position_in_grid]])
{
    if (xy.x >= params.width || xy.y >= params.height) return;
    uint gid = xy.y * params.width + xy.x;
    uint base = gid * 3u;
    uchar3 source(pixels[base], pixels[base + 1u], pixels[base + 2u]);
    uchar3 query = positional_query(source, blue_noise, gradient, params,
        xy.x, xy.y, gid);
    result[gid] = uchar(fhedt_palette_lookup(palette, table, query, params));
}

/* Accel: LOOKUP-FHEDT metal */
kernel void lookup_fhedt_apply_positional_byte_table(
    device uchar *result [[buffer(0)]],
    device const uchar *pixels [[buffer(1)]],
    device const uchar *blue_noise [[buffer(4)]],
    device const uchar *gradient [[buffer(5)]],
    constant Params &params [[buffer(6)]],
    device const uchar *table [[buffer(15)]],
    uint2 xy [[thread_position_in_grid]])
{
    if (xy.x >= params.width || xy.y >= params.height) return;
    uint gid = xy.y * params.width + xy.x;
    uint base = gid * 3u;
    uchar3 source(pixels[base], pixels[base + 1u], pixels[base + 2u]);
    uchar3 query = positional_query(source, blue_noise, gradient, params,
        xy.x, xy.y, gid);
    uint3 cell = uint3(query) >> params.lookup_parameters[1];
    uint r = params.lookup_parameters[0];
    result[gid] = table[cell.x + r * (cell.y + r * cell.z)];
}

/* Accel: LOOKUP-FHEDT metal */
/* Opaque, undithered frames with a byte table need one lookup per pixel.
 * The dedicated pipeline keeps the retained-frame state out of this kernel. */
kernel void lookup_fhedt_apply_byte_table(
    device uchar *result [[buffer(0)]],
    device const uchar *pixels [[buffer(1)]],
    constant Params& params [[buffer(6)]],
    device const uchar *table [[buffer(15)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= params.pixel_count) return;
    uint base = gid * 3u;
    uint3 query(pixels[base], pixels[base + 1u], pixels[base + 2u]);
    uint shift = params.lookup_parameters[1];
    uint r = params.lookup_parameters[0];
    uint3 cell = query >> shift;
    result[gid] = table[cell.x + r * (cell.y + r * cell.z)];
}
