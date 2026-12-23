#!/bin/sh
# Verify 8K exhaustive sierra2 lookup borrows FP32 pixels.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
set -- 'sierra:variant=2' 'sierra2' 184320
# shellcheck source=tests/_support/quant/palette/gpu_kmeans/8k_lookup_none.sh
. "${TOP_SRCDIR}/tests/_support/quant/palette/gpu_kmeans/8k_lookup_none.sh"
