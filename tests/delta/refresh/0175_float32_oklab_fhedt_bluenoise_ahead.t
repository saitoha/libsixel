#!/bin/sh
# Check OKLab FHEDT playback with bluenoise and fused Metal retention.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=gpu_contract \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-fhedt bluenoise 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - OKLab FHEDT playback differs from CPU'
    exit 0
}
case "$trace" in
    *'consumer=body|backend=metal|retain_fused=1|'*'lookup=fhedt|dither=bluenoise|'*'|workspace=oklab|retain_fused=1'*) ;;
    *)
        printf '\n%s\n' "$trace" 'not ok 1 - OKLab Metal application or fused output was skipped'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - OKLab bluenoise application, retain and body use Metal'
exit 0
