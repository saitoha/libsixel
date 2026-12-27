#!/bin/sh
# Policy: docs/encoder/output/delta-encoding.md
set -eux
echo '1..1'
set -v
status=0
trace=$(set +xv; SIXEL_TRACE_TOPIC=gpu_contract \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" delta/comparison/0084_byte_weight \
    float32-auto vulkan 2>&1 >/dev/null) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan FP32 playback unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '%s\n' "$trace" >&2
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 byte weight selects certlut for auto'
    exit 0
}
# Inspect the first cost dispatch before the named certlut control
# can contribute a match (SIXEL_LUT_POLICY_CERTLUT = 5).
trace=${trace#*'kernel=cost_frame|'}
case "${trace%%'|method='*}" in
    *'lookup=5') true ;;
    *) false ;;
esac || {
    printf '%s\n' "$trace" >&2
    printf '\n%s\n' 'not ok 1 - Vulkan automatic cost lookup was not certlut'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 byte weight selects certlut for auto'
exit 0
