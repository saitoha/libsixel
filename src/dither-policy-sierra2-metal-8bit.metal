/* SPDX-License-Identifier: MIT */
/* two-row Sierra diffusion in four spatial phases and two cycles. k is a subpass,
 * never video time. This source is appended to the injected lookup program
 * at preparation. Each tap names the sender of an error contribution: dy
 * rows above, and dx columns behind it along the sender row's scan
 * direction. The carry follows the CPU kernel: deadzone, soft or hard
 * limiting and integer rounding of the corrected sample. */
struct Sierra2GpuParams {
    uint width, height, ncolors, step;
    uint tiles_x, keycolor, delta, threshold;
    uint metric, columns, rows, tiled, selected_threshold;
    uint selection[128];
    uint batch_stage;
    uint serpentine, clamp_hard;
    float deadzone, clamp_lower, clamp_upper;
    uint variable, fused_output, opaque, source_split;
    uint retained_stride, retained_x, retained_y;
};

constant int sierra2_gpu_dx[7] = { 1, 2, -2, -1, 0, 1, 2 };
constant int sierra2_gpu_dy[7] = { 0, 0, 1, 1, 1, 1, 1 };
/* Weights over the kernel denominator 16. */
constant float sierra2_gpu_weights[7] = {
    4.f/16.f,
    3.f/16.f,
    1.f/16.f,
    2.f/16.f,
    3.f/16.f,
    2.f/16.f,
    1.f/16.f
};

static int sierra2_gpu_direction(int y, constant Sierra2GpuParams &p)
{
    return p.serpentine && (y & 1) ? -1 : 1;
}

/* Limit the corrected sample as the CPU carry limiter does: scale the whole
 * correction until every channel lies within the soft bounds, preserving
 * its direction; hard clipping limits each channel independently. */
static float3 sierra2_gpu_carry(float3 source, float3 incoming,
    constant Sierra2GpuParams &p)
{
    float3 value;
    float scale;
    uint n;

    if (dot(incoming,incoming) < p.deadzone*p.deadzone) return source;
    value = source + incoming;
    if (p.clamp_hard) return rint(clamp(value, 0.f, 255.f));
    scale = 1.f;
    for (n = 0; n < 3; ++n) {
        if (value[n] < p.clamp_lower)
            scale = min(scale, (source[n]-p.clamp_lower)/(-incoming[n]));
        else if (value[n] > p.clamp_upper)
            scale = min(scale, (p.clamp_upper-source[n])/incoming[n]);
    }
    return rint(source + incoming*scale);
}

static float3 sierra2_gpu_color(constant uchar *palette, uint index)
{
    return float3(palette[3*index], palette[3*index+1], palette[3*index+2]);
}

static bool sierra2_gpu_hidden(device const uchar *transparent, uint i,
    constant Sierra2GpuParams &p)
{
    return !p.opaque && transparent[i] != 0;
}

static float3 sierra2_gpu_send(device const packed_float3 *a,
    device const packed_float3 *b, constant uchar *phase, int x, int y,
    uint tap, uint earlier, constant Sierra2GpuParams &p)
{
    uint i;

    if (x < 0 || y < 0 || x >= int(p.width) || y >= int(p.height))
        return float3(0.f);
    i = uint(y)*p.width + uint(x);
#if SIERRA2_GPU_BATCH
    uint ready = phase[(uint(y) & 63u) * 64u + (uint(x) & 63u)] < p.step % 4u;
#else
    (void)phase;
    uint ready = (earlier >> tap) & 1u;
#endif
    uint version = (p.step / 4u) ^ ready;
    return (version != 0u ? float3(b[i]) : float3(a[i]))
        * sierra2_gpu_weights[tap];
}

static float3 sierra2_gpu_source(device const uchar *source,
    device const uchar *tail, uint i, constant Sierra2GpuParams &p)
{
    device const uchar *rgb = i < p.source_split ? source + 3u * i
        : tail + 3u * (i - p.source_split);
    return float3(rgb[0], rgb[1], rgb[2]);
}

/* The rounded candidate carries the residual; lookup uses its byte
 * projection, as in the CPU carry path. */
static float3 sierra2_gpu_candidate(device const uchar *source,
    device const uchar *tail,
    device const packed_float3 *a, device const packed_float3 *b,
    constant uchar *phase, int x, int y, uint earlier,
    constant Sierra2GpuParams &p)
{
    float3 incoming;
    uint i, tap;
    int sender;

    i = uint(y)*p.width + uint(x);
    incoming = float3(0.f);
#if !SIERRA2_GPU_BATCH
    if (x >= 2 && x < int(p.width) - 2 && y >= 1) {
#pragma clang fp contract(off)
        // The stencil fits within the frame, so only generation varies.
        int direction = sierra2_gpu_direction(y, p);
        int previous = sierra2_gpu_direction(y - 1, p);
        uint cycle = p.step / 4u;
#pragma clang loop unroll(full)
        for (tap = 0; tap < 7u; ++tap) {
            int dy = sierra2_gpu_dy[tap];
            int dx = sierra2_gpu_dx[tap] * (dy == 1 ? previous : direction);
            uint from = i - uint(dy) * p.width - uint(dx);
            uint version = cycle ^ ((earlier >> tap) & 1u);
            device const packed_float3 *state = version != 0u ? b : a;
            incoming += float3(state[from]) * sierra2_gpu_weights[tap];
        }
    } else
#endif
    {
#pragma clang loop unroll(full)
        for (tap = 0; tap < 7u; ++tap) {
            sender = y - sierra2_gpu_dy[tap];
            incoming += sierra2_gpu_send(a,b,phase,
                x - sierra2_gpu_direction(sender, p) * sierra2_gpu_dx[tap],
                sender, tap, earlier, p);
        }
    }
    return sierra2_gpu_carry(sierra2_gpu_source(source, tail, i, p),
        incoming, p);
}

#if SIERRA2_GPU_BATCH
#define SIERRA2_GPU_QUERY_BUFFERS \
    device float4 *queries [[buffer(16)]], \
    device const uint *indexes [[buffer(17)]],
#define SIERRA2_GPU_LOOKUP(q, i) indexes[i]
#else
#define SIERRA2_GPU_QUERY_BUFFERS
#define SIERRA2_GPU_LOOKUP(q, i) lookup_rgb8_fractional(q, palette, p.ncolors, \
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

/* Accel: DITHER-SIERRA2 metal */
kernel void sierra2_gpu_initialize(device const uchar *source [[buffer(0)]],
    device const uchar *tail [[buffer(19)]],
    constant uchar *palette [[buffer(1)]],
    device packed_float3 *a [[buffer(2)]],
    constant Sierra2GpuParams &p [[buffer(4)]],
    device const uchar *transparent [[buffer(8)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    SIERRA2_GPU_QUERY_BUFFERS
    uint i [[thread_position_in_grid]] SIXEL_GPU_INLINE_ARGUMENTS)
{
    float3 query;
    uint best;

#if SIXEL_GPU_INLINE_LOOKUP
    threadgroup uchar candidates[BLOCKCULL_INLINE_SCRATCH];
    bool inside = i < p.width * p.height;
    bool active = inside && !sierra2_gpu_hidden(transparent, i, p);

    query = active ? sierra2_gpu_source(source, tail, i, p)
                   : float3(0.f);
    best = lookup_rgb8_fractional_simd(query, active, palette, p.ncolors,
        candidates, simd_lane, simd_group, simd_width);
    if (!inside) return;
    if (!active) { a[i] = packed_float3(0.f); return; }
#else
    if (i >= p.width*p.height) return;
#if SIERRA2_GPU_BATCH
    if (p.batch_stage == 1) {
        queries[i] = sierra2_gpu_hidden(transparent, i, p) ? float4(0.f) :
            float4(sierra2_gpu_source(source, tail, i, p), 1.f);
        return;
    }
#endif
    if (sierra2_gpu_hidden(transparent, i, p)) {
        a[i] = packed_float3(0.f);
        return;
    }
    query = sierra2_gpu_source(source, tail, i, p);
    best = SIERRA2_GPU_LOOKUP(query, i);
#endif
    if (best >= p.ncolors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        a[i] = packed_float3(0.f);
        return;
    }
    a[i] = packed_float3(query - sierra2_gpu_color(palette, best));
}

/* Accel: DITHER-SIERRA2 metal */
kernel void sierra2_gpu_iterate(device const uchar *source [[buffer(0)]],
    device const uchar *tail [[buffer(19)]],
    constant uchar *palette [[buffer(1)]],
    device packed_float3 *a [[buffer(2)]],
    device packed_float3 *b [[buffer(3)]],
    constant Sierra2GpuParams &p [[buffer(4)]],
    constant uchar *phase [[buffer(5)]],
    constant uint *positions [[buffer(6)]],
    device const uchar *transparent [[buffer(8)]],
    device uchar *result [[buffer(11)]],
    device uchar *skip [[buffer(15)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    SIERRA2_GPU_QUERY_BUFFERS
    uint lane [[thread_position_in_grid]] SIXEL_GPU_INLINE_ARGUMENTS)
{
    uint tile, position, i, best, earlier = 0u;
    int x, y;
    float3 query, candidate, residual;
    bool hidden;

#if SIERRA2_GPU_BATCH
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
    bool active = inside && !sierra2_gpu_hidden(transparent, i, p);

    candidate = active
        ? sierra2_gpu_candidate(source, tail, a, b, phase, x, y,
                                 earlier, p)
                       : float3(0.f);
    query = clamp(candidate, 0.f, 255.f);
    best = lookup_rgb8_fractional_simd(query, active, palette, p.ncolors,
        candidates, simd_lane, simd_group, simd_width);
    if (!inside) return;
    hidden = !active;
    if (hidden) best = 0u;
    residual = float3(0.f);
    if (active) {
        if (best >= p.ncolors) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
            best = 0u;
        } else {
            residual = candidate - sierra2_gpu_color(palette, best);
        }
    }
#else
    if (x >= int(p.width) || y >= int(p.height)) return;
    i = uint(y)*p.width + uint(x);
    residual = float3(0.f);
    best = 0u;
    hidden = sierra2_gpu_hidden(transparent, i, p);
    if (!hidden) {
        /* Both batch stages read the same unchanged generations, so the
         * second stage recomputes the candidate the first one queried. */
        candidate = sierra2_gpu_candidate(source, tail, a, b, phase,
                                          x, y, earlier, p);
        query = clamp(candidate, 0.f, 255.f);
#if SIERRA2_GPU_BATCH
        if (p.batch_stage == 1) {
            queries[i] = float4(query,1.f);
            return;
        }
#endif
        best = SIERRA2_GPU_LOOKUP(query, i);
        if (best >= p.ncolors) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
            best = 0u;
        } else {
            residual = candidate - sierra2_gpu_color(palette, best);
        }
    }
#if SIERRA2_GPU_BATCH
    if (p.batch_stage == 1) { queries[i] = float4(0.f); return; }
#endif
#endif
    if (p.step >= 4u) {
        /* The second cycle publishes each solved index once. Deferred
         * output keeps it until resolve, even if no history is available. */
        if (p.fused_output && hidden) {
            result[i] = uchar(p.keycolor);
            skip[i] = 1;
        } else {
            result[i] = uchar(best);
            if (p.fused_output) skip[i] = 0;
        }
        /* Only retained output can read the last dispatch's residuals. */
        if (p.fused_output && p.step == 7u) return;
    }
    /* Earlier phases read new generations; this phase reads the old one.
     * No thread can read another same-phase thread's incomplete write. */
    if (((p.step / 4) + 1) & 1) b[i] = packed_float3(residual);
    else a[i] = packed_float3(residual);
}

static uint sierra2_gpu_retained(uint i, constant Sierra2GpuParams &p)
{
    return (i / p.width + p.retained_y) * p.retained_stride +
        i % p.width + p.retained_x;
}

/* The delta gate compares the same corrected query as ordinary refresh. */
static uint sierra2_gpu_threshold(uint i, float3 delta,
    constant Sierra2GpuParams &p, constant uint *levels)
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

/* Accel: DITHER-SIERRA2 metal */
kernel void sierra2_gpu_finish(constant uchar *palette [[buffer(1)]],
    device const packed_float3 *a [[buffer(2)]],
    constant Sierra2GpuParams &p [[buffer(4)]],
    device const uchar *transparent [[buffer(8)]],
    device const uchar *retained [[buffer(9)]],
    device const uchar *valid [[buffer(10)]],
    device uchar *result [[buffer(11)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    device uchar *skip [[buffer(15)]],
    constant uint *levels [[buffer(18)]],
    SIERRA2_GPU_QUERY_BUFFERS
    uint i [[thread_position_in_grid]])
{
    uint best, code, threshold, r;
    float3 query, old, gap, fresh;
    float old_distance, new_distance;
    bool within;

    if (i >= p.width*p.height) return;
#if SIERRA2_GPU_BATCH
    if (p.batch_stage == 1) {
        queries[i] = transparent[i] ? float4(0.f) :
            float4(clamp(float3(a[i]) +
                sierra2_gpu_color(palette, uint(result[i])),
                0.f, 255.f),1.f);
        return;
    }
#endif
    best = uint(result[i]);
    code = 0;
    if (transparent[i]) {
        code = 1;
    } else if (p.delta && valid[r = sierra2_gpu_retained(i, p)]) {
        /* Reconstruct the solved fractional query. Retained history is
         * consulted only now and never seeds a later frame's diffusion. */
        fresh = sierra2_gpu_color(palette,best);
        query = clamp(float3(a[i]) + fresh, 0.f, 255.f);
        best = SIERRA2_GPU_LOOKUP(query, i);
        if (best >= p.ncolors) {
            atomic_store_explicit(invalid, 1u, memory_order_relaxed);
            return;
        }
        fresh = sierra2_gpu_color(palette,best);
        old = float3(retained[3*r], retained[3*r+1], retained[3*r+2]);
        gap = abs(query-old);
        threshold = sierra2_gpu_threshold(i, query - old, p, levels);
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

/* Preserve the iterative index in result and store the reconstructed
 * query and its index in the second residual plane and skip, respectively.
 * This kernel finishes the lookup lease before any history is acquired. */
/* Accel: DITHER-SIERRA2 metal */
kernel void sierra2_gpu_solve_tail(constant uchar *palette [[buffer(1)]],
    device const packed_float3 *a [[buffer(2)]],
    device packed_float3 *b [[buffer(3)]],
    constant Sierra2GpuParams &p [[buffer(4)]],
    device const uchar *transparent [[buffer(8)]],
    device const uchar *result [[buffer(11)]],
    device uchar *skip [[buffer(15)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    SIERRA2_GPU_QUERY_BUFFERS
    uint i [[thread_position_in_grid]])
{
    float3 query;
    uint best;

    if (i >= p.width*p.height) return;
#if SIERRA2_GPU_BATCH
    if (p.batch_stage == 1) {
        queries[i] = transparent[i] ? float4(0.f) :
            float4(clamp(float3(a[i]) +
                sierra2_gpu_color(palette, uint(result[i])),
                0.f, 255.f),1.f);
        return;
    }
#endif
    if (transparent[i]) return;
    best = uint(result[i]);
    query = clamp(float3(a[i]) + sierra2_gpu_color(palette, best),
        0.f, 255.f);
    best = SIERRA2_GPU_LOOKUP(query, i);
    if (best >= p.ncolors) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        return;
    }
    b[i] = packed_float3(query);
    skip[i] = uchar(best);
}

/* Accel: DITHER-SIERRA2 metal */
kernel void sierra2_gpu_resolve(constant uchar *palette [[buffer(1)]],
    device const packed_float3 *b [[buffer(3)]],
    constant Sierra2GpuParams &p [[buffer(4)]],
    device const uchar *transparent [[buffer(8)]],
    device const uchar *retained [[buffer(9)]],
    device const uchar *valid [[buffer(10)]],
    device uchar *result [[buffer(11)]],
    device uchar *skip [[buffer(15)]],
    constant uint *levels [[buffer(18)]],
    device const uchar *solved_indexes [[buffer(20)]],
    device const uchar *solved_candidates [[buffer(21)]],
    uint i [[thread_position_in_grid]])
{
    uint best, code, threshold, r;
    float3 query, old, gap, fresh;
    float old_distance, new_distance;
    bool within;

    if (i >= p.width*p.height) return;
    best = uint(solved_indexes[i]);
    code = 0;
    if (transparent[i]) {
        code = 1;
    } else if (p.delta && valid[r = sierra2_gpu_retained(i, p)]) {
        /* The ready solution owns q and j; no lookup is needed here. */
        query = float3(b[i]);
        best = uint(solved_candidates[i]);
        fresh = sierra2_gpu_color(palette,best);
        old = float3(retained[3*r], retained[3*r+1], retained[3*r+2]);
        gap = abs(query-old);
        threshold = sierra2_gpu_threshold(i, query - old, p, levels);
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
