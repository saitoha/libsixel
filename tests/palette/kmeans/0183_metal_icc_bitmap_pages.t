#!/bin/sh
# Compare CPU moments and slots across four bitmap pages in each window.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
run_status=0
trace=$(SIXEL_TRACE_TOPIC=kmeans_backend ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    gpu-kmeans/icc-soft-moments paged 2>&1) || run_status=$?
test "$run_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$run_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - paged ICC moments or CPU slots differ'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'|hot_ready=0|'*)
        printf '\n%s\n' 'ok 1 # SKIP Metal bitmap pipeline is unavailable'
        exit 0
        ;;
esac
case "$trace" in
    *'|hash_batches=2|local_sorts=0|hot_bins=480|hot_pages=8|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected four bitmap pages per hash window'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - four bitmap pages reproduce CPU moments and slots'
exit 0
