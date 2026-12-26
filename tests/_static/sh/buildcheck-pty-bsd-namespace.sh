#!/bin/sh
# Exercise the real PTY fixture's preprocessor branches on a non-BSD host.
set -eux
echo '1..1'
set -v

command -v clang >/dev/null 2>&1 || {
    echo 'ok 1 # SKIP Clang unavailable'
    exit 0
}
set -- "$1"/tests/_support/cli/*_cli_color_tty.c
{ test "$#" -eq 1 && test -f "$1"; } || {
    echo 'not ok 1 - expected one terminal color PTY driver'
    exit 0
}

# Model the namespace at the first active system include. Suppress all
# actual includes: host termios headers cannot describe another kernel.
probe=$(awk '
/^[[:space:]]*#[[:space:]]*include/ {
    if ($0 ~ /</) {
        print "#ifndef SIXEL_FIRST_HEADER"
        print "#define SIXEL_FIRST_HEADER 1"
        print "#if defined(__NetBSD__)"
        print "#ifndef _NETBSD_SOURCE"
        print "#error NetBSD needs its native namespace"
        print "#endif"
        print "#elif defined(_POSIX_C_SOURCE) || defined(_XOPEN_SOURCE)"
        print "#error Strict POSIX or XSI hides the BSD termios flags"
        print "#endif"
        print "#define PENDIN SIXEL_PENDING_INPUT"
        print "#endif"
    }
    next
}
{ print }
' "$1") || {
    echo 'not ok 1 - read terminal color PTY driver'
    exit 0
}

# Start with the strict flags that a build system can supply. The fixture
# must expose the native bit before headers and account for it when checking
# restoration. This does not simulate the timing of kernel input processing.
for system in DragonFly OpenBSD NetBSD; do
    expanded=$(printf '%s\n' "$probe" | clang -E -P -x c -undef -nostdinc \
        "-D__${system}__" -D_POSIX_C_SOURCE=200809L -D_XOPEN_SOURCE=700 \
        -DHAVE_CLI_COLOR_PTY=1 -DHAVE_CLI_COLOR_TTY=1 -) || {
        echo "not ok 1 - $system terminal feature namespace"
        exit 0
    }
    printf '%s\n' "$expanded" | awk '
        /color_tty_mode_equal[[:space:]]*\(/ { active = 1 }
        active && /SIXEL_PENDING_INPUT/ { seen = 1 }
        /^}/ { active = 0 }
        END { exit !seen }
    ' || {
        echo "not ok 1 - $system terminal comparison must account for PENDIN"
        exit 0
    }
done
echo 'ok 1 - BSD terminal comparison sees PENDIN'
exit 0
