#!/bin/sh
# Protect shared MSYS GCC profiles from concurrent test processes.
set -eux
echo '1..1'
set -v

awk '
function check_shard(    count, fields, shard, total) {
    if (label == "") return
    count = split(label, fields, "-")
    shard = fields[1] + 0
    total = fields[3] + 0
    if (count != 3 || fields[2] != "of" || shard < 1 ||
            shard > total || total < 2 || label != shard "-of-" total ||
            (totals[buildtool] && totals[buildtool] != total) ||
            seen[buildtool, shard]++ || selector != shard "/" total ||
            (buildtool == "Meson" && test_command != "test --num-processes 1")) {
        print "# MSYS GCC coverage requires unique serial shards: " buildtool "-" label
        failed = 1
    }
    totals[buildtool] = total
    ++shards[buildtool]
    label = ""
}
FNR == 1 { check_shard(); msys_step = "" }
FILENAME == ARGV[1] && /^          - label: / {
    check_shard()
    if ($3 ~ /^(Autotools|Meson)-msys2-msys-gcc-coverage-/) {
        label = $3
        buildtool = label
        sub(/-.*/, "", buildtool)
        sub(/^[^-]+-msys2-msys-gcc-coverage-/, "", label)
        selector = test_command = ""
    }
    next
}
FILENAME == ARGV[1] && label != "" {
    if (/^            test_shard: /) selector = $2
    if (/^            check_target: /) {
        test_command = $0
        sub(/^            check_target: /, "", test_command)
    }
}
FILENAME == ARGV[2] && /^    - name: / {
    msys_step = ""
    if ($0 == "    - name: Build and test (Meson, msys2)") msys_step = "Meson"
    if ($0 == "    - name: Build and test (Autotools, msys2)") msys_step = "Autotools"
}
msys_step == "Meson" && /^[[:space:]]*meson .*check_target.*-C builddir$/ { ++meson_routed }
msys_step == "Autotools" {
    if (/^[[:space:]]*CI_MATRIX_LABEL: .*matrix_json.*\.label/) ++autotools_label
    if (/^[[:space:]]*case "\$MSYSTEM:\$CI_MATRIX_LABEL" in$/) ++autotools_selector
    if (/^[[:space:]]*MSYS:Autotools-msys2-msys-gcc-coverage-\*\) test_jobs=1 ;;$/) ++autotools_serial
    if (/^[[:space:]]*\$\{\{.*make.* -j"\$test_jobs" \\$/) ++autotools_routed
}
END {
    check_shard()
    if (shards["Meson"] != totals["Meson"] || shards["Meson"] < 2 ||
            shards["Autotools"] != totals["Autotools"] || shards["Autotools"] < 2 ||
            meson_routed != 1 || autotools_label != 1 ||
            autotools_selector != 1 || autotools_serial != 1 || autotools_routed != 1) {
        print "# MSYS GCC coverage needs a complete shard set and check_target routing"
        failed = 1
    }
    exit failed
}
' "$1/.github/workflows/ci.yml" "$1/.github/actions/ci-steps/action.yml" || {
    echo 'not ok 1 - MSYS GCC coverage shards run tests serially'
    exit 0
}
echo 'ok 1 - MSYS GCC coverage shards run tests serially'
exit 0
