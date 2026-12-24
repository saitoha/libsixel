#!/bin/sh
# Check serial and in-flight playback publish the same wide-bin winner.
set -eux
echo '1..1'
set -v
status=0
trace=$(set +xv; SIXEL_TRACE_TOPIC=playback_pipeline,palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-playback inflight-wide \
    2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP requires Metal and threaded playback'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - serial and in-flight output differ'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMF32SUBMIT1|sequence=1|'*'LSXKMF32SUBMIT1|sequence=8|'*\
'LSXKMF32RESTART1|requested=4|completed=4|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - queued frames did not complete resident restarts'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - wide-bin Metal restarts publish identical playback'
exit 0
