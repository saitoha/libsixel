#!/bin/sh
# Verify 8-bit expanded ICC soft bins with masked 8K cover and shared FS rows.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
set -- '-aedges:Wsoft:V1' "-Wicc:${TOP_SRCDIR}/tests/data/color-numeric/narrow-p3-cluster.icc" -Xauto
test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP requires img2sixel and Metal'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-available || probe_status=$?
test "$probe_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$probe_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
test -d "${ARTIFACT_LOCAL_DIR}" || mkdir -p "${ARTIFACT_LOCAL_DIR}" || {
    printf '\n%s\n' 'not ok 1 - cannot create SIXEL comparison directory'
    exit 0
}
shared="LSXFP32APPLY1|backend=cpu|lookup=none|input=shared|frame_copy_bytes=0|dither=fs|work_bytes_per_band=184320|width=7680|height=4320"
set -- -.float32 -Goffload -Wsrgb -Xsrgb -Fnone -p8 -dfs -Lbuiltin! --alpha-policy=keep \
    --lookup-policy=none -4full-frame -5soft \
    "-Qkmeans:backend=gpu:mapping=uniform:inittype=pca:binbits=8:iter=1" \
    -_none -=greedy:global_budget=2 "$@"
# Generate a top-origin RLE TGA without an intermediate image file.
printf '%s\n' '# 8K encode with CPU palette stages' >&2
reference=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster 8k-masked |
    SIXEL_TRACE_TOPIC=kmeans_backend,dither_contract,palette_contract SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -o "${ARTIFACT_LOCAL_DIR}/cpu.six" "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - 8K CPU reference encode failed'
    printf '%s\n' "$reference" >&2
    exit 0
}
printf '%s\n' '# 8K encode with Metal palette stages enabled' >&2
trace=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster 8k-masked |
    SIXEL_TRACE_TOPIC=kmeans_backend,dither_contract,palette_contract SIXEL_KMEANS_GPU_PROFILE='' \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -o "${ARTIFACT_LOCAL_DIR}/metal.six" "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - 8K Metal encode failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXICC1|stage=clustering-samples|input=shared-masked'*"LSXBSTAT1|bits=8|source_points=24883200|"*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected shared ICC input and visible-only binning'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *"LSXBSPARSE1|bits=8|"*"|slots=8192|reference_slots=33554432"*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected sparse bins in CPU reference slot order'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMSOFTBINICCMETAL1|samples=24883200|'*'|replayed_bins=0|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected complete Metal ICC reduction'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$reference
$trace" in
    *"$shared"*'
'*"$shared"*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected borrowed FP32 source with bounded work rows'
    printf '%s\n' "$reference" "$trace" >&2
    exit 0
}
case "$reference
$trace" in
    *'|sse='*'
'*'|sse='*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - missing FP64 objective in trace'
    exit 0
}
reference_sse=${reference##*\|sse=}
metal_sse=${trace##*\|sse=}
test "${metal_sse%%\|*}" = "${reference_sse%%\|*}" || {
    printf '\n%s\n' 'not ok 1 - 8K FP64 objectives differ'
    printf '%s\n' "$reference" "$trace" >&2
    exit 0
}
test -s "${ARTIFACT_LOCAL_DIR}/metal.six" || {
    printf '\n%s\n' 'not ok 1 - 8K Metal SIXEL output is empty'
    exit 0
}
test "$(head -c 6 "${ARTIFACT_LOCAL_DIR}/metal.six")" = "$(printf '\033P0;1q')" || {
    printf '\n%s\n' 'not ok 1 - 8K masked SIXEL did not emit P2=1'
    exit 0
}
cmp "${ARTIFACT_LOCAL_DIR}/cpu.six" "${ARTIFACT_LOCAL_DIR}/metal.six" || {
    printf '\n%s\n' 'not ok 1 - 8K SIXEL byte streams differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - 8K masked FS borrows FP32 pixels and preserves CPU output'
exit 0
