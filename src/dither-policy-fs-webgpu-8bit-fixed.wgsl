// SPDX-License-Identifier: MIT
// Accel: DITHER-FS webgpu
fn perturb_mix(value: u32) -> u32 {
    var h = (value ^ (value >> 16u)) * 0x7feb352du;
    h = (h ^ (h >> 15u)) * 0x846ca68bu;
    return h ^ (h >> 16u);
}

// Gather the sender's RGB8 coefficient. The other tap in its pair uses
// the opposite delta, preserving the pair's total share.
fn sender_weight(x: u32, y: u32, tap: u32) -> f32 {
    let pair = tap & 1u;
    let amp = select(params.perturb_amp0, params.perturb_amp1, pair != 0u);
    if (amp == 0u) { return weights[tap]; }
    var h = perturb_mix(x + params.perturb_seed * 0x9e3779b9u);
    h = perturb_mix(h + y);
    h = perturb_mix(h + (pair + 1u) * 0x9e3779b9u);
    let delta = ((i32(h >> 16u) - 32768) * i32(amp)) / 32768;
    return weights[tap] + f32(select(delta, -delta, tap >= 2u)) / 4096.0;
}

// Preserve the direction of the incoming correction when any component
// reaches a soft limit. WGSL round uses nearest-even at half integers.
fn candidate(x: i32, y: i32, source: vec3f) -> vec3f {
    var incoming = vec3f(0);
    for (var tap = 0u; tap < tap_count; tap++) {
        let sy = y - dy[tap];
        let sx = x - direction(sy) * dx[tap];
        incoming += sender(sx, sy).xyz * sender_weight(u32(sx), u32(sy), tap);
    }
    if (dot(incoming, incoming) < params.deadzone * params.deadzone) {
        return source;
    }
    let value = source + incoming;
    if (params.clamp_policy == 3u) { return round(value); }
    if (params.clamp_policy == 2u) {
        return round(clamp(value, vec3f(0), vec3f(255)));
    }
    var scale = 1.0;
    for (var c = 0u; c < 3u; c++) {
        if (value[c] < params.lower) {
            scale = min(scale, (params.lower - source[c]) / incoming[c]);
        } else if (value[c] > params.upper) {
            scale = min(scale, (params.upper - source[c]) / incoming[c]);
        }
    }
    return round(source + incoming * scale);
}

fn diffuse_query(value: vec3f) -> vec3f { return clamp(value, vec3f(0), vec3f(255)); }
