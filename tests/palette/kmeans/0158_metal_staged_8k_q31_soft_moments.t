#!/bin/sh
# Compare FP64 bin entries and placement across 8K Metal input batches.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
run_status=0
trace=$(SIXEL_TRACE_TOPIC=kmeans_backend ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    gpu-kmeans/soft-q31-moments 8k 2>&1) || run_status=$?
test "$run_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$run_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - batched Metal and CPU soft histograms differ'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMSOFTBINQ31METAL1|samples=33177600|'*'|replayed_bins=0|'*'|batches=507|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected 507 8K GPU batches without CPU aggregation'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - 8K Metal bin order and FP64 moments match CPU'
exit 0
