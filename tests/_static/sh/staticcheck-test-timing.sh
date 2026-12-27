#!/bin/sh
# Policy: docs/testing/guide.md
set -eux
echo '1..1'
set -v
src_root=$1
scanner=$src_root/tests/_static/awk/test-timing.awk
export LC_ALL=C
awk -v selftest=1 -f "$scanner" </dev/null >&2 || {
    echo 'not ok 1 - timing rule self-check'
    exit 0
}
set -- "$src_root/tests"
for dir in php/tests ruby/test; do
    test ! -d "$src_root/$dir" || set -- "$@" "$src_root/$dir"
done
sh "$src_root/tests/_static/sh/list-source-files.sh" "$@" \
    --name '*.t' --name '*.c' --name '*.h' --name '*.sh' --name '*.p[ly]' \
    --name '*.cpp' --name '*.hpp' --name '*.cc' --name '*.m' --name '*.mm' \
    --name '*.awk' --name '*.php' --name '*.phpt' --name '*.rb' --name '*.ps1' \
    --name '*.js' --name '*.ts' --name '*.mjs' --name '*.lua' --name '*.sh.in' --name '*.bash' \
    --exec awk -f "$scanner" >&2 || {
    echo 'not ok 1 - tests must use event synchronization and controlled clocks'
    exit 0
}
echo 'ok 1 - tests use event synchronization and controlled clocks'
exit 0
