#!/bin/sh
# Shared 8K masked exhaustive FS comparison. The caller owns the TAP plan.
test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    printf '%s\n' 'ok 1 # SKIP requires img2sixel and Metal'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-available || probe_status=$?
test "$probe_status" -ne 77 || {
    printf '%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$probe_status" -eq 0 || {
    printf '%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
test -d "${ARTIFACT_LOCAL_DIR}" || mkdir -p "${ARTIFACT_LOCAL_DIR}" || {
    printf '%s\n' 'not ok 1 - cannot create SIXEL comparison directory'
    exit 0
}
shared="LSXFP32APPLY1|backend=cpu|lookup=none|input=shared|frame_copy_bytes=0|dither=fs|work_bytes_per_band=184320|width=7680|height=4320"
set -- -.float32 -Goffload -Wsrgb -Xsrgb -Fnone -p8 -dfs -Lbuiltin! --alpha-policy=keep \
    --lookup-policy=none -4full-frame -5soft \
    "-Qkmeans:backend=gpu:mapping=uniform:inittype=pca:binbits=${masked_binbits:-8}:iter=1" \
    -_none -=greedy:global_budget=2 "$@"
# Generate a top-origin RLE TGA without an intermediate image file.
raster='BEGIN {
    printf "%c%c%c", 0, 0, 10
    for (i = 3; i < 12; i++)
        printf "%c", 0
    printf "%c%c%c%c%c%c", 0, 30, 224, 16, 32, 40
    for (y = 0; y < 12; y++) {
        for (v = 0; v < 64; v++) {
            alpha[y,v] = (v + int(y / 3)) % 4 == 0 ? 0 : ((v + y) % 7 == 0 ? 129 : 255)
            packet[y,v] = sprintf("%c%c%c%c", 247,
                13 + (41 + v * 11 + y * 7) % 230,
                12 + (29 + v * 7 + y * 5) % 231,
                10 + (13 + v * 3 + y * 3) % 235)
        }
    }
    # Print alpha directly because BSD awk truncates sprintf at NUL.
    for (y = 0; y < 4320; y++)
        for (v = 0; v < 64; v++)
            printf "%s%c", packet[y % 12,v], alpha[y % 12,v]
}'
reference=$(LC_ALL=C "${AWK:-awk}" "$raster" |
    SIXEL_TRACE_TOPIC=kmeans_backend,dither_contract,palette_contract SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -o "${ARTIFACT_LOCAL_DIR}/cpu.six" "$@" 2>&1) || {
    printf '%s\n' 'not ok 1 - 8K CPU reference encode failed'
    printf '%s\n' "$reference" >&2
    exit 0
}
trace=$(LC_ALL=C "${AWK:-awk}" "$raster" |
    SIXEL_TRACE_TOPIC=kmeans_backend,dither_contract,palette_contract SIXEL_KMEANS_GPU_PROFILE='' \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -o "${ARTIFACT_LOCAL_DIR}/metal.six" "$@" 2>&1) || {
    printf '%s\n' 'not ok 1 - 8K Metal encode failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
test "${masked_icc-}" != 1 ||
    test "${trace#*'LSXICC1|stage=clustering-samples|input=shared-masked'*"LSXBSTAT1|bits=${masked_binbits:-8}|source_points=24883200|"}" != "$trace" || {
    printf '%s\n' 'not ok 1 - expected shared ICC input and visible-only binning'
    printf '%s\n' "$trace" >&2
    exit 0
}
test -z "${masked_reference_slots-}" ||
    test "${trace#*"LSXBSPARSE1|bits=${masked_binbits:-8}|"*"|slots=8192|reference_slots=${masked_reference_slots}"}" != "$trace" || {
    printf '%s\n' 'not ok 1 - expected sparse bins in CPU reference slot order'
    printf '%s\n' "$trace" >&2
    exit 0
}
test -z "${masked_reference_slots-}" ||
    test "${trace#*'LSXKMSOFTBINICCMETAL1|samples=24883200|'*'|replayed_bins=0|'}" != "$trace" || {
    printf '%s\n' 'not ok 1 - expected complete Metal ICC reduction'
    printf '%s\n' "$trace" >&2
    exit 0
}
test "${masked_icc-}" = 1 ||
    test "${trace#*'LSXKMSOFTBINQ31METAL1|samples=24883200|'*'|replayed_bins=0|'*'|batches=380|'}" != "$trace" || {
    printf '%s\n' 'not ok 1 - expected 380 Metal batches of visible samples without CPU aggregation'
    printf '%s\n' "$trace" >&2
    exit 0
}
test "${reference#*"$shared"}" != "$reference" &&
    test "${trace#*"$shared"}" != "$trace" || {
    printf '%s\n' 'not ok 1 - expected borrowed FP32 source with bounded work rows'
    printf '%s\n' "$reference" "$trace" >&2
    exit 0
}
reference_sse=${reference##*|sse=}
metal_sse=${trace##*|sse=}
test "$reference_sse" != "$reference" &&
    test "$metal_sse" != "$trace" &&
    test "${metal_sse%%|*}" = "${reference_sse%%|*}" || {
    printf '%s\n' 'not ok 1 - 8K FP64 objectives differ'
    printf '%s\n' "$reference" "$trace" >&2
    exit 0
}
test -s "${ARTIFACT_LOCAL_DIR}/metal.six" || {
    printf '%s\n' 'not ok 1 - 8K Metal SIXEL output is empty'
    exit 0
}
test "$(head -c 6 "${ARTIFACT_LOCAL_DIR}/metal.six")" = "$(printf '\033P0;1q')" || {
    printf '%s\n' 'not ok 1 - 8K masked SIXEL did not emit P2=1'
    exit 0
}
cmp "${ARTIFACT_LOCAL_DIR}/cpu.six" "${ARTIFACT_LOCAL_DIR}/metal.six" || {
    printf '%s\n' 'not ok 1 - 8K SIXEL byte streams differ'
    exit 0
}
printf '%s\n' 'ok 1 - 8K masked FS borrows FP32 pixels and preserves CPU output'
exit 0
