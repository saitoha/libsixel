#!/bin/sh
# Check macOS TSan shard wiring and shared test membership.
# Policy: docs/ci/design.md
# Policy: docs/build/test-harness.md
# Policy: docs/testing/staticcheck.md
set -eux
echo '1..1'
set -v
awk '
FILENAME ~ /action.yml$/ && /--slice|Ensure Meson test slicing/ { failed = 1 }
/meson.*setup builddir.*setup_options/ {
    if (!/-Dtest_shard=.*fromJSON\(inputs.matrix_json\).test_shard/) failed = 1
    meson_setup++
}
FILENAME ~ /tests\/meson.build$/ {
    if (/get_option\(.test_shard.\)/) meson_selected = 1
    if (/^if tests.contains\(.build\/install\//) native_install = 1
    if (/^  if tests.contains\(.tools\/child-time\//) native_timing++
}
/^  macos-checks:/ { active = 1; next }
active && /^  [^ ]/ { active = 0 }
active && /timeout-minutes:.*matrix\.ci_timeout.*360/ { bounded = 1 }
active && /fail-fast: false/ { independent = 1 }
active && /- label:/ { label = $3 }
active && label ~ /^(Autotools|Meson)-macos-aarch64-TSan/ &&
    /- label:/ { labels[label]++ }
active && label ~ /^(Autotools|Meson)-macos-aarch64-TSan/ && /test_shard:/ {
    shards[label, $2]++
}
active && label ~ /^(Autotools|Meson)-macos-aarch64-TSan/ &&
    /ci_timeout:/ && $2 != 360 { failed = 1 }
/SIXEL_TEST_SHARD=.*fromJSON\(inputs.matrix_json\).test_shard/ { routed = 1 }
/read-check-test-list.sh.*include newline.*SIXEL_TEST_SHARD/ { selected = 1 }
END {
    for (i = 1; i <= 10; i++) {
        label = "Autotools-macos-aarch64-TSan-" i "-of-10"
        if (labels[label] != 1 || shards[label, i "/10"] != 1) exit 1
    }
    for (i = 1; i <= 13; i++) {
        label = "Meson-macos-aarch64-TSan-" i "-of-13"
        if (labels[label] != 1 || shards[label, i "/13"] != 1) exit 1
    }
    for (label in labels) label_count++
    for (shard in shards) shard_count++
    exit failed || !(bounded && independent && label_count == 23 &&
        shard_count == 23 && routed && selected && meson_setup >= 4 &&
        meson_selected && native_install && native_timing == 2)
}
' "$1/.github/workflows/ci.yml" "$1/.github/actions/ci-steps/action.yml" \
    "$1/tests/Makefile.am" "$1/tests/meson.build" || {
    echo 'not ok 1 - macOS TSan routes every bounded shard to its test runner'
    exit 0
}
{
    echo __SHARD_0
    sh "$1/build-aux/read-check-test-list.sh" tests "$1/tests" include newline ||
        echo __FAILED
    for shard in 1 2 3; do
        echo "__SHARD_$shard"
        sh "$1/build-aux/read-check-test-list.sh" tests "$1/tests" include newline "$shard/3" ||
            echo __FAILED
    done
} | awk '
/^__SHARD_/ { shard = substr($0, 9) + 0; next }
/^__FAILED$/ { failed = 1; next }
shard == 0 { expected[$0] = count++ % 3 + 1; next }
{ if (!($0 in expected) || expected[$0] != shard || seen[$0]++) failed = 1; used++ }
END { exit failed || count == 0 || count != used }
' || {
    echo 'not ok 1 - TSan shards form a complete disjoint test partition'
    exit 0
}
for invalid in 0/3 4/3 1/0 bad; do
    sh "$1/build-aux/read-check-test-list.sh" tests "$1/tests" include newline "$invalid" >/dev/null && {
        echo 'not ok 1 - invalid shard selections must fail'
        exit 0
    }
done
echo 'ok 1 - macOS TSan configures complete test partitions'
exit 0
