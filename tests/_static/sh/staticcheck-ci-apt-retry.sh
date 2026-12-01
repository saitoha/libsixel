#!/bin/sh
# A transport failure must switch archives and each retry must refresh indexes.

set -eux
echo '1..1'
set -v

installer=$1/.github/scripts/install-ubuntu-packages.sh
{ test -f "$installer" && command -v bash >/dev/null; } || {
    echo 'ok 1 # SKIP CI package installer or Bash unavailable'
    exit 0
}

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/libsixel-ci-apt.XXXXXX") || {
    echo 'not ok 1 - cannot prepare an isolated apt mock'
    exit 0
}
trap 'rm -rf "$tmpdir"' EXIT

cat >"$tmpdir/sudo" <<'MOCK'
#!/bin/sh
set -eu
case "$1" in
    grep)
        test "$5" != /etc/apt/apt-mirrors.txt || printf '%s\n' "$APT_TEST_SOURCE"
        exit 0
        ;;
    sed)
        shift 2
        sed "$@" > "$APT_TEST_SOURCE.next"
        mv "$APT_TEST_SOURCE.next" "$APT_TEST_SOURCE"
        exit 0
        ;;
esac
test "$1" = timeout && test "$4" = apt-get
shift 4
while test "$1" = -o; do
    test "$2" != APT::Update::Error-Mode=any || strict=yes
    shift 2
done
case "$1" in
    update)
        test "${strict:-}" = yes
        if grep -q '^https://archive.ubuntu.com/' "$APT_TEST_SOURCE"; then
            printf 'primary update\n' >> "$APT_TEST_LOG"
            exit 124
        fi
        grep -Fxq "$(printf 'https://azure.archive.ubuntu.com/ubuntu/\tpriority:1')" \
            "$APT_TEST_SOURCE"
        grep -Fxq 'https://ports.ubuntu.com/ubuntu-ports/' "$APT_TEST_SOURCE"
        printf 'azure update\n' >> "$APT_TEST_LOG"
        ;;
    install)
        printf 'install\n' >> "$APT_TEST_LOG"
        test "$(grep -cx 'azure update' "$APT_TEST_LOG")" -ge 2 || exit 100
        ;;
    *) exit 1 ;;
esac
MOCK
printf '#!/bin/sh\nexit 0\n' >"$tmpdir/sleep"
chmod +x "$tmpdir/sudo" "$tmpdir/sleep"

printf '%s\n' "$(printf 'http://azure.archive.ubuntu.com/ubuntu/\tpriority:1')" \
    'http://ports.ubuntu.com/ubuntu-ports/' > "$tmpdir/mirrors"
PATH="$tmpdir:$PATH" APT_TEST_LOG="$tmpdir/apt.log" \
    APT_TEST_SOURCE="$tmpdir/mirrors" bash "$installer" meson >&2 || {
    echo 'not ok 1 - dependency resolution did not recover'
    exit 0
}
test "$(cat "$tmpdir/apt.log")" = \
    "$(printf 'primary update\nazure update\ninstall\nazure update\ninstall')" || {
    cat "$tmpdir/apt.log"
    echo 'not ok 1 - mirror fallback and index refresh must precede install retries'
    exit 0
}
echo 'ok 1 - apt install retries switch archives and refresh package indexes'
exit 0
