#!/bin/sh
# Verify 8K shared FP32 diffusion with an omission mask and explicit soft cover.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
set -- '-aedges:Wsoft:V1'
# shellcheck source=tests/_support/quant/palette/gpu_kmeans/8k_masked_lookup_none.sh
. "${TOP_SRCDIR}/tests/_support/quant/palette/gpu_kmeans/8k_masked_lookup_none.sh"
