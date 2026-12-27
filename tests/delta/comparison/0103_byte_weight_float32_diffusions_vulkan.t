#!/bin/sh
# Policy: docs/encoder/output/delta-encoding.md
set -eux
echo '1..1'
set -v
status=0
trace=$(set +xv; SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" delta/comparison/0084_byte_weight \
    float32-diffusions vulkan 2>&1 >/dev/null) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan FP32 playback unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '%s\n' "$trace" >&2
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 byte weight diffusions'
    exit 0
}
case "$trace" in
    *'backend=vulkan|precision=float32|dither=cost|weight=65'*) true ;;
    *) false ;;
esac || {
    printf '%s\n' "$trace" >&2
    printf '\n%s\n' 'not ok 1 - Vulkan byte cost did not dispatch'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 byte weight diffusions'
exit 0
