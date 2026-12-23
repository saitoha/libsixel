#!/bin/sh
# Verify 7-bit expanded ICC soft bins with masked 8K cover and shared FS rows.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
masked_icc=1
masked_binbits=7
masked_reference_slots=4194304
set -- '-aedges:Wsoft:V1' "-Wicc:${TOP_SRCDIR}/tests/data/color-numeric/narrow-p3-cluster.icc" -Xauto
# shellcheck source=tests/_support/quant/palette/gpu_kmeans/8k_masked_lookup_none.sh
. "${TOP_SRCDIR}/tests/_support/quant/palette/gpu_kmeans/8k_masked_lookup_none.sh"
