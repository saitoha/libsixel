#!/bin/sh
# Compare blockcull Metal FP32 indexes with the phased CPU reference.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" dither/gpu-direct/metal_float32_diffusion_phases --blockcull ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal FP32 blockcull is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 diffusion dither indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 diffusion dither indexes match the phased reference'
exit 0
