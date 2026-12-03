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
        if grep -q "^$APT_PRIMARY" "$APT_TEST_SOURCE"; then
            printf 'primary update\n' >> "$APT_TEST_LOG"
            exit 124
        fi
        grep -Fxq "$(printf '%s\tpriority:1' "$APT_FALLBACK")" \
            "$APT_TEST_SOURCE"
        grep -Fxq "$APT_UNCHANGED" "$APT_TEST_SOURCE"
        printf 'fallback update\n' >> "$APT_TEST_LOG"
        ;;
    install)
        printf 'install\n' >> "$APT_TEST_LOG"
        test "$(grep -cx 'fallback update' "$APT_TEST_LOG")" -ge 2 || exit 100
        ;;
    *) exit 1 ;;
esac
MOCK
printf '#!/bin/sh\nexit 0\n' >"$tmpdir/sleep"
chmod +x "$tmpdir/sudo" "$tmpdir/sleep"

cat >"$tmpdir/dpkg" <<'MOCK'
#!/bin/sh
printf '%s\n' "$APT_ARCH"
MOCK
chmod +x "$tmpdir/dpkg"

ports=https://ports.ubuntu.com/ubuntu-ports/
archive=https://archive.ubuntu.com/ubuntu/
PATH="$tmpdir:$PATH"
APT_TEST_LOG=$tmpdir/apt.log
APT_TEST_SOURCE=$tmpdir/mirrors
export PATH APT_TEST_LOG APT_TEST_SOURCE

for APT_ARCH in amd64 arm64; do
    case "$APT_ARCH" in
        amd64)
            APT_PRIMARY=$archive
            APT_FALLBACK=https://azure.archive.ubuntu.com/ubuntu/
            APT_UNCHANGED=$ports
            ;;
        arm64)
            APT_PRIMARY=$ports
            APT_FALLBACK=https://mirrors.mit.edu/ubuntu-ports/
            APT_UNCHANGED=$archive
            ;;
    esac
    export APT_ARCH APT_PRIMARY APT_FALLBACK APT_UNCHANGED
    printf '%s\tpriority:1\n%s\n' "$APT_PRIMARY" "$APT_UNCHANGED" > "$APT_TEST_SOURCE"
    : > "$APT_TEST_LOG"
    bash "$installer" meson >&2 && test "$(cat "$APT_TEST_LOG")" = \
        "$(printf 'primary update\nfallback update\ninstall\nfallback update\ninstall')" || {
        echo "not ok 1 - $APT_ARCH mirror fallback must refresh indexes before install"
        exit 0
    }
done
echo 'ok 1 - apt install retries switch archives and refresh package indexes'
exit 0
