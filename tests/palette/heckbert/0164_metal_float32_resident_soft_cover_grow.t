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
input='P3
8 4
255
16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16
16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16
16 16 16 16 16 16 16 16 16 16 16 16 230 234 232 230 234 232 230 234 232 230 234 232
230 234 232 230 234 232 230 234 232 230 234 232 230 234 232 230 234 232 153 25 38 153 25 38'
trace=$(
    printf '%s\n' "$input" |
    SIXEL_TRACE_TOPIC=palette_resident ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
        -Gforce -Esize -.float32 -Fnone --lookup-policy=6bit -dnone -4adaptive-grid:solid=off \
        -p2 -5none \
        -Qheckbert -_none -acorners:cover_mode=soft:cover_grow=1 -o "${ARTIFACT_LOCAL_DIR}/0164_metal_float32_resident_soft_cover_grow-metal.six" 2>&1
) || {
    printf '\n%s\n' 'not ok 1 - FP32 Heckbert soft cover growth failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *LSXHBFP32RESIDENT1*'|bins=3|colors=3|'*'|submissions=1|completion_waits=1|intermediate_readbacks=0|'*'|cover_anchors=8|'*'|cover_soft=1'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - FP32 Heckbert soft cover growth did not publish on the resident path'
    printf '# %s\n' "$trace"
    exit 0
}
printf '%s\n' "$input" |
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -Goffload -Esize -.float32 -Fnone --lookup-policy=6bit -dnone -4adaptive-grid:solid=off \
    -p2 -5none \
        -Qheckbert -_none -acorners:cover_mode=soft:cover_grow=1 -o "${ARTIFACT_LOCAL_DIR}/0164_metal_float32_resident_soft_cover_grow-staged.six" || {
    printf '\n%s\n' 'not ok 1 - staged reference failed'
    exit 0
}
cmp "${ARTIFACT_LOCAL_DIR}/0164_metal_float32_resident_soft_cover_grow-metal.six" "${ARTIFACT_LOCAL_DIR}/0164_metal_float32_resident_soft_cover_grow-staged.six" || {
    printf '\n%s\n' 'not ok 1 - FP32 Heckbert soft cover growth differs from the staged output'
    exit 0
}
printf '\n%s\n' 'ok 1 - FP32 Heckbert soft cover growth publishes the reference output in one command'
exit 0
