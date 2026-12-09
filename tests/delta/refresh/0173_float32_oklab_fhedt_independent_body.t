#!/bin/sh
# Check ordered CPU byte parity with the separate Metal body queue.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=gpu_contract \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-fhedt-independent 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - Independent OKLab output differs from CPU'
    exit 0
}
body='consumer=body|backend=metal|queue=independent|'
case "$trace" in
    *"$body"*"$body"*) ;;
    *)
        printf '\n%s\n' "$trace" 'not ok 1 - The Metal body queue was not used'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - The separate Metal body queue preserves ordered CPU bytes'
exit 0
