/* SPDX-License-Identifier: MIT */
/* Four spatial phases, two cycles. k is a subpass, never video time.
 * This source is appended to the injected lookup program at preparation. */
struct Lso2GpuParams {
    uint width, height, ncolors, step;
    uint tiles_x, keycolor, delta, threshold;
    uint metric, columns, rows, tiled, selected_threshold;
    uint selection[128];
    uint batch_stage;
    uint variable, fused_output, opaque, source_split;
    uint retained_stride, retained_x, retained_y;
};

// Point pipelines can specialize for a complete, opaque source plane.
constant bool lso2_gpu_opaque_frame [[function_constant(0)]];

/* The retained plane may be the canvas itself, so address it through the
 * output origin rather than by output index. */
static uint lso2_gpu_retained(uint i, constant Lso2GpuParams &p)
{
    return (i / p.width + p.retained_y) * p.retained_stride
        + i % p.width + p.retained_x;
}

static float3 lso2_gpu_color(constant uchar *palette, uint index)
{
    return float3(palette[3*index], palette[3*index+1], palette[3*index+2]);
}

static bool lso2_gpu_hidden(device const uchar *transparent, uint i,
    constant Lso2GpuParams &p)
{
    return !lso2_gpu_opaque_frame && !p.opaque && transparent[i] != 0;
}

/* The owner needs both the unrounded residual and the old selected RGB
 * when reconstructing a query. Keep the old color and register together
 * to avoid a dependent palette fetch at every iteration. */
static uint lso2_gpu_color_code(constant uchar *palette, uint index)
{
    return uint(palette[3u * index]) |
           (uint(palette[3u * index + 1u]) << 8u) |
           (uint(palette[3u * index + 2u]) << 16u) | (index << 24u);
}

static float3 lso2_gpu_code_color(uint code)
{
    return float3(code & 255u, (code >> 8u) & 255u, (code >> 16u) & 255u);
}

static float3 lso2_gpu_read_residual(device const uint4 *state, uint i)
{
    if (lso2_gpu_opaque_frame)
        return float3(((device const packed_float3 *)state)[i]);
    return as_type<float3>(state[i].xyz);
}

static void lso2_gpu_write_state(device uint4 *state, device uchar *indexes,
    uint i, float3 residual, uint code)
{
    if (lso2_gpu_opaque_frame) {
        /* Only the owning pixel reads its previous index. Keep it in the
         * output plane so both residual generations can use a 12-byte stride. */
        ((device packed_float3 *)state)[i] = packed_float3(residual);
        indexes[i] = uchar(code >> 24u);
    } else {
        state[i] = uint4(as_type<uint3>(residual), code);
    }
}

template<bool Interior>
static float3 lso2_gpu_send(device const uint4 *a,
    device const uint4 *b,
    constant uchar *phase, constant float *weights, int x, int y, uint tap,
    uint earlier, constant Lso2GpuParams &p)
{
    float3 error;
    uint3 row;
    uint i;

    if (!Interior && (x < 0 || y < 0 ||
                      x >= int(p.width) || y >= int(p.height)))
        return float3(0.f);
    i = uint(y)*p.width + uint(x);
#if LSO2_GPU_BATCH
    uint ready = phase[(uint(y) & 63u) * 64u + (uint(x) & 63u)] < p.step % 4u;
#else
    (void)phase;
    uint ready = (earlier >> tap) & 1u;
#endif
    uint version = (p.step / 4u) ^ ready;
    error = lso2_gpu_read_residual(version != 0u ? b : a, i);
    // Absolute errors are finite. Unsigned conversion already floors
    // the nonnegative rounded magnitudes before clamping the row.
    row = min(uint3(abs(error) + .5f), uint3(255u));
    // The SIMD lanes read different rows of the same tap.
    uint coeff = tap * 256u;
    return error * float3(weights[coeff + row.x], weights[coeff + row.y],
                          weights[coeff + row.z]);
}

template<bool Interior>
static float3 lso2_gpu_incoming(device const uint4 *a, device const uint4 *b,
    constant uchar *phase, constant float *weights, int x, int y,
    uint earlier, constant Lso2GpuParams &p)
{
    int direction, above;
    float3 incoming;

    direction = (y & 1) ? -1 : 1;
    above = ((y-1) & 1) ? -1 : 1;
    incoming = lso2_gpu_send<Interior>(a, b, phase, weights,
                                       x - direction, y, 0, earlier, p);
    incoming += lso2_gpu_send<Interior>(a, b, phase, weights,
                                        x - 4 * direction, y, 1, earlier, p);
    incoming += lso2_gpu_send<Interior>(a, b, phase, weights,
                                        x + above, y - 1, 2, earlier, p);
    incoming += lso2_gpu_send<Interior>(a, b, phase, weights,
                                        x, y - 1, 3, earlier, p);
    incoming += lso2_gpu_send<Interior>(a, b, phase, weights,
                                        x - above, y - 1, 4, earlier, p);
    incoming += lso2_gpu_send<Interior>(a, b, phase, weights,
                                        x, y - 4, 5, earlier, p);
    return incoming;
}

#if LSO2_GPU_BATCH
#define LSO2_GPU_QUERY_BUFFERS \
    device float4 *queries [[buffer(16)]], \
    device const uint *indexes [[buffer(17)]],
#define LSO2_GPU_LOOKUP(q, i) indexes[i]
#else
#define LSO2_GPU_QUERY_BUFFERS
#define LSO2_GPU_LOOKUP(q, i) lookup_rgb8_fractional(q, palette, p.ncolors, \
    configuration, workspace)
#endif

#if SIXEL_GPU_INLINE_LOOKUP
#define SIXEL_GPU_INLINE_ARGUMENTS \
    , uint simd_lane [[thread_index_in_simdgroup]] \
    , uint simd_group [[simdgroup_index_in_threadgroup]] \
    , uint simd_width [[threads_per_simdgroup]]
#else
#define SIXEL_GPU_INLINE_ARGUMENTS
#endif

static float3 lso2_gpu_source(device const uchar *source,
    device const uchar *tail, uint i, constant Lso2GpuParams &p)
{
    device const packed_uchar3 *head = (device const packed_uchar3 *)source;
    device const packed_uchar3 *staged = (device const packed_uchar3 *)tail;
    return lso2_gpu_opaque_frame || i < p.source_split ? float3(head[i]) :
        float3(staged[i - p.source_split]);
}

/* Accel: DITHER-LSO2 metal */
kernel void lso2_gpu_initialize(device const uchar *source [[buffer(0)]],
    device const uchar *tail [[buffer(19)]],
    constant uchar *palette [[buffer(1)]],
    device uint4 *a [[buffer(2)]],
    constant Lso2GpuParams &p [[buffer(4)]],
    device const uchar *transparent [[buffer(8)]],
    device uchar *result [[buffer(11)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    LSO2_GPU_QUERY_BUFFERS
    uint i [[thread_position_in_grid]] SIXEL_GPU_INLINE_ARGUMENTS)
{
    float3 query;
    uint best;

#if SIXEL_GPU_INLINE_LOOKUP
    threadgroup uchar candidates[BLOCKCULL_INLINE_SCRATCH];
    bool inside = i < p.width * p.height;
    bool active = inside && !lso2_gpu_hidden(transparent, i, p);

    query = active ? lso2_gpu_source(source, tail, i, p)
                   : float3(0.f);
    best = lookup_rgb8_fractional_simd(query, active, palette, p.ncolors,
        candidates, simd_lane, simd_group, simd_width);
    if (!inside) return;
    if (!active) {
        lso2_gpu_write_state(a, result, i, float3(0.f), 0u);
        return;
    }
#else
    if (i >= p.width*p.height) return;
#if LSO2_GPU_BATCH
    if (p.batch_stage == 1) {
        queries[i] = lso2_gpu_hidden(transparent, i, p) ? float4(0.f) :
            float4(lso2_gpu_source(source, tail, i, p), 1.f);
        return;
    }
#endif
    if (lso2_gpu_hidden(transparent, i, p)) {
        lso2_gpu_write_state(a, result, i, float3(0.f), 0u);
        return;
    }
    query = lso2_gpu_source(source, tail, i, p);
    best = LSO2_GPU_LOOKUP(query, i);
#endif
    if (best >= p.ncolors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        lso2_gpu_write_state(a, result, i, float3(0.f), 0u);
        return;
    }
    uint code = lso2_gpu_color_code(palette, best);
    lso2_gpu_write_state(a, result, i, query - lso2_gpu_code_color(code), code);
}

/* Accel: DITHER-LSO2 metal */
kernel void lso2_gpu_iterate(device const uchar *source [[buffer(0)]],
    device const uchar *tail [[buffer(19)]],
    constant uchar *palette [[buffer(1)]],
    device uint4 *a [[buffer(2)]],
    device uint4 *b [[buffer(3)]],
    constant Lso2GpuParams &p [[buffer(4)]],
    constant uchar *phase [[buffer(5)]],
    constant uint *positions [[buffer(6)]],
    constant float *weights [[buffer(7)]],
    device const uchar *transparent [[buffer(8)]],
    device uchar *result [[buffer(11)]],
    device uchar *skip [[buffer(15)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    LSO2_GPU_QUERY_BUFFERS
    uint lane [[thread_position_in_grid]] SIXEL_GPU_INLINE_ARGUMENTS)
{
    uint tile, position, i, best, earlier = 0u;
    int x, y;
    float3 incoming, query, previous;
    float3 updated;
    uint code;
    uint4 state;

#if LSO2_GPU_BATCH
    if (lane >= p.width*p.height) return;
    x = int(lane % p.width); y = int(lane / p.width);
    if (phase[(uint(y)&63)*64+(uint(x)&63)] != p.step%4) {
        if (p.batch_stage == 1) queries[lane] = float4(0.f);
        return;
    }
#else
    tile = lane / 1024;
    position = positions[(p.step % 4)*1024 + lane % 1024];
    earlier = position >> 12u;
    position &= 4095u;
    x = int((tile % p.tiles_x)*64 + position % 64);
    y = int((tile / p.tiles_x)*64 + position / 64);
#endif
#if SIXEL_GPU_INLINE_LOOKUP
    threadgroup uchar candidates[BLOCKCULL_INLINE_SCRATCH];
    bool inside = x < int(p.width) && y < int(p.height);
    i = inside ? uint(y) * p.width + uint(x) : 0u;
    bool active = inside && !lso2_gpu_hidden(transparent, i, p);
    query = float3(0.f);
#else
    if (x >= int(p.width) || y >= int(p.height)) return;
    i = uint(y)*p.width + uint(x);
    bool active = !lso2_gpu_hidden(transparent, i, p);
#endif
    updated = float3(0.f);
    code = 0u;
    if (active) {
#if LSO2_GPU_BATCH
        if (p.batch_stage == 1) {
#endif
        // All six taps are in the source when the largest offsets fit.
        if (y >= 4 && x >= 4 && x < int(p.width) - 4) {
            incoming = lso2_gpu_incoming<true>(a, b, phase, weights,
                                              x, y, earlier, p);
        } else {
            incoming = lso2_gpu_incoming<false>(a, b, phase, weights,
                                               x, y, earlier, p);
        }
        query = clamp(lso2_gpu_source(source, tail, i, p)
            + incoming, 0.f, 255.f);
        /* This pixel belongs to the current phase, so its previous
         * index and residual always come from the preceding cycle. */
        if (lso2_gpu_opaque_frame) {
            previous = lso2_gpu_read_residual(p.step < 4u ? a : b, i) +
                lso2_gpu_color(palette, result[i]);
        } else {
            state = p.step < 4u ? a[i] : b[i];
            previous = as_type<float3>(state.xyz) +
                lso2_gpu_code_color(state.w);
        }
        query = previous + (query - previous);
#if LSO2_GPU_BATCH
            queries[i] = float4(query,1.f);
            return;
        }
        query = queries[i].xyz;
#endif
#if SIXEL_GPU_INLINE_LOOKUP
    }
    best = lookup_rgb8_fractional_simd(query, active, palette, p.ncolors,
        candidates, simd_lane, simd_group, simd_width);
    if (!inside) return;
    if (active) {
#else
        best = LSO2_GPU_LOOKUP(query, i);
#endif
        if (best >= p.ncolors) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        } else {
            code = lso2_gpu_color_code(palette, best);
            updated = query - lso2_gpu_code_color(code);
        }
    }
#if LSO2_GPU_BATCH
    if (p.batch_stage == 1) { queries[i] = float4(0.f); return; }
#endif
    /* The previous index is part of LSO2 state during both cycles.
     * Ordinary output can still publish its final planes in this cycle. */
    if ((lso2_gpu_opaque_frame || p.fused_output) && p.step >= 4u) {
        result[i] = uchar(active ? (code >> 24u) : p.keycolor);
        skip[i] = uchar(!active);
        if (p.step == 7u) return;
    }
    /* Earlier phases read new generations; this phase reads the old one.
     * No thread can read another same-phase thread's incomplete write. */
    device uint4 *next = p.step < 4u ? b : a;
    lso2_gpu_write_state(next, result, i, updated, code);
}

/* The delta gate compares the same corrected query as ordinary refresh. */
static uint lso2_gpu_threshold(uint i, float3 delta,
    constant Lso2GpuParams &p, constant uint *levels)
{
    uint x, y, cell, selected, flags, spatial;

    if (p.columns == 0u) return p.threshold;
    x = i % p.width;
    y = i / p.width;
    cell = p.tiled != 0u ? (y & 63u) * 64u + (x & 63u)
        : (((y + 1u) * p.rows - 1u) / p.height) * p.columns
            + ((x + 1u) * p.columns - 1u) / p.width;
    if (p.variable != 0u && (p.tiled == 2u || p.tiled == 3u)) {
        selected = (levels[cell / 4u] >> (8u * (cell % 4u))) & 255u;
        if (selected == 255u) return p.threshold;
        flags = selected & 192u;
        selected &= 63u;
        if (flags != 0u) {
            spatial = (((y + 1u) * 64u - 1u) / p.height) * 64u
                + ((x + 1u) * 64u - 1u) / p.width;
            if ((p.selection[spatial / 32u] & (1u << (spatial % 32u))) != 0u) {
                if ((flags & 128u) != 0u) selected = 8u;
                if ((flags & 64u) != 0u && (p.tiled == 2u ||
                        abs(dot(delta, float3(54.0, 183.0, 19.0))) <= 1024.0))
                    selected = 16u;
            }
        }
        return min(p.threshold, selected);
    }
    if ((p.selection[cell / 32u] & (1u << (cell % 32u))) == 0u)
        return p.threshold;
    selected = p.variable != 0u
        ? (levels[cell / 4u] >> (8u * (cell % 4u))) & 255u
        : p.selected_threshold;
    return min(p.threshold, selected);
}

/* Accel: DITHER-LSO2 metal */
kernel void lso2_gpu_finish(constant uchar *palette [[buffer(1)]],
    device const uint4 *a [[buffer(2)]],
    constant Lso2GpuParams &p [[buffer(4)]],
    device const uchar *transparent [[buffer(8)]],
    device const uchar *retained [[buffer(9)]],
    device const uchar *valid [[buffer(10)]],
    device uchar *result [[buffer(11)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    device uchar *skip [[buffer(15)]],
    constant uint *levels [[buffer(18)]],
    LSO2_GPU_QUERY_BUFFERS
    uint i [[thread_position_in_grid]])
{
    uint best, code, threshold, r;
    float3 query, old, gap, fresh;
    float old_distance, new_distance;
    bool within;

    if (i >= p.width*p.height) return;
#if LSO2_GPU_BATCH
    if (p.batch_stage == 1) {
        queries[i] = transparent[i] ? float4(0.f) :
            float4(as_type<float3>(a[i].xyz) +
                lso2_gpu_code_color(a[i].w), 1.f);
        return;
    }
#endif
    best = (a[i].w >> 24u);
    code = 0;
    if (transparent[i]) {
        code = 1;
    } else if (p.delta && valid[lso2_gpu_retained(i, p)]) {
        /* Reconstruct the solved fractional query. Retained history is
         * consulted only now and never seeds a later frame's diffusion. */
        fresh = lso2_gpu_color(palette,best);
        query = as_type<float3>(a[i].xyz) + fresh;
        best = LSO2_GPU_LOOKUP(query, i);
        if (best >= p.ncolors) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
            return;
        }
        fresh = lso2_gpu_color(palette,best);
        r = lso2_gpu_retained(i, p);
        old = float3(retained[3*r],retained[3*r+1],retained[3*r+2]);
        gap = abs(query-old);
        threshold = lso2_gpu_threshold(i, query - old, p, levels);
        within = all(gap <= float(threshold));
        if (p.metric == 2)
            within = dot(gap*gap,float3(2.f,4.f,1.f))
                <= 7.f*float(threshold)*float(threshold);
        old_distance = dot(query-old,query-old);
        new_distance = dot(query-fresh,query-fresh);
        if (within) code = any(gap != 0.f) ? 3 : 1;
        else if (old_distance <= new_distance) code = 1;
    }
    result[i] = uchar(code ? p.keycolor : best);
    skip[i] = uchar(code);
}

/* Preserve both the iterative index and the reconstructed-query choice.
 * The second state plane is dead after eight passes and owns the latter.
 * This kernel finishes the lookup lease before any history is acquired. */
/* Accel: DITHER-LSO2 metal */
kernel void lso2_gpu_solve_tail(constant uchar *palette [[buffer(1)]],
    device const uint4 *a [[buffer(2)]],
    device uint4 *b [[buffer(3)]],
    constant Lso2GpuParams &p [[buffer(4)]],
    device const uchar *transparent [[buffer(8)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    LSO2_GPU_QUERY_BUFFERS
    uint i [[thread_position_in_grid]])
{
    float3 query;
    uint best;

    if (i >= p.width*p.height) return;
#if LSO2_GPU_BATCH
    if (p.batch_stage == 1) {
        queries[i] = transparent[i] ? float4(0.f) :
            float4(as_type<float3>(a[i].xyz) +
                lso2_gpu_code_color(a[i].w), 1.f);
        return;
    }
#endif
    if (transparent[i]) return;
    query = as_type<float3>(a[i].xyz) +
        lso2_gpu_code_color(a[i].w);
    best = LSO2_GPU_LOOKUP(query, i);
    if (best >= p.ncolors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        return;
    }
    b[i] = uint4(as_type<uint3>(query), lso2_gpu_color_code(palette, best));
}

/* Accel: DITHER-LSO2 metal */
kernel void lso2_gpu_resolve(constant uchar *palette [[buffer(1)]],
    device const uint4 *a [[buffer(2)]],
    device const uint4 *b [[buffer(3)]],
    constant Lso2GpuParams &p [[buffer(4)]],
    device const uchar *transparent [[buffer(8)]],
    device const uchar *retained [[buffer(9)]],
    device const uchar *valid [[buffer(10)]],
    device uchar *result [[buffer(11)]],
    device uchar *skip [[buffer(15)]],
    constant uint *levels [[buffer(18)]],
    uint i [[thread_position_in_grid]])
{
    uint best, code, threshold, r;
    float3 query, old, gap, fresh;
    float old_distance, new_distance;
    bool within;

    if (i >= p.width*p.height) return;
    best = (a[i].w >> 24u);
    code = 0;
    if (transparent[i]) {
        code = 1;
    } else if (p.delta && valid[lso2_gpu_retained(i, p)]) {
        /* The ready solution owns q and j; no lookup is needed here. */
        query = as_type<float3>(b[i].xyz);
        best = (b[i].w >> 24u);
        fresh = lso2_gpu_color(palette,best);
        r = lso2_gpu_retained(i, p);
        old = float3(retained[3*r],retained[3*r+1],retained[3*r+2]);
        gap = abs(query-old);
        threshold = lso2_gpu_threshold(i, query - old, p, levels);
        within = all(gap <= float(threshold));
        if (p.metric == 2)
            within = dot(gap*gap,float3(2.f,4.f,1.f))
                <= 7.f*float(threshold)*float(threshold);
        old_distance = dot(query-old,query-old);
        new_distance = dot(query-fresh,query-fresh);
        if (within) code = any(gap != 0.f) ? 3 : 1;
        else if (old_distance <= new_distance) code = 1;
    }
    result[i] = uchar(code ? p.keycolor : best);
    skip[i] = uchar(code);
}
