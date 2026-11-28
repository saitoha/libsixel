#!/bin/sh
# Policy: docs/encoder/execution-map/README.md
# Verify the planner's shared parallel band history.
set -eux

echo "1..1"
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    planner/placement/0003_planner_feedback_bands || {
    printf '\n%s\n' "not ok 1 - planner band history"
    exit 0
}
printf '\n%s\n' "ok 1 - planner band history"
exit 0
