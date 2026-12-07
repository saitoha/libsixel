#!/bin/sh
set -eux
echo '1..1'
set -v
status=0
trace=$(set +xv; SIXEL_TRACE_TOPIC=playback_pipeline,palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-playback inflight-ward \
    2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP requires Metal and threaded playback'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - ordered playback output changed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *'LSXKMF32SUBMIT1|sequence=1|'*'LSXKMF32SUBMIT1|sequence=8|'*\
'LSXKMF32WARD1|oversplit=32|initial='*'|merges='[1-9]*'|target=16|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - the queued frames did not use the Metal slots'
    printf '# %s\n' "$trace"
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal playback slots publish Ward output in order'
exit 0
