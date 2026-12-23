#!/bin/sh
# Verify 8K exhaustive lso2 lookup borrows FP32 pixels.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
set -- 'lso2' 'lso2' 276480
# shellcheck source=tests/_support/quant/palette/gpu_kmeans/8k_lookup_none.sh
. "${TOP_SRCDIR}/tests/_support/quant/palette/gpu_kmeans/8k_lookup_none.sh"
