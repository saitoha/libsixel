#!/bin/sh
# Verify FP64 soft moments and CPU slot order after growing the sparse table.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" kmeans/sparse-soft-moments || {
    printf '\n%s\n' 'not ok 1 - sparse soft histogram differs from full CPU table'
    exit 0
}
printf '\n%s\n' 'ok 1 - sparse soft histogram preserves CPU slots and moments'
exit 0
