#!/bin/sh
# Verify 8K exhaustive bluenoise lookup borrows FP32 pixels.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
set -- 'bluenoise:gradient_factor=0.5' 'bluenoise' 0
# shellcheck source=tests/_support/quant/palette/gpu_kmeans/8k_lookup_none.sh
. "${TOP_SRCDIR}/tests/_support/quant/palette/gpu_kmeans/8k_lookup_none.sh"
