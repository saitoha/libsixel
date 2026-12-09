#!/bin/sh
# Check resident OKLab conversion, FHEDT application and fused retention and body generation.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,sampling \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-fhedt 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - OKLab FHEDT playback differs under force'
    exit 0
}
a='cpu_rechecks=0|lookup=fhedt|dither=a_dither|'
plain='cpu_rechecks=0|lookup=fhedt|dither=none|'
colors='consumer=colors|backend=metal|source=rgb888|target=oklab-float32|'
grid='grid backend=metal format=3'
native='native=1|'
space='|workspace=oklab|retain_fused=1'
retain='consumer=retain|backend=metal|shared=1'
body='consumer=body|backend=metal|retain_fused=1|bytes='
case "$trace" in
    *"$grid"*"$colors"*"$body"*"$a"*"$native"*"$space"*"$retain"*\
"$grid"*"$colors"*"$plain"*"$native"*"$space"*"$retain"*\
"$grid"*"$colors"*"$body"*"$a"*"$native"*"$space"*"$retain"*) ;;
    *)
        printf '\n%s\n' "$trace" 'not ok 1 - Resident OKLab Metal path was not used'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - Metal OKLab FHEDT playback matches CPU with fused retain and body'
exit 0
