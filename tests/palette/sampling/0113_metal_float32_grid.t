#!/bin/sh
# Verify the clipped FP32 grid, including CPU-gathered edge rows.
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "palette/sampling/0113_metal_float32_grid" || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP unified-memory Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 grid differs from the source'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 grid preserves source channel bits'
exit 0
