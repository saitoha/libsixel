#!/bin/sh
# Analyze one translation unit per suite case. This keeps independent
# diagnostics visible even when an earlier file fails.
set -eux
echo '1..1'
set -v

src_root=$1
build_root=$2
unit=$3
{ test -f "$build_root/config.h" && command -v clang >/dev/null 2>&1; } || {
    echo 'ok 1 # SKIP configured headers or Clang unavailable'
    exit 0
}

# Mirror scan-build's dead-store exclusion. Text output avoids writing
# per-file reports and -analyzer-werror makes findings fail the TAP case.
clang --analyze -std=c99 -DHAVE_CONFIG_H -D_POSIX_C_SOURCE=200809L \
    -I"$build_root" -I"$build_root/include" -I"$src_root/include" \
    -I"$src_root/src" -I"$src_root" \
    -Xanalyzer -analyzer-werror -Xanalyzer -analyzer-output=text \
    -Xanalyzer -analyzer-disable-checker=deadcode.DeadStores \
    "$src_root/src/$unit.c" || {
    echo "not ok 1 - Clang analysis of src/$unit.c"
    exit 0
}
echo "ok 1 - Clang analysis of src/$unit.c"
exit 0
