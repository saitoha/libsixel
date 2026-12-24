#!/bin/sh
# Check staged Ward offload with weighted CIELAB coordinates and soft bins.
set -eux
echo '1..1'
set -v
test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP requires img2sixel and Metal'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" palette/gpu-ward-available 32 || probe_status=$?
test "$probe_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$probe_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
trace=$(set +xv; SIXEL_TRACE_TOPIC=palette_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -.float32 -Goffload -Wlab-d65 -Fward:C0.8:L0 -p32 -dnone \
    --lookup-policy=none -Qkmeans:backend=cpu:binbits=5:iter=6 -5soft -o /dev/null \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - FP32 encoding failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXWARD1|backend=metal|'*'|target=32|merges='[1-9]*'|precision=fp32'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - Missing expected Metal FP32 palette trace'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - staged CIELAB K-means selects Ward pairs on Metal'
exit 0
