#!/bin/sh
# Verify 8K exhaustive Jarvis–Judice–Ninke lookup borrows the source and uses three work rows.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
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
set -- -.float32 -Goffload -Wsrgb -Xsrgb -Fnone -p8 -djajuni \
    --lookup-policy=none -4full-frame -5soft \
    -Qkmeans:backend=gpu:mapping=uniform:inittype=pca:binbits=8:iter=1 \
    -_none -aoff -=greedy:global_budget=2
# Generate the complete raster without a temporary image or huge shell variable.
raster='BEGIN {
    printf "P6\n7680 4320\n255\n"
    for (x = 0; x < 7680; x++) {
        v = int(x / 120)
        row = row sprintf("%c%c%c", 13 + v, 10 + (29 + v * 3) % 228, \
                          10 + (41 + v * 5) % 226)
    }
    for (y = 0; y < 4320; y++)
        printf "%s", row
}'
reference=$(LC_ALL=C "${AWK:-awk}" "$raster" |
    SIXEL_TRACE_TOPIC=kmeans_backend,dither_contract SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -o "${ARTIFACT_LOCAL_DIR}/cpu.six" "$@" 2>&1) || {
    printf '%s\n' 'not ok 1 - 8K CPU reference encode failed'
    printf '%s\n' "$reference" >&2
    exit 0
}
trace=$(LC_ALL=C "${AWK:-awk}" "$raster" |
    SIXEL_TRACE_TOPIC=kmeans_backend,dither_contract SIXEL_KMEANS_GPU_PROFILE='' \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -o "${ARTIFACT_LOCAL_DIR}/metal.six" "$@" 2>&1) || {
    printf '%s\n' 'not ok 1 - 8K Metal encode failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMSOFTBINQ31METAL1|samples=33177600|'*'|replayed_bins=0|'*'|batches=507|'*) true ;;
    *) false ;;
esac || {
    printf '%s\n' 'not ok 1 - expected 507 Metal batches without CPU aggregation'
    printf '%s\n' "$trace" >&2
    exit 0
}
shared='LSXFP32APPLY1|backend=cpu|lookup=none|input=shared|frame_copy_bytes=0|dither=jajuni|work_bytes_per_band=276480|width=7680|height=4320'
case "$reference/$trace" in
    *"$shared"*/*"$shared"*) true ;;
    *) false ;;
esac || {
    printf '%s\n' 'not ok 1 - expected borrowed FP32 source and three work rows per Jarvis–Judice–Ninke band'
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
cmp "${ARTIFACT_LOCAL_DIR}/cpu.six" "${ARTIFACT_LOCAL_DIR}/metal.six" || {
    printf '%s\n' 'not ok 1 - 8K SIXEL byte streams differ'
    exit 0
}
printf '%s\n' 'ok 1 - 8K exhaustive Jarvis–Judice–Ninke borrows FP32 pixels and preserves CPU output'
exit 0
