#!/bin/sh
# Verify 8K shared FP32 diffusion with omitted and partially covered pixels.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
set -- '-aoff'
# shellcheck source=tests/_support/quant/palette/gpu_kmeans/8k_masked_lookup_none.sh
. "${TOP_SRCDIR}/tests/_support/quant/palette/gpu_kmeans/8k_masked_lookup_none.sh"
