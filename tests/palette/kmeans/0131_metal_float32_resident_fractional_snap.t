#!/bin/sh
set -eux
test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    echo '1..0 # SKIP requires img2sixel and Metal'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-available || probe_status=$?
test "$probe_status" -ne 77 || {
    echo '1..0 # SKIP Metal device is unavailable'
    exit 0
}
echo "1..1"
set -v
test "$probe_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
test -d "${ARTIFACT_LOCAL_DIR}" || mkdir -p "${ARTIFACT_LOCAL_DIR}" || {
    printf '\n%s\n' 'not ok 1 - cannot create the output directory'
    exit 0
}
trace=$(
    SIXEL_TRACE_TOPIC=palette_resident ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
        -Gforce -Esize -.float32 -Fnone --lookup-policy=6bit -dnone -4adaptive-grid:solid=off \
        -p16 -5hard \
        -Qkmeans:backend=gpu:inittype=pca:binbits=5:iter=6 -_nearest:rate=0.5 -aoff -o "${ARTIFACT_LOCAL_DIR}/0131_metal_float32_resident_fractional_snap-metal.six" "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1
) || {
    printf '\n%s\n' 'not ok 1 - FP32 K-means fractional final snap failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *LSXKMF32RES1*'|submissions=1|waits=1|intermediate_readbacks=0|'*'|published=1|snap=1|'*'|snap_rate=0.5|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - FP32 K-means fractional final snap did not publish on the resident path'
    printf '# %s\n' "$trace"
    exit 0
}
${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -Goffload -Esize -.float32 -Fnone --lookup-policy=6bit -dnone -4adaptive-grid:solid=off \
    -p16 -5hard \
        -Qkmeans:backend=gpu:inittype=pca:binbits=5:iter=6 -_nearest:rate=0.5 -aoff -o "${ARTIFACT_LOCAL_DIR}/0131_metal_float32_resident_fractional_snap-staged.six" "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" || {
    printf '\n%s\n' 'not ok 1 - staged reference failed'
    exit 0
}
cmp "${ARTIFACT_LOCAL_DIR}/0131_metal_float32_resident_fractional_snap-metal.six" "${ARTIFACT_LOCAL_DIR}/0131_metal_float32_resident_fractional_snap-staged.six" || {
    printf '\n%s\n' 'not ok 1 - FP32 K-means fractional final snap differs from the staged output'
    exit 0
}
printf '\n%s\n' 'ok 1 - FP32 K-means fractional final snap publishes the reference output in one command'
exit 0
