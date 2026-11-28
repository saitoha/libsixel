#!/bin/sh
# Policy: docs/encoder/execution-map/README.md
# Verify the planner's shared device-load placement from synthetic loads.
set -eux

echo "1..1"
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    planner/placement/0002_planner_feedback_loaded || {
    printf '\n%s\n' "not ok 1 - planner load placement"
    exit 0
}
printf '\n%s\n' "ok 1 - planner load placement"
exit 0
