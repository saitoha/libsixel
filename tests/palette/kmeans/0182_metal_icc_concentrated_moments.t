#!/bin/sh
# Compare CPU moments and slots for bitmap-ordered long ICC lists.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
run_status=0
trace=$(SIXEL_TRACE_TOPIC=kmeans_backend ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    gpu-kmeans/icc-soft-moments concentrated 2>&1) || run_status=$?
test "$run_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$run_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - concentrated ICC moments or CPU slots differ'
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
    *'|bits=7|'*'|hash_batches=2|'*'|hot_bins=16|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected 16 bitmap bins in two hash windows'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - bitmap-ordered ICC bins match CPU moments and slots'
exit 0
