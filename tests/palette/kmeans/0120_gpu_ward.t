#!/bin/sh
set -eux
test "${HAVE_IMG2SIXEL-}" = 1 || {
    echo '1..0 # SKIP requires img2sixel'
    exit 0
}
echo '1..1'
set -v
encode_status=0
trace=$(set +xv; SIXEL_TRACE_TOPIC=palette_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -.8bit -Gforce -Fward -p32 \
    --lookup-policy=6bit -dnone -Qkmeans:backend=cpu:iter=6 -o /dev/null \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || encode_status=$?
trace_status=0
case "$trace" in
    *'LSXWARD1|backend=metal|clusters='*'|target=32|merges='[1-9]*|\
    *'LSXWARD1|backend=vulkan|clusters='*'|target=32|merges='[1-9]*) true ;;
    *) trace_status=1 ;;
esac
# The dispatch trace itself proves availability on the successful path.
probe_status=0
test "$encode_status" -eq 0 && test "$trace_status" -eq 0 ||
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" palette/gpu-ward-available 32 >&2 || probe_status=$?
test "$probe_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP requires GPU support for Ward pair selection'
    exit 0
}
test "$probe_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - GPU Ward availability probe failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
test "$encode_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - K-means Ward encoding failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
test "$trace_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - K-means did not use GPU Ward'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - K-means encodes with GPU Ward'
exit 0
