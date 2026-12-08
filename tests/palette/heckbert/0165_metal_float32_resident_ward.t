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
16 16 16 16 16 16 27 25 32 27 25 32 27 25 32 27 25 32 27 25 32 27 25 32
27 25 32 27 25 32 27 25 32 226 207 241 226 207 241 226 207 241 226 207 241 226 207 241
226 207 241 226 207 241 226 207 241 183 214 218 183 214 218 183 214 218 183 214 218 183 214 218'
trace=$(
    printf '%s\n' "$input" |
    SIXEL_TRACE_TOPIC=palette_resident ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
        -Gforce -Esize -.float32 -Fward:O2:L2 --lookup-policy=6bit -dnone -4adaptive-grid:solid=off \
        -p2 -5none \
        -Qheckbert -_none -aoff -o "${ARTIFACT_LOCAL_DIR}/0165_metal_float32_resident_ward-metal.six" 2>&1
) || {
    printf '\n%s\n' 'not ok 1 - FP32 Heckbert Ward with Lloyd refinement failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *LSXHBFP32WARD1*'|merges=2|lloyd=1|'*LSXHBFP32RESIDENT1*'|submissions=1|completion_waits=1|intermediate_readbacks=0|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - FP32 Heckbert Ward with Lloyd refinement did not publish on the resident path'
    printf '# %s\n' "$trace"
    exit 0
}
printf '%s\n' "$input" |
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -Goffload -Esize -.float32 -Fward:O2:L2 --lookup-policy=6bit -dnone -4adaptive-grid:solid=off \
    -p2 -5none \
        -Qheckbert -_none -aoff -o "${ARTIFACT_LOCAL_DIR}/0165_metal_float32_resident_ward-staged.six" || {
    printf '\n%s\n' 'not ok 1 - staged reference failed'
    exit 0
}
cmp "${ARTIFACT_LOCAL_DIR}/0165_metal_float32_resident_ward-metal.six" "${ARTIFACT_LOCAL_DIR}/0165_metal_float32_resident_ward-staged.six" || {
    printf '\n%s\n' 'not ok 1 - FP32 Heckbert Ward with Lloyd refinement differs from the staged output'
    exit 0
}
printf '\n%s\n' 'ok 1 - FP32 Heckbert Ward with Lloyd refinement publishes the reference output in one command'
exit 0
