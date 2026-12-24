#!/bin/sh
# Verify CPU moments and slots for packed ordinals across a cell boundary.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
run_status=0
trace=$(SIXEL_TRACE_TOPIC=kmeans_backend ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    gpu-kmeans/icc-soft-moments compact 2>&1) || run_status=$?
test "$run_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$run_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - packed ICC moments or CPU slots differ'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'|compact_ready=0|'*)
        printf '\n%s\n' 'ok 1 # SKIP Metal compaction pipeline is unavailable'
        exit 0
        ;;
esac
case "$trace" in
    *'|hash_batches=2|local_sorts=8|hot_bins=364|hot_pages=3|compact_bins=180|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected 180 compacted lists and eight short lists'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - packed ICC lists reproduce CPU moments and slots'
exit 0
