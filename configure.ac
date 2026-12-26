#                                               -*- Autoconf -*-
# Process this file with autoconf to produce a configure script.

AC_PREREQ([2.60])
LT_PREREQ([2.4])
AC_INIT([libsixel], [1.11.1-pre1], [saitoha@me.com])
AC_CONFIG_AUX_DIR([build-aux])
AC_REQUIRE_AUX_FILE([lso-tap-driver.sh.in])
LS_LT_CURRENT=1
LS_LT_REVISION=8
LS_LT_AGE=0
AC_SUBST([LS_LTVERSION], [$LS_LT_CURRENT:$LS_LT_REVISION:$LS_LT_AGE])
AC_SUBST([PACKAGE_DESCRIPTION],
         ["A lightweight, fast implementation of DEC SIXEL graphics codec"])

#AS_IF([test -z "$CC" && { test "x$MSYSTEM" = "xCLANG64" || test "x$MSYSTEM" = "xCLANGARM64"; }], [
#  AC_CHECK_TOOLS([CC],  [clang], [gcc])
#])

# OpenVMS/GNV presents POSIX-like paths to configure, but system roots such as
# /SYS$SYSROOT contain a dollar sign.  Automake rejects those paths later with
# a terse generic error, so fail before platform canonicalization with a more
# useful message.
sixel_openvms_pwd=`pwd`
case "$sixel_openvms_pwd" in
  *'$'*)
    AC_MSG_ERROR([configure cannot run from an absolute working directory containing a dollar sign; please build under a POSIX-style path such as /usr/tmp/libsixel-build])
    ;;
esac

# config.sub already accepts x86_64-dec-vms, but config.guess can misdetect
# current x86_64 OpenVMS/GNV systems.  Seed the native aliases before
# AC_CANONICAL_HOST so configure does not need to invoke config.guess there.
sixel_openvms_mode=no
sixel_openvms_uname_s=`(uname -s) 2>/dev/null || echo unknown`
case "$sixel_openvms_uname_s" in
  OpenVMS*|*VMS*)
    sixel_openvms_mode=yes
    sixel_openvms_uname_p=`(uname -p) 2>/dev/null || echo unknown`
    sixel_openvms_cpu=x86_64
    case "$sixel_openvms_uname_p" in
      A*) sixel_openvms_cpu=alpha ;;
      I*) sixel_openvms_cpu=ia64 ;;
      V*) sixel_openvms_cpu=vax ;;
    esac

    AS_IF([test "x$build_alias" = x],
          [build_alias=$sixel_openvms_cpu-dec-vms])
    AS_IF([test "x$host_alias" = x], [host_alias=$build_alias])

    # AC_PROG_AWK and early Automake probes run before AC_PROG_CC can derive
    # executable suffixes, so teach the generic program search about .exe now.
    ac_executable_extensions=".exe $ac_executable_extensions"
    ;;
esac

AC_CANONICAL_HOST

AS_IF([test "x$sixel_openvms_mode" = "xyes"], [
  AC_DEFINE([LIBSIXEL_OPENVMS], [1],
            [Define when building with OpenVMS and GNV.])
])
RUNTIME_ENV_IS_OPENVMS=0
AS_IF([test "x$sixel_openvms_mode" = "xyes"],
      [RUNTIME_ENV_IS_OPENVMS=1])
AC_SUBST([RUNTIME_ENV_IS_OPENVMS])

AM_INIT_AUTOMAKE([foreign subdir-objects tar-pax])
AC_REQUIRE_AUX_FILE([ar-lib])
AM_MAINTAINER_MODE([disable])
AM_SILENT_RULES([yes])
AM_CONDITIONAL([OPENVMS_GNV], [test "x$sixel_openvms_mode" = "xyes"])

# Let configure users override the MSVC companion tools explicitly while still
# allowing the defaults below to keep simple --host=*-msvc builds short.
AC_ARG_VAR([LD], [linker command for MSVC-style Autotools builds])
AC_ARG_VAR([AR], [archiver command])
AC_ARG_VAR([ARFLAGS], [archiver flags])
AC_ARG_VAR([NM], [symbol lister command])
AC_ARG_VAR([STRIP], [strip command])
AC_ARG_VAR([RANLIB], [archive index command])

AS_IF([test "x$ac_env_ARFLAGS_set" != "xset"], [
  # Automake historically defaulted non-libtool archive rules to "cr"; keep
  # that behavior now that ARFLAGS is an explicit configure variable.
  ARFLAGS=cr
])

# Optional runtime path prefix for test commands.
#
# This is primarily used by MSYS2+MSVC jobs that depend on external DLLs
# provided by package managers (for example vcpkg). The value is prepended to
# the runtime shared-library search variable by test helpers.
AC_ARG_VAR([SIXEL_TEST_ADDITIOANL_PATH],
           [additional runtime library search path for test execution])
# Accept the correctly-spelled alias as an override while preserving backward
# compatibility with existing CI jobs and templates that use the legacy name.
AC_ARG_VAR([SIXEL_TEST_ADDITIONAL_PATH],
           [alias of SIXEL_TEST_ADDITIOANL_PATH])
AS_IF([test -n "$SIXEL_TEST_ADDITIONAL_PATH"], [
  SIXEL_TEST_ADDITIOANL_PATH="$SIXEL_TEST_ADDITIONAL_PATH"
])
AC_SUBST([SIXEL_TEST_ADDITIOANL_PATH])

AC_CONFIG_SRCDIR([src/fromsixel.c])
AC_CONFIG_HEADERS([config.h])
AC_CONFIG_MACRO_DIR([m4])

# Check once whether the compiler accepts the builtin mismatch pragma.
AC_DEFUN([AC_CHECK_GCC_DIAG_WBUILTIN_DECL_MISMATCH], [
  AC_REQUIRE([AC_PROG_CC])
  AC_LANG_PUSH([C])
  AC_CACHE_CHECK([whether compiler accepts -Wbuiltin-declaration-mismatch pragma],
                 [ac_cv_c_pragma_wbuiltin_decl_mismatch],
                 [AC_COMPILE_IFELSE(
                    [AC_LANG_PROGRAM([[
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wbuiltin-declaration-mismatch"
#endif
                    ]], [[return 0;]])],
                    [ac_cv_c_pragma_wbuiltin_decl_mismatch=yes],
                    [ac_cv_c_pragma_wbuiltin_decl_mismatch=no])])
  AC_LANG_POP([C])
])

# Run AC_CHECK_HEADERS checks in parallel using per-header directories.
# This mirrors AC_CHECK_HEADERS behavior while reducing overall configure time
# on systems with multiple CPUs.
AC_DEFUN([AC_CHECK_HEADERS_PARALLEL], [
  AC_REQUIRE([AX_COUNT_CPUS])
  AC_REQUIRE([AC_PROG_CC])
  AC_LANG_PUSH([C])
  m4_foreach_w([ac_check_header], [$1], [
    AH_TEMPLATE([HAVE_]AS_TR_CPP([ac_check_header]),
                [Define to 1 if you have the <]ac_check_header[> header file.])
  ])
  m4_ifval([$4], [ac_check_headers_parallel_includes="$4"],
           [ac_check_headers_parallel_includes=""])
  ac_check_headers_parallel_dir="accheckheaders$$"
  ac_check_headers_parallel_confdefs="$ac_pwd/confdefs.h"
  ac_check_headers_parallel_list="$1"
  ac_check_headers_parallel_todo=""
  ac_check_headers_parallel_cached=""
  ac_check_headers_parallel_active=0
  ac_check_headers_parallel_max="$CPU_COUNT"
  ac_check_headers_parallel_batch_pids=""

  if test "x$sixel_openvms_mode" = "xyes"; then
    # OpenVMS/GNV can lose child statuses for background configure probes.
    ac_check_headers_parallel_max=1
  fi

  # Limit parallelism by CPU_COUNT, falling back to 1 on invalid values.
  case "$ac_check_headers_parallel_max" in
    ''|*[!0123456789]*)
      ac_check_headers_parallel_max=1
      ;;
    0)
      ac_check_headers_parallel_max=1
      ;;
  esac

  # Split cached and non-cached headers to avoid needless checks.
  for ac_check_header in $ac_check_headers_parallel_list; do
    ac_check_headers_parallel_cache=\
`printf '%s\n' "$ac_check_header" | $as_tr_sh`
    eval "ac_check_headers_parallel_has_cache=\
\${ac_cv_header_$ac_check_headers_parallel_cache+set}"
    if test "x$ac_check_headers_parallel_has_cache" = "xset"; then
      ac_check_headers_parallel_cached=\
"$ac_check_headers_parallel_cached $ac_check_header"
    else
      ac_check_headers_parallel_todo=\
"$ac_check_headers_parallel_todo $ac_check_header"
    fi
  done

  # Run preprocessor tests in parallel in per-header directories to avoid
  # collisions on conftest files and logs.
  if test "x$ac_check_headers_parallel_todo" != "x"; then
    AS_MKDIR_P(["$ac_check_headers_parallel_dir"])
    for ac_check_header in $ac_check_headers_parallel_todo; do
      ac_check_headers_parallel_cache=\
`printf '%s\n' "$ac_check_header" | $as_tr_sh`
      ac_check_headers_parallel_subdir=\
"$ac_check_headers_parallel_dir/$ac_check_headers_parallel_cache"
      AS_MKDIR_P(["$ac_check_headers_parallel_subdir"])
      (
        cd "$ac_check_headers_parallel_subdir" || exit 1
        cat "$ac_check_headers_parallel_confdefs" - <<_ACEOF \
> conftest.$ac_ext
/* end confdefs.h.  */
$ac_check_headers_parallel_includes
#include <$ac_check_header>
_ACEOF
        if ac_fn_c_try_cpp "$LINENO"; then
          printf '%s\n' yes > conftest.out
        else
          printf '%s\n' no > conftest.out
        fi
      ) &
      ac_check_headers_parallel_batch_pids=\
"$ac_check_headers_parallel_batch_pids $!"
      ac_check_headers_parallel_active=$((ac_check_headers_parallel_active + 1))
      if test "$ac_check_headers_parallel_active" -ge \
              "$ac_check_headers_parallel_max"; then
        for ac_check_headers_parallel_pid in \
$ac_check_headers_parallel_batch_pids; do
          wait "$ac_check_headers_parallel_pid"
        done
        ac_check_headers_parallel_batch_pids=""
        ac_check_headers_parallel_active=0
      fi
    done
  fi

  for ac_check_headers_parallel_pid in \
$ac_check_headers_parallel_batch_pids; do
    wait "$ac_check_headers_parallel_pid"
  done

  # Report results and update cache/defines serially for stable output.
  for ac_check_header in $ac_check_headers_parallel_list; do
    AC_MSG_CHECKING([for $ac_check_header])
    ac_check_headers_parallel_cache=\
`printf '%s\n' "$ac_check_header" | $as_tr_sh`
    eval "ac_check_headers_parallel_result=\
\${ac_cv_header_$ac_check_headers_parallel_cache-no}"
    if test "x$ac_check_headers_parallel_result" = "xno"; then
      ac_check_headers_parallel_subdir=\
"$ac_check_headers_parallel_dir/$ac_check_headers_parallel_cache"
      if test -f "$ac_check_headers_parallel_subdir/conftest.out"; then
        IFS= read -r ac_check_headers_parallel_result \
          < "$ac_check_headers_parallel_subdir/conftest.out"
      fi
    fi
    AC_MSG_RESULT([$ac_check_headers_parallel_result])
    AS_VAR_SET([ac_cv_header_$ac_check_headers_parallel_cache],
               [$ac_check_headers_parallel_result])
    if test "x$ac_check_headers_parallel_result" = "xyes"; then
      ac_check_headers_parallel_define=\
`printf '%s\n' "$ac_check_header" | $as_tr_cpp`
      AC_DEFINE_UNQUOTED([HAVE_$ac_check_headers_parallel_define], [1],
                         [Define to 1 if you have the <$ac_check_header> \
header file.])
      m4_ifval([$2], [$2], [:])
    else
      m4_ifval([$3], [$3], [:])
    fi
  done

  if test -d "$ac_check_headers_parallel_dir"; then
    rm -rf "$ac_check_headers_parallel_dir"
  fi
  AC_LANG_POP([C])
])

# Run AC_CHECK_FUNCS checks in parallel using per-function directories.
# This mirrors AC_CHECK_FUNCS behavior while reducing overall configure time
# on systems with multiple CPUs.
AC_DEFUN([AC_CHECK_FUNCS_PARALLEL], [
  AC_REQUIRE([AX_COUNT_CPUS])
  AC_REQUIRE([AC_CHECK_GCC_DIAG_WBUILTIN_DECL_MISMATCH])
  AC_REQUIRE([AC_PROG_CC])
  AC_LANG_PUSH([C])
  m4_foreach_w([ac_check_func], [$1], [
    AH_TEMPLATE([HAVE_]AS_TR_CPP([ac_check_func]),
                [Define to 1 if you have the `]ac_check_func[' function.])
  ])
  m4_ifval([$4], [ac_check_funcs_parallel_includes="$4"],
           [ac_check_funcs_parallel_includes=""])
  AC_CACHE_CHECK([for -fno-builtin],
                 [ac_cv_c_no_builtin],
                 [ac_check_funcs_parallel_save_CFLAGS=$CFLAGS
                  CFLAGS="$CFLAGS -fno-builtin"
                  AC_COMPILE_IFELSE([AC_LANG_PROGRAM([], [])],
                                    [ac_cv_c_no_builtin=yes],
                                    [ac_cv_c_no_builtin=no])
                  CFLAGS=$ac_check_funcs_parallel_save_CFLAGS])
  ac_check_funcs_parallel_cflags=""
  if test "x$ac_cv_c_no_builtin" = "xyes"; then
    ac_check_funcs_parallel_cflags="-fno-builtin"
  fi
  ac_check_funcs_parallel_dir="accheckfuncs$$"
  ac_check_funcs_parallel_confdefs="$ac_pwd/confdefs.h"
  ac_check_funcs_parallel_list="$1"
  ac_check_funcs_parallel_todo=""
  ac_check_funcs_parallel_cached=""
  ac_check_funcs_parallel_active=0
  ac_check_funcs_parallel_max="$CPU_COUNT"
  ac_check_funcs_parallel_batch_pids=""
  ac_check_funcs_parallel_diag_mismatch_pragma=""
  ac_check_funcs_parallel_diag_mismatch_pragma_end=""

  if test "x$sixel_openvms_mode" = "xyes"; then
    # OpenVMS/GNV can lose child statuses for background configure probes.
    ac_check_funcs_parallel_max=1
  fi

  # Only emit the pragma when the compiler supports it.
  if test "x$ac_cv_c_pragma_wbuiltin_decl_mismatch" = "xyes"; then
    ac_check_funcs_parallel_diag_mismatch_pragma='
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wbuiltin-declaration-mismatch"
#endif
'
    ac_check_funcs_parallel_diag_mismatch_pragma_end='
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
'
  fi

  # Limit parallelism by CPU_COUNT, falling back to 1 on invalid values.
  case "$ac_check_funcs_parallel_max" in
    ''|*[!0123456789]*)
      ac_check_funcs_parallel_max=1
      ;;
    0)
      ac_check_funcs_parallel_max=1
      ;;
  esac

  # Split cached and non-cached functions to avoid needless checks.
  for ac_func in $ac_check_funcs_parallel_list; do
    eval "ac_check_funcs_parallel_has_cache=\${ac_cv_func_$ac_func+set}"
    if test "x$ac_check_funcs_parallel_has_cache" = "xset"; then
      ac_check_funcs_parallel_cached="$ac_check_funcs_parallel_cached $ac_func"
    else
      ac_check_funcs_parallel_todo="$ac_check_funcs_parallel_todo $ac_func"
    fi
  done

  ac_check_funcs_parallel_save_CFLAGS=$CFLAGS
  if test "x$ac_check_funcs_parallel_cflags" != "x"; then
    CFLAGS="$CFLAGS $ac_check_funcs_parallel_cflags"
  fi

  # Run link tests in parallel in per-function directories to avoid
  # collisions on conftest files and logs.
  if test "x$ac_check_funcs_parallel_todo" != "x"; then
    AS_MKDIR_P(["$ac_check_funcs_parallel_dir"])
    for ac_func in $ac_check_funcs_parallel_todo; do
      ac_check_funcs_parallel_subdir=\
"$ac_check_funcs_parallel_dir/$ac_func"
      AS_MKDIR_P(["$ac_check_funcs_parallel_subdir"])
      (
        cd "$ac_check_funcs_parallel_subdir" || exit 1
        cat "$ac_check_funcs_parallel_confdefs" - <<_ACEOF \
> conftest.$ac_ext
/* end confdefs.h.  */
/* Define $ac_func to an innocuous variant, in case headers declare it. */
#define $ac_func innocuous_$ac_func

/* System header to define __stub macros and avoid conflicts. */
#include <limits.h>
$ac_check_funcs_parallel_includes
#undef $ac_func

/* Override any GCC internal prototype to avoid argument mismatch. */
#ifdef __cplusplus
extern "C"
#endif
$ac_check_funcs_parallel_diag_mismatch_pragma
char $ac_func (void);
$ac_check_funcs_parallel_diag_mismatch_pragma_end
/* The GNU C library defines this for functions which it implements to
   always fail with ENOSYS. */
#if defined __stub_$ac_func || defined __stub___$ac_func
choke me
#endif

int
main (void)
{
  return $ac_func ();
}
_ACEOF
        if ac_fn_c_try_link "$LINENO"; then
          printf '%s\n' yes > conftest.out
        else
          printf '%s\n' no > conftest.out
        fi
      ) &
      ac_check_funcs_parallel_batch_pids=\
"$ac_check_funcs_parallel_batch_pids $!"
      ac_check_funcs_parallel_active=$((ac_check_funcs_parallel_active + 1))
      if test "$ac_check_funcs_parallel_active" -ge \
              "$ac_check_funcs_parallel_max"; then
        for ac_check_funcs_parallel_pid in \
$ac_check_funcs_parallel_batch_pids; do
          wait "$ac_check_funcs_parallel_pid"
        done
        ac_check_funcs_parallel_batch_pids=""
        ac_check_funcs_parallel_active=0
      fi
    done
  fi

  for ac_check_funcs_parallel_pid in \
$ac_check_funcs_parallel_batch_pids; do
    wait "$ac_check_funcs_parallel_pid"
  done

  # Report results and update cache/defines serially for stable output.
  for ac_func in $ac_check_funcs_parallel_list; do
    AC_MSG_CHECKING([for $ac_func])
    eval "ac_check_funcs_parallel_result=\${ac_cv_func_$ac_func-no}"
    if test "x$ac_check_funcs_parallel_result" = "xno"; then
      ac_check_funcs_parallel_subdir=\
"$ac_check_funcs_parallel_dir/$ac_func"
      if test -f "$ac_check_funcs_parallel_subdir/conftest.out"; then
        IFS= read -r ac_check_funcs_parallel_result \
          < "$ac_check_funcs_parallel_subdir/conftest.out"
      fi
    fi
    AC_MSG_RESULT([$ac_check_funcs_parallel_result])
    AS_VAR_SET([ac_cv_func_$ac_func], [$ac_check_funcs_parallel_result])
    if test "x$ac_check_funcs_parallel_result" = "xyes"; then
      ac_check_funcs_parallel_define=\
`printf '%s\n' "$ac_func" | $as_tr_cpp`
      AC_DEFINE_UNQUOTED([HAVE_$ac_check_funcs_parallel_define], [1],
                         [Define to 1 if you have the `$ac_func' function.])
      m4_ifval([$2], [$2], [:])
    else
      m4_ifval([$3], [$3], [:])
    fi
  done

  CFLAGS=$ac_check_funcs_parallel_save_CFLAGS
  if test -d "$ac_check_funcs_parallel_dir"; then
    rm -rf "$ac_check_funcs_parallel_dir"
  fi
  AC_LANG_POP([C])
])

# Framework probe bodies are shared by the Darwin parallel driver and
# ordinary cached checks.  Keep feature decisions outside the cache body.
AC_DEFUN([LS_PROBE_COREGRAPHICS], [
  saved_LIBS="$LIBS"
  LIBS="$LIBS -framework CoreGraphics -framework ImageIO"
  AC_LINK_IFELSE(
      [AC_LANG_PROGRAM([[#include <CoreGraphics/CoreGraphics.h>
                         #include <ImageIO/ImageIO.h>]],
                       [[CGImageRef image = NULL;]])],
      [sixel_cv_macos_coregraphics=yes],
      [sixel_cv_macos_coregraphics=no])
  LIBS="$saved_LIBS"
])

AC_DEFUN([LS_PROBE_METAL], [
  AC_LANG_PUSH([Objective C])
  saved_LIBS="$LIBS"
  LIBS="$LIBS -framework Metal -framework Foundation"
  AC_LINK_IFELSE(
      [AC_LANG_PROGRAM([[#import <Foundation/Foundation.h>
#import <Metal/Metal.h>]],
                       [[@autoreleasepool {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    (void)device;
}
return 0;]])],
      [sixel_cv_macos_metal=yes],
      [sixel_cv_macos_metal=no])
  LIBS="$saved_LIBS"
  AC_LANG_POP([Objective C])
])

AC_DEFUN([LS_PROBE_APPKIT], [
  AC_LANG_PUSH([Objective C])
  saved_LIBS="$LIBS"
  LIBS="$LIBS -framework AppKit -framework Foundation"
  AC_LINK_IFELSE(
      [AC_LANG_PROGRAM([[#import <AppKit/AppKit.h>]],
                       [[@autoreleasepool {
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    return pb == nil;
}]])],
      [sixel_cv_macos_appkit=yes],
      [sixel_cv_macos_appkit=no])
  LIBS="$saved_LIBS"
  AC_LANG_POP([Objective C])
])

# Cache independent framework link tests in isolated directories.  Only the
# parent imports results and logs; workers must not update configuration
# defines or share conftest files.  The caller bounds workers by CPU_COUNT.
AC_DEFUN([LS_QUEUE_MACOS_PROBE], [
  AC_REQUIRE([AX_COUNT_CPUS])
  AC_CACHE_VAL([$1], [
    AS_MKDIR_P(["$sixel_macos_probe_dir/$1"])
    cp confdefs.h "$sixel_macos_probe_dir/$1/confdefs.h" ||
      AC_MSG_ERROR([could not prepare macOS framework probe])
    (
      cd "$sixel_macos_probe_dir/$1" || exit 1
      exec 5>probe.log
      $2
      AS_VAR_COPY([sixel_macos_probe_result], [$1])
      printf '%s\n' "$sixel_macos_probe_result" > result
    ) &
    sixel_macos_probe_pids="$sixel_macos_probe_pids $!"
    sixel_macos_probe_pending="$sixel_macos_probe_pending $1"
    sixel_macos_probe_active=$((sixel_macos_probe_active + 1))
    if test "$sixel_macos_probe_active" -ge "$sixel_macos_probe_max"; then
      sixel_wait_macos_probes ||
        AC_MSG_ERROR([could not run macOS framework probes])
    fi
  ])
])

# Run config.status with explicit parallelism based on AX_COUNT_CPUS.
# The flow is:
# 1) Save the caller's --no-create choice.
# 2) Prevent AC_OUTPUT from running config.status itself.
# 3) Re-run config.status with --jobs=$CPU_COUNT when allowed.
AC_DEFUN([AC_OUTPUT_PARALLEL], [
  AC_REQUIRE([AX_COUNT_CPUS])
  ls_saved_no_create=$no_create
  no_create=yes
  AS_IF([test "x$sixel_openvms_mode" = "xyes"], [
    # Some GNV probes can leave configure under a temporary directory.  Return
    # before AC_OUTPUT writes config.status and any generated build files.
    cd "$ac_pwd" || as_fn_exit $?
    PWD=$ac_pwd
    export PWD
    as_fn_unset OLDPWD
  ])
  AC_OUTPUT
  AS_IF([test "x$ls_saved_no_create" != xyes], [
    AS_IF([test "x$CPU_COUNT" = x || test "$CPU_COUNT" -lt 1 2>/dev/null], [
      CPU_COUNT=1
    ])
    AS_IF([test "x$sixel_openvms_mode" = "xyes"], [
      # config.status --jobs creates the same child-status hazards as the
      # background header/function probes on OpenVMS/GNV.
      CPU_COUNT=1
    ])
    AS_IF([test "$CPU_COUNT" -gt 1 2>/dev/null], [
      AC_CACHE_CHECK([whether config.status supports --jobs],
                     [ac_cv_config_status_jobs],
                     [ac_cv_config_status_jobs=no
                      if test -r "$CONFIG_STATUS"; then
                        # Prefer scanning the generated script directly so
                        # configure avoids spawning config.status just for
                        # capability detection.
                        while IFS= read -r ac_config_status_line; do
                          case " $ac_config_status_line " in
                            *" --jobs"*|*" --jobs="*)
                              ac_cv_config_status_jobs=yes
                              break
                              ;;
                          esac
                        done < "$CONFIG_STATUS"
                      fi
                      if test "x$ac_cv_config_status_jobs" != "xyes"; then
                        ac_config_status_help=`$SHELL $CONFIG_STATUS --help \
                          2>/dev/null`
                        case " $ac_config_status_help " in
                          *" --jobs"*|*" --jobs="*)
                            ac_cv_config_status_jobs=yes
                            ;;
                        esac
                      fi])
      AS_IF([test "x$ac_cv_config_status_jobs" = "xyes"],
            [ac_config_status_jobs="--jobs=$CPU_COUNT"],
            [ac_config_status_jobs=""])
    ], [
      ac_config_status_jobs=""
    ])
    AS_IF([test "x$sixel_openvms_mode" = "xyes"], [
      # config.status resolves Makefile.in and similar inputs relative to the
      # current directory, so return to the original build directory first.
      cd "$ac_pwd" || as_fn_exit $?
      PWD=$ac_pwd
      export PWD
      as_fn_unset OLDPWD

      # GNV /bin/sh can run the EXIT trap from helper subprocesses used while
      # config.status is still consuming its temporary AWK files.  It also
      # mishandles some Autoconf compound redirections against those files.
      # Disable the generated trap, split the fragile setup commands into
      # simple commands, and clean the temp directory explicitly at normal exit.
      $AWK '
        BEGIN {
          dollar = sprintf("%c", 36)
        }
        {
          line = $ 0
        }
        line ~ /test ! -d "[$]ac_tmp" \|\| rm -fr "[$]ac_tmp"; [}] && exit [$]exit_status/ {
          print "  { test ! -d \"" dollar "ac_tmp\" || rm -fr \"" \
                dollar "ac_tmp\" || :; }"
          print "  exit " dollar "exit_status"
          next
        }
        /^ac_tmp=[$]tmp$/ {
          print line
          print "trap - 0"
          next
        }
        line ~ /echo '\''BEGIN [{]'\'' >"[$]ac_tmp\/subs1[.]awk" &&$/ {
          sub(/ &&$/, "", line)
          print line
          next
        }
        line ~ /cat >>"[$]ac_tmp\/subs1[.]awk" <<\\?_ACAWK &&$/ {
          sub(/ &&$/, "", line)
          print line
          next
        }
        line ~ /if sed "s\/[$]ac_cr\/\/" < \/dev\/null/ {
          print "test -s \"" dollar "ac_tmp/subs1.awk\" || \\"
          print "  as_fn_error " dollar "? \"could not setup config files machinery\" \"" dollar "LINENO\" 5"
          print "if sed \"s/" dollar "ac_cr//\" < /dev/null > /dev/null 2>&1; then"
          print "  sed \"s/" dollar "ac_cr\\" dollar "//; s/" \
                dollar "ac_cr/" dollar "ac_cs_awk_cr/g\" < \"" \
                dollar "ac_tmp/subs1.awk\" > \"" dollar "ac_tmp/subs.awk\" || \\"
          print "    as_fn_error " dollar "? \"could not setup config files machinery\" \"" dollar "LINENO\" 5"
          print "else"
          print "  cat < \"" dollar "ac_tmp/subs1.awk\" > \"" \
                dollar "ac_tmp/subs.awk\" || \\"
          print "    as_fn_error " dollar "? \"could not setup config files machinery\" \"" dollar "LINENO\" 5"
          print "fi"
          print "test -s \"" dollar "ac_tmp/subs.awk\" \\"
          skip = 1
          next
        }
        line ~ /cat >"[$]ac_tmp\/defines[.]awk" <<\\_ACAWK \|\|/ {
          print "cat >\"" dollar "ac_tmp/defines.awk\" <<\\_ACAWK"
          header = 1
          next
        }
        header && /could not setup config headers machinery/ {
          print "test -s \"" dollar "ac_tmp/defines.awk\" || \\"
          print line
          header = 0
          next
        }
        skip && /\|\| as_fn_error/ {
          print line
          skip = 0
          next
        }
        skip {
          next
        }
        /^as_fn_exit 0$/ && !done {
          print "{ test ! -d \"" dollar "ac_tmp\" || rm -fr \"" \
                dollar "ac_tmp\" || :; }"
          done = 1
        }
        { print line }
      ' "$CONFIG_STATUS" > "$CONFIG_STATUS.tmp" &&
        mv "$CONFIG_STATUS.tmp" "$CONFIG_STATUS" &&
        chmod +x "$CONFIG_STATUS" || as_fn_exit $?
    ])
    $SHELL $CONFIG_STATUS $ac_config_status_jobs $ac_config_status_args \
      || as_fn_exit $?
  ])
  no_create=$ls_saved_no_create
])

AC_PROG_AWK

# Detect emscripten toolchain intent from either host triple or CC early.
# This must run before AC_PROG_CC so config.log records CC=emcc directly.
sixel_emcc_basename=`AS_BASENAME(["$CC"])`
sixel_emscripten_mode=no
case "$host_os" in
  emscripten*)
    sixel_emscripten_mode=yes
    ;;
esac
case "$host" in
  wasm32*-*-*emscripten*)
    sixel_emscripten_mode=yes
    ;;
esac
case "$sixel_emcc_basename" in
  emcc|emcc.py|emcc.bat)
    sixel_emscripten_mode=yes
    ;;
esac
if test "x$sixel_emscripten_mode" = "xyes" &&
   test "x$host_os" != "xemscripten"; then
  host_cpu=wasm32
  host_vendor=unknown
  host_os=emscripten
  host="$host_cpu-$host_vendor-$host_os"
  AC_MSG_NOTICE([forcing host triplet to $host from emscripten toolchain hints])
fi
if test "x$sixel_emscripten_mode" = "xyes" &&
   test "x$ac_env_CC_set" != "xset"; then
  CC=emcc
  AC_PATH_PROG([SIXEL_EMSCRIPTEN_CC], [emcc])
  if test -n "$SIXEL_EMSCRIPTEN_CC"; then
    CC="$SIXEL_EMSCRIPTEN_CC"
  fi
fi

# Detect MSVC toolchain intent before AC_PROG_CC and LT_INIT.  This lets a
# simple --host=*-windows-msvc select cl.exe, while CC=cl/clang-cl can imply the
# MSVC host ABI when the caller did not pass --host explicitly.
sixel_msvc_mode=no
case "$host_os" in
  windows-msvc*|msvc*)
    sixel_msvc_mode=yes
    ;;
esac
for sixel_cc_word in $CC; do
    case "$sixel_cc_word" in
      --driver-mode=cl|*clang-cl*|*clang-cl.exe)
        sixel_msvc_mode=yes
        ;;
      cl|cl.exe|*/cl|*/cl.exe|*\\cl|*\\cl.exe)
        sixel_msvc_mode=yes
        ;;
    esac
done
if test "x$sixel_msvc_mode" = "xyes" &&
   test "x$host_alias" = "x"; then
  host_vendor=pc
  host_os=windows-msvc
  host="$host_cpu-$host_vendor-$host_os"
  AC_MSG_NOTICE([forcing host triplet to $host from MSVC compiler hints])
fi
if test "x$sixel_msvc_mode" = "xyes" &&
   test "x$ac_env_CC_set" != "xset"; then
  CC=cl
  AC_CHECK_PROGS([SIXEL_MSVC_CC], [cl cl.exe clang-cl clang-cl.exe], [cl])
  if test -n "$SIXEL_MSVC_CC"; then
    CC="$SIXEL_MSVC_CC"
  fi
fi

AS_IF([test "x$sixel_openvms_mode" = "xyes" &&
       test "x$ac_env_AR_set" != "xset"], [
  sixel_openvms_ar_wrapper=`cd "$srcdir" && pwd`/openvms/gnv-ar.sh
  AR="${CONFIG_SHELL-$SHELL} $sixel_openvms_ar_wrapper ar"
])

AS_IF([test "x$sixel_openvms_mode" = "xyes" &&
       test "${RM+set}" != set], [
  sixel_openvms_rm_wrapper=`cd "$srcdir" && pwd`/openvms/gnv-rm.sh
  RM="${CONFIG_SHELL-$SHELL} $sixel_openvms_rm_wrapper -f"
])

AS_IF([test "x$sixel_openvms_mode" = "xyes" &&
       test "${enable_dependency_tracking+set}" != set], [
  # Automake bootstraps dependency fragments by piping generated Makefiles
  # back into make.  GNV make can hang there after config.status has already
  # generated all build files, so default to the documented fallback.
  enable_dependency_tracking=no
])

AS_CASE([$host_os], [wasi*], [
  # The SDK accepts an explicit .wasm suffix, but the default output is a.out.
  ac_cv_exeext=.wasm
  # wasi-libc's allocator returns storage for these zero-size requests.
  : "${ac_cv_func_malloc_0_nonnull=yes}"
  : "${ac_cv_func_realloc_0_nonnull=yes}"
])
AM_CONDITIONAL([WASI_BUILD], [case "$host_os" in wasi*) true;; *) false;; esac])

AC_PROG_CC

AS_CASE([$host_os], [wasi*], [
  # lsqa uses setjmp/longjmp even with the builtin image loaders.
  CFLAGS="$CFLAGS -mllvm -wasm-enable-sjlj -mllvm -wasm-use-legacy-eh=false"
  CPPFLAGS="$CPPFLAGS -D_WASI_EMULATED_PROCESS_CLOCKS"
  LDFLAGS="$LDFLAGS -Wl,-z,stack-size=786432"
  LIBS="-lsetjmp -lwasi-emulated-process-clocks $LIBS"
  enable_shared=no
  AC_DEFINE([HAVE_WASI_API_H], [1], [Define to 1 for WASI libc.])
])
# clang-cl accepts -o for the object but derives gcov files from the source
# basename. Use Automake's native -Fo translation even when its -c/-o probe
# succeeds, so different directories can contain equally named sources.
# A command already wrapped by Automake starts with the adapter, not clang-cl.
for sixel_cc_driver in $CC; do
  break
done
case "$sixel_cc_driver" in
  clang-cl|*/clang-cl|*\\clang-cl|clang-cl.exe|*/clang-cl.exe|*\\clang-cl.exe)
    CC="$SHELL $am_aux_dir/compile $CC"
    ;;
esac
AS_IF([test "x$sixel_openvms_mode" = "xyes" &&
       test "x$ac_env_CC_set" != "xset"], [
  sixel_openvms_cc_wrapper=`cd "$srcdir" && pwd`/openvms/gnv-cc.sh
  CC="${CONFIG_SHELL-$SHELL} $sixel_openvms_cc_wrapper $CC"
])
AC_PROG_OBJC
AC_PROG_CPP
AC_PROG_INSTALL
AC_PROG_LN_S
AC_PROG_MAKE_SET
AC_PATH_PROG([UPDATE_MIME_DATABASE], [update-mime-database])

# Populate companion emscripten binutils when they are not explicitly provided.
if test "x$sixel_emscripten_mode" = "xyes"; then
  if test "x$ac_env_RANLIB_set" != "xset"; then
    AC_PATH_PROG([RANLIB], [emranlib], [ranlib])
  fi
  if test "x$ac_env_AR_set" != "xset"; then
    dnl emar is the canonical archiver wrapper; keep emer as compatibility fallback.
    AC_PATH_PROGS([AR], [emar emer], [ar])
  fi
  if test "x$ac_env_NM_set" != "xset"; then
    AC_PATH_PROGS([NM], [llvm-nm emnm], [nm])
  fi
  if test "x$ac_env_STRIP_set" != "xset"; then
    AC_PATH_PROG([STRIP], [emstrip], [strip])
  fi
fi

# Detect Microsoft Visual C compiler and clang-cl.  AC_PROG_CC may append
# a language-mode flag, and Automake may wrap CC with build-aux/compile, so
# inspect command words instead of matching the complete CC value.
using_cl=no
using_clangcl=no
for sixel_cc_word in $CC; do
    case "$sixel_cc_word" in
      --driver-mode=cl)
        using_cl=yes
        using_clangcl=yes
        ;;
      *clang-cl*|*clang-cl.exe)
        using_cl=yes
        using_clangcl=yes
        ;;
      cl|cl.exe|*/cl|*/cl.exe|*\\cl|*\\cl.exe)
        using_cl=yes
        ;;
    esac
done
AS_IF([test "x$using_cl" = "xyes"], [
  new_CFLAGS=
  for w in $CFLAGS; do
      test "$w" = "-g" || \
          new_CFLAGS="${new_CFLAGS:+$new_CFLAGS }$w"
  done
  CFLAGS="${new_CFLAGS:+$new_CFLAGS }-O2"
  LDFLAGS="$LDFLAGS -DEBUG"
  if test "x$ac_env_LD_set" != "xset"; then
      LD=link
  fi
  if test "x$ac_env_AR_set" != "xset"; then
      AR="${CONFIG_SHELL-$SHELL} $am_aux_dir/ar-lib lib"
  fi
  if test "x$ac_env_ARFLAGS_set" != "xset"; then
      ARFLAGS=cr
  fi
  if test "x$ac_env_NM_set" != "xset"; then
      NM="dumpbin -symbols"
  fi
  if test "x$ac_env_STRIP_set" != "xset"; then
      STRIP=:
  fi
  if test "x$ac_env_RANLIB_set" != "xset"; then
      RANLIB=:
  fi
])
AM_CONDITIONAL([USING_CL], [test "x$using_cl" = "xyes"])

SIXEL_COMPARE_SETUP
LT_INIT

# A DLL and its callers exchange FILE pointers and allocated memory. Separate
# static CRT instances cannot own those resources on each other's behalf.
AS_IF([test "x$using_cl" = xyes && test "x$enable_shared" = xyes], [
  sixel_msvc_crt_selected=no
  for sixel_crt_flag in $CPPFLAGS $CFLAGS; do
    case "$sixel_crt_flag" in
      -MD|-MDd|/MD|/MDd|-MT|-MTd|/MT|/MTd)
        sixel_msvc_crt_selected=yes ;;
    esac
  done
  AS_IF([test "x$sixel_msvc_crt_selected" = xno], [
    CFLAGS="$CFLAGS -MD"
  ])
  AC_MSG_CHECKING([whether shared MSVC builds use the shared CRT])
  AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[
#ifndef _DLL
#error A shared libsixel requires the shared MSVC CRT
#endif
  ]], [[]])], [AC_MSG_RESULT([yes])], [
    AC_MSG_RESULT([no])
    AC_MSG_ERROR([shared libsixel requires -MD or -MDd matching its consumers; use --disable-shared for a static CRT])
  ])
])

# Passing thousands of ordinary objects through Libtool's shell argument
# processing is expensive. Probe the compiler's response-file grammar by
# linking a referenced object; accepting an unused option is not sufficient.
# This is link-only so it also works while cross compiling. OpenVMS keeps
# its native linker option-file implementation instead.
AC_CACHE_CHECK([for the C compiler object response-file flag],
  [sixel_cv_cc_object_response_flag], [
  sixel_cv_cc_object_response_flag=no
  AS_IF([test "x$sixel_openvms_mode" != xyes], [
    AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
int sixel_response_probe(void) { return 0; }
]])], [
      mv conftest.$ac_objext conftest-response.$ac_objext
      printf '%s\n' "conftest-response.$ac_objext" > conftest-response.objects
      sixel_response_save_LIBS=$LIBS
      # A compiler may expand its response file into an oversized argv for
      # the linker. Prefer forwarding the list directly when it links.
      sixel_response_flags="-Wl,@ @"
      # clang-cl needs special forwarding to preserve linker response lines.
      AS_IF([test "x$using_clangcl" = xyes], [
        sixel_response_flag=-clang:-Wl,@
        sixel_response_flags=$sixel_response_flag
      ])
      for sixel_response_flag in $sixel_response_flags; do
        LIBS="${sixel_response_flag}conftest-response.objects $sixel_response_save_LIBS"
        AC_LINK_IFELSE([AC_LANG_PROGRAM([[
extern int sixel_response_probe(void);
]], [[return sixel_response_probe();]])], [
          sixel_cv_cc_object_response_flag=$sixel_response_flag
          break
        ])
      done
      LIBS=$sixel_response_save_LIBS
      rm -f conftest-response.$ac_objext conftest-response.objects
    ])
  ])
])
SIXEL_TEST_RUNNER_USE_RESPONSE_FILE=no
SIXEL_TEST_RUNNER_RESPONSE_FLAG=@
AS_IF([test "x$sixel_cv_cc_object_response_flag" != xno], [
  SIXEL_TEST_RUNNER_USE_RESPONSE_FILE=yes
  SIXEL_TEST_RUNNER_RESPONSE_FLAG=$sixel_cv_cc_object_response_flag
])
AC_SUBST([SIXEL_TEST_RUNNER_USE_RESPONSE_FILE])
AM_SUBST_NOTMAKE([SIXEL_TEST_RUNNER_USE_RESPONSE_FILE])
AC_SUBST([SIXEL_TEST_RUNNER_RESPONSE_FLAG])
AM_SUBST_NOTMAKE([SIXEL_TEST_RUNNER_RESPONSE_FLAG])

# The MSVC linker cannot combine batches into reloadable objects. Give
# Libtool the probed response syntax so long DLL links use the input list.
AS_IF([test "x$using_clangcl" = xyes &&
       test "x$enable_shared" = xyes], [
  AS_CASE([$host_os], [cygwin* | mingw* | windows*], [
    AS_IF([test "x$sixel_cv_cc_object_response_flag" != xno], [
      file_list_spec=$sixel_cv_cc_object_response_flag
    ])
  ])
])

# Libtool records the final library_names entry as the link library.
# LINK defaults to the versioned DLL basename, so give it that entry's path
# explicitly while preserving the DLL name and the object response file.
# Quote the shell argument without passing literal quotes to clang-cl.
AS_IF([test "x$using_clangcl" = xyes &&
       test "x$enable_shared" = xyes &&
       test "x$libext" = xlib], [
  AS_CASE([$host_os], [cygwin* | mingw* | windows*], [
    AS_CASE([$library_names_spec:$archive_cmds],
      [*' $libname.lib:'*' -link -dll~linknames='], [
      archive_cmds=${archive_cmds%'~linknames='}' -implib:'"'"'$tool_output_objdir$libname.lib'"'"'~linknames='
    ])
  ])
])

# A shell-wrapped Windows compiler can leave Libtool's runtime precedence
# unknown. Windows still searches PATH for build-tree DLLs in that mode.
AS_IF([test "x$version_type" = xwindows &&
       test "x$shlibpath_var" = xPATH &&
       test "x$shlibpath_overrides_runpath" = xunknown], [
  shlibpath_overrides_runpath=yes
])

# Expose libtool runtime metadata to test environments so shell tests can
# execute the real binaries directly without probing stale build artifacts.
AC_SUBST([SIXEL_LIBTOOL_OBJDIR], [$objdir])
AC_SUBST([SIXEL_LIBTOOL_SHLIBPATH_VAR], [$shlibpath_var])
AC_SUBST([SIXEL_SHLIBPATH_OVERRIDES_RUNPATH],
         [$shlibpath_overrides_runpath])
AC_SUBST([SIXEL_LIBTOOL_BUILD_LIBS], [$enable_shared])
# The test harness prepends libtool output directories to the runtime search
# variable.  When libtool requests PATH, we are executing under a shell
# environment where PATH itself remains colon-separated (including MSYS2), so
# use ':' to keep the path list parseable by child processes.
case "$shlibpath_var" in
  PATH)
    SIXEL_LIBTOOL_PATH_SEPARATOR=':'
    ;;
  *)
    SIXEL_LIBTOOL_PATH_SEPARATOR=':'
    ;;
esac
AC_SUBST([SIXEL_LIBTOOL_PATH_SEPARATOR])

# Detect concurrency for configure probes and configured output generation.
# Build concurrency is controlled separately by the caller's make invocation.
AX_COUNT_CPUS

AC_CACHE_CHECK([for date +%s.%N with sub-second resolution],
               [ac_cv_lso_date_epoch_nsec],
               [ac_cv_lso_date_epoch_nsec=no
                lso_date_sample1=`date +%s.%N 2>/dev/null`
                case $lso_date_sample1 in
                  *N*|*' '*|'') ;;
                  *.*)
                    sleep 0.02
                    lso_date_sample2=`date +%s.%N 2>/dev/null`
                    case $lso_date_sample2 in
                      *N*|*' '*|'') ;;
                      *.*)
                        if test "x$lso_date_sample1" != \
                                "x$lso_date_sample2"; then
                          # Keep this branch free from sed/awk so configure
                          # avoids extra forks on each probe run.
                          lso_date_frac=${lso_date_sample1#*.}
                          lso_date_frac_len=${#lso_date_frac}
                          if test "$lso_date_frac_len" -ge 3; then
                            ac_cv_lso_date_epoch_nsec=yes
                          fi
                        fi
                        ;;
                    esac
                    ;;
                esac])

AS_IF([test "x$ac_cv_lso_date_epoch_nsec" = "xyes"],
      [LSO_TAP_DATE_CMD='date +%s.%N'],
      [LSO_TAP_DATE_CMD=''])
AC_SUBST([LSO_TAP_DATE_CMD])

# Wasm targets cannot spawn the processes managed by lso-timeout.
case "$host_os" in
  mingw*|msys*|cygwin*|windows*|msvc*)
      build_windows=yes
      ;;
  *)
      build_windows=no
      ;;
esac
AM_CONDITIONAL([BUILDING_ON_WINDOWS],
               [test "x$build_windows" = "xyes"])

case "$host_os" in
  emscripten*|wasi*)
      build_lso_timeout=no
      ;;
  *)
      build_lso_timeout=yes
      ;;
esac
AM_CONDITIONAL([BUILD_LSO_TIMEOUT],
               [test "x$build_lso_timeout" = "xyes"])

AS_CASE([$host_os],
        [darwin*],
        [CPPFLAGS="$CPPFLAGS -D_DARWIN_C_SOURCE=1"
         AC_DEFINE([_DARWIN_C_SOURCE],
                   [1],
                   [Define to 1 to enable Darwin extensions])])

AS_IF([test "x$using_cl" = "xyes"], [
  # Autoconf's undeclared-builtin probe uses GCC-style -Werror, which
  # cl.exe parses as an invalid /W level before it reaches the test body.
  ac_cv_c_undeclared_builtin_options='none needed'
])

AC_CACHE_CHECK(
  [whether the selected compiler is pcc],
  [ac_cv_sixel_cc_is_pcc],
  [
   AC_COMPILE_IFELSE(
     [AC_LANG_SOURCE([[
       #ifndef __PCC__
       #error not pcc
       #endif
       int main(void) { return 0; }
     ]])],
     [ac_cv_sixel_cc_is_pcc=yes],
     [ac_cv_sixel_cc_is_pcc=no])
  ])

AS_IF([test "x$ac_cv_sixel_cc_is_pcc" = "xyes"], [
  # Some pcc builds cannot satisfy Autoconf's undeclared-builtin probe.
  # Pin this cache variable so configure does not abort before checks run.
  ac_cv_c_undeclared_builtin_options='none needed'

  # Newer glibc headers use __cold__, which pcc does not understand.
  # Define it away for all pcc Autotools builds.
  CPPFLAGS="$CPPFLAGS -D__cold__="

  AC_CACHE_CHECK(
    [whether the linker accepts -Wl,-z,noexecstack],
    [ac_cv_sixel_ld_noexecstack],
    [
     ac_sixel_save_LDFLAGS="$LDFLAGS"
     LDFLAGS="$LDFLAGS -Wl,-z,noexecstack"
     AC_LINK_IFELSE(
       [AC_LANG_PROGRAM([[]], [[]])],
       [ac_cv_sixel_ld_noexecstack=yes],
       [ac_cv_sixel_ld_noexecstack=no])
     LDFLAGS="$ac_sixel_save_LDFLAGS"
    ])
  AS_IF([test "x$ac_cv_sixel_ld_noexecstack" = "xyes"], [
    LDFLAGS="$LDFLAGS -Wl,-z,noexecstack"
  ])
])

# Enable warnings-as-errors only in CI so local builds stay flexible.
AS_IF([test "x$CI" != "x"], [
  if test "x$using_cl" = "xyes"; then
    CFLAGS="$CFLAGS -WX"
    OBJCFLAGS="$OBJCFLAGS -WX"
  elif test "x$sixel_openvms_mode" = "xyes"; then
    :
  else
    CFLAGS="$CFLAGS -Werror"
    OBJCFLAGS="$OBJCFLAGS -Werror"
  fi
])

AC_CACHE_CHECK(
  [whether the compiler can silence -Wtypedef-redefinition via pragmas],
  [ac_cv_have_diag_typedef_redef],
  [
   ac_save_CFLAGS="$CFLAGS"
   CFLAGS="$CFLAGS -Werror"
   AC_COMPILE_IFELSE(
     [AC_LANG_SOURCE([[
       #if defined(__clang__) || defined(__GNUC__)
       #pragma clang diagnostic push
       #pragma clang diagnostic ignored "-Wtypedef-redefinition"
       typedef int foo;
       typedef int foo;
       #pragma clang diagnostic pop
       #endif
     ]])],
     [ac_cv_have_diag_typedef_redef=yes],
     [ac_cv_have_diag_typedef_redef=no])
   CFLAGS="$ac_save_CFLAGS"
  ])

AS_IF([test "x$ac_cv_have_diag_typedef_redef" = "xyes"], [
  AC_DEFINE([HAVE_DIAGNOSTIC_TYPEDEF_REDEFINITION],
            [1],
            [Define to 1 if the compiler can ignore -Wtypedef-redefinition via pragmas])
])

AC_CACHE_CHECK(
  [whether the compiler can silence -Wdeprecated-declarations],
  [ac_cv_have_diag_deprecated_declarations],
  [
   ac_save_CFLAGS="$CFLAGS"
   CFLAGS="$CFLAGS -Werror"
   AC_COMPILE_IFELSE(
     [AC_LANG_SOURCE([[
       #if defined(__clang__)
       # pragma clang diagnostic push
       # pragma clang diagnostic ignored "-Wdeprecated-declarations"
       #elif defined(__GNUC__) && !defined(__PCC__)
       # pragma GCC diagnostic push
       # pragma GCC diagnostic ignored "-Wdeprecated-declarations"
       #else
       # error unsupported diagnostic pragma
       #endif

       __attribute__((deprecated)) static int
       sixel_deprecated_probe(void)
       {
         return 0;
       }

       static int
       sixel_deprecated_probe_caller(void)
       {
         return sixel_deprecated_probe();
       }

       #if defined(__clang__)
       # pragma clang diagnostic pop
       #elif defined(__GNUC__) && !defined(__PCC__)
       # pragma GCC diagnostic pop
       #endif

       int
       main(void)
       {
         return sixel_deprecated_probe_caller();
       }
     ]])],
     [ac_cv_have_diag_deprecated_declarations=yes],
     [ac_cv_have_diag_deprecated_declarations=no])
   CFLAGS="$ac_save_CFLAGS"
  ])

AS_IF([test "x$ac_cv_have_diag_deprecated_declarations" = "xyes"], [
AC_DEFINE([HAVE_DIAGNOSTIC_DEPRECATED_DECLARATIONS],
            [1],
            [Define to 1 if the compiler can ignore -Wdeprecated-declarations via pragmas])
])

# Compatibility tests intentionally call deprecated public interfaces. Keep
# the fallback flag test-only when the compiler lacks scoped pragmas (PCC).
SIXEL_TEST_DEPRECATED_CFLAGS=
AS_IF([test "x$ac_cv_have_diag_deprecated_declarations" != "xyes"], [
  AC_CACHE_CHECK([whether deprecated calls accept a test-only warning flag],
    [ac_cv_sixel_test_deprecated_flag], [
    ac_save_CFLAGS="$CFLAGS"
    CFLAGS="$CFLAGS -Werror -Wno-deprecated-declarations"
    AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
      __attribute__((deprecated)) int sixel_deprecated_test(void);
      int main(void) { return sixel_deprecated_test(); }
    ]])], [ac_cv_sixel_test_deprecated_flag=yes],
           [ac_cv_sixel_test_deprecated_flag=no])
    CFLAGS="$ac_save_CFLAGS"
  ])
  AS_IF([test "x$ac_cv_sixel_test_deprecated_flag" = "xyes"], [
    SIXEL_TEST_DEPRECATED_CFLAGS=-Wno-deprecated-declarations
  ])
])
AC_SUBST([SIXEL_TEST_DEPRECATED_CFLAGS])

AC_CACHE_CHECK(
  [whether the compiler can silence -Wanalyzer-fd-leak via pragmas],
  [ac_cv_have_diag_werror_analyzer_fd_leak],
  [
   ac_save_CFLAGS="$CFLAGS"
   CFLAGS="$CFLAGS -Werror"
   AC_COMPILE_IFELSE(
     [AC_LANG_SOURCE([[
       #pragma GCC diagnostic push
       #pragma GCC diagnostic ignored "-Wanalyzer-fd-leak"
       int main(void) { return 0; }
       #pragma GCC diagnostic pop
     ]])],
     [ac_cv_have_diag_werror_analyzer_fd_leak=yes],
     [ac_cv_have_diag_werror_analyzer_fd_leak=no])
   CFLAGS="$ac_save_CFLAGS"
  ])

AS_IF([test "x$ac_cv_have_diag_werror_analyzer_fd_leak" = "xyes"], [
  AC_DEFINE([HAVE_DIAGNOSTIC_WERROR_ANALYZER_FD_LEAK],
            [1],
            [Define to 1 if the compiler can ignore -Wanalyzer-fd-leak via pragmas])
])

AC_CACHE_CHECK(
  [whether the compiler can silence -Wanalyzer-malloc-leak via pragmas],
  [ac_cv_have_diag_wanalyzer_malloc_leak],
  [
   ac_save_CFLAGS="$CFLAGS"
   CFLAGS="$CFLAGS -Werror"
   AC_COMPILE_IFELSE(
     [AC_LANG_SOURCE([[
       #pragma GCC diagnostic push
       #pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
       int main(void) { return 0; }
       #pragma GCC diagnostic pop
     ]])],
     [ac_cv_have_diag_wanalyzer_malloc_leak=yes],
     [ac_cv_have_diag_wanalyzer_malloc_leak=no])
   CFLAGS="$ac_save_CFLAGS"
  ])

AS_IF([test "x$ac_cv_have_diag_wanalyzer_malloc_leak" = "xyes"], [
  AC_DEFINE([HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK],
            [1],
            [Define to 1 if the compiler can ignore -Wanalyzer-malloc-leak via pragmas])
])

AC_CACHE_CHECK(
  [whether the compiler can silence -Wanalyzer-out-of-bounds via pragmas],
  [ac_cv_have_diag_wanalyzer_out_of_bounds],
  [
   ac_save_CFLAGS="$CFLAGS"
   CFLAGS="$CFLAGS -Werror"
   AC_COMPILE_IFELSE(
     [AC_LANG_SOURCE([[
       #pragma GCC diagnostic push
       #pragma GCC diagnostic ignored "-Wanalyzer-out-of-bounds"
       int main(void) { return 0; }
       #pragma GCC diagnostic pop
     ]])],
     [ac_cv_have_diag_wanalyzer_out_of_bounds=yes],
     [ac_cv_have_diag_wanalyzer_out_of_bounds=no])
   CFLAGS="$ac_save_CFLAGS"
  ])

AS_IF([test "x$ac_cv_have_diag_wanalyzer_out_of_bounds" = "xyes"], [
  AC_DEFINE([HAVE_DIAGNOSTIC_WANALYZER_OUT_OF_BOUNDS],
            [1],
            [Define to 1 if the compiler can ignore -Wanalyzer-out-of-bounds via pragmas])
])

AC_CACHE_CHECK(
  [whether the compiler can silence -Wanalyzer-use-of-uninitialized-value via pragmas],
  [ac_cv_have_diag_wanalyzer_use_of_uninitialized_value],
  [
   ac_save_CFLAGS="$CFLAGS"
   CFLAGS="$CFLAGS -Werror"
   AC_COMPILE_IFELSE(
     [AC_LANG_SOURCE([[
       #pragma GCC diagnostic push
       #pragma GCC diagnostic ignored "-Wanalyzer-use-of-uninitialized-value"
       int main(void) { return 0; }
       #pragma GCC diagnostic pop
     ]])],
     [ac_cv_have_diag_wanalyzer_use_of_uninitialized_value=yes],
     [ac_cv_have_diag_wanalyzer_use_of_uninitialized_value=no])
   CFLAGS="$ac_save_CFLAGS"
  ])

AS_IF([test "x$ac_cv_have_diag_wanalyzer_use_of_uninitialized_value" = "xyes"], [
  AC_DEFINE([HAVE_DIAGNOSTIC_WANALYZER_USE_OF_UNINITIALIZED_VALUE],
            [1],
            [Define to 1 if the compiler can ignore -Wanalyzer-use-of-uninitialized-value via pragmas])
])

AC_ARG_ENABLE([analyzer],
              [AS_HELP_STRING([--enable-analyzer],
                              [enable compiler static analyzer mode
                               (default: no)])],
              [enable_analyzer="$enableval"],
              [enable_analyzer=no])

AS_CASE([$enable_analyzer],
        [yes|no],
        [],
        [AC_MSG_ERROR([invalid value for --enable-analyzer: $enable_analyzer])])

sixel_analyzer_mode="disabled"
sixel_analyzer_scan_build=""
sixel_analyzer_cflags=""
sixel_analyzer_status="disabled"

AS_IF([test "x$enable_analyzer" = "xyes"], [
  AS_IF([test "x$using_cl" = "xyes"], [
    sixel_analyzer_mode="msvc"
    sixel_analyzer_cflags="/W4 /analyze /wd28253"
    sixel_analyzer_status="msvc(/W4 /analyze /wd28253)"
  ], [
    case "$CC" in
      *clang*)
        sixel_analyzer_mode="clang"
        AC_PATH_PROGS([SIXEL_SCAN_BUILD],
                      [scan-build scan-build-18 scan-build-17 scan-build-16],
                      [])
        AS_IF([test "x$SIXEL_SCAN_BUILD" = "x"], [
          AC_MSG_ERROR([--enable-analyzer with clang requires scan-build (or versioned scan-build-18/17/16) in PATH])
        ])
        sixel_analyzer_scan_build="$SIXEL_SCAN_BUILD"
        sixel_analyzer_status="clang(scan-build=$SIXEL_SCAN_BUILD)"
        ;;
      *gcc*)
        sixel_analyzer_mode="gcc"
        sixel_analyzer_cflags="-O2 -fanalyzer"
        sixel_analyzer_status="gcc(-O2 -fanalyzer)"
        ;;
      *)
        AC_MSG_ERROR([--enable-analyzer is unsupported for compiler: $CC])
        ;;
    esac
  ])
])

AC_SUBST([SIXEL_ANALYZER_MODE], [$sixel_analyzer_mode])
AC_SUBST([SIXEL_SCAN_BUILD], [$sixel_analyzer_scan_build])

AC_ARG_ENABLE([sanitizer],
              [AS_HELP_STRING([--enable-sanitizer=@<:@no|address|undefined|address,undefined|memory|thread|function|implicit-integer-truncation|implicit-integer-sign-change|unsigned-integer-overflow|local-bounds|pointer-overflow|float-cast-overflow|cfi-icall|object-size|integer|float-divide-by-zero@:>@],
                              [enable sanitizer instrumentation and add
                               recommended compile/link flags
                               (default: no)])],
              [enable_sanitizer="$enableval"],
              [enable_sanitizer=no])
sixel_sanitizer_ignorelist_cflag="-fsanitize-ignorelist=\$(abs_top_srcdir)/build-aux/sanitizer-ignorelist.txt"
sixel_sanitizer_requires_lto=no
AS_CASE([$enable_sanitizer],
        [no],
        [sixel_sanitizer_cflags=""
         sixel_sanitizer_ldflags=""],
        [address],
        [sixel_sanitizer_cflags="-fsanitize=address -fsanitize-address-use-after-scope -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=address"],
        [undefined],
        [sixel_sanitizer_cflags="-fsanitize=undefined -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=undefined"],
        [address,undefined],
        [sixel_sanitizer_cflags="-fsanitize=address,undefined -fsanitize-address-use-after-scope -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=address,undefined"],
        [memory],
        [sixel_sanitizer_cflags="-fsanitize=memory -O1 -g -fno-omit-frame-pointer -fno-optimize-sibling-calls"
         sixel_sanitizer_ldflags="-fsanitize=memory"],
        [thread],
        [sixel_sanitizer_cflags="-fsanitize=thread -O1 -g -fno-omit-frame-pointer -fno-optimize-sibling-calls"
         sixel_sanitizer_ldflags="-fsanitize=thread"],
        [function],
        [sixel_sanitizer_cflags="-fsanitize=function -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=function"],
        [implicit-integer-truncation],
        [sixel_sanitizer_cflags="-fsanitize=undefined,implicit-integer-truncation,bounds $sixel_sanitizer_ignorelist_cflag -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=undefined,implicit-integer-truncation,bounds"],
        [implicit-integer-sign-change],
        [sixel_sanitizer_cflags="-fsanitize=undefined,implicit-integer-sign-change,bounds $sixel_sanitizer_ignorelist_cflag -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=undefined,implicit-integer-sign-change,bounds"],
        [unsigned-integer-overflow],
        [sixel_sanitizer_cflags="-fsanitize=undefined,unsigned-integer-overflow,bounds $sixel_sanitizer_ignorelist_cflag -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=undefined,unsigned-integer-overflow,bounds"],
        [local-bounds],
        [sixel_sanitizer_cflags="-fsanitize=local-bounds -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=local-bounds"],
        [pointer-overflow],
        [sixel_sanitizer_cflags="-fsanitize=pointer-overflow -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=pointer-overflow"],
        [float-cast-overflow],
        [sixel_sanitizer_cflags="-fsanitize=float-cast-overflow -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=float-cast-overflow"],
        [cfi-icall],
        [sixel_sanitizer_cflags="-fsanitize=cfi-icall -fno-sanitize-trap=cfi-icall -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=cfi-icall -fno-sanitize-trap=cfi-icall"
         sixel_sanitizer_requires_lto=yes],
        [object-size],
        [sixel_sanitizer_cflags="-fsanitize=undefined,object-size -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=undefined,object-size"],
        [integer],
        [sixel_sanitizer_cflags="-fsanitize=integer -fno-sanitize=unsigned-integer-overflow,unsigned-shift-base $sixel_sanitizer_ignorelist_cflag -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=integer"],
        [float-divide-by-zero],
        [sixel_sanitizer_cflags="-fsanitize=float-divide-by-zero -O1 -g -fno-omit-frame-pointer"
         sixel_sanitizer_ldflags="-fsanitize=float-divide-by-zero"],
        [AC_MSG_ERROR([invalid value for --enable-sanitizer: $enable_sanitizer])])
AC_MSG_CHECKING([which sanitizer profile is enabled])
AC_MSG_RESULT([$enable_sanitizer])

AC_ARG_ENABLE([lto],
              [AS_HELP_STRING([--enable-lto=@<:@no|full|thin@:>@],
                              [enable link-time optimization profile
                               (default: no)])],
              [enable_lto="$enableval"],
              [enable_lto=no])

AS_CASE([$enable_lto],
        [no|full|thin],
        [],
        [AC_MSG_ERROR([invalid value for --enable-lto: $enable_lto])])

AS_IF([test "x$sixel_sanitizer_requires_lto" = "xyes" &&
       test "x$enable_lto" = "xno"], [
  AC_MSG_ERROR([--enable-sanitizer=$enable_sanitizer requires --enable-lto=full or --enable-lto=thin])
])

AC_ARG_ENABLE([thinlto-cache],
              [AS_HELP_STRING([--enable-thinlto-cache],
                              [enable ThinLTO linker cache when
                               --enable-lto=thin (default: no)])],
              [enable_thinlto_cache="$enableval"],
              [enable_thinlto_cache=no])

AS_CASE([$enable_thinlto_cache],
        [yes|no],
        [],
        [AC_MSG_ERROR([invalid value for --enable-thinlto-cache: $enable_thinlto_cache])])

AC_ARG_WITH([thinlto-cache-dir],
            [AS_HELP_STRING([--with-thinlto-cache-dir=PATH],
                            [ThinLTO cache directory used when
                             --enable-thinlto-cache=yes])],
            [thinlto_cache_dir="$withval"],
            [thinlto_cache_dir=""])

ac_sixel_save_CFLAGS="$CFLAGS"
ac_sixel_save_LDFLAGS="$LDFLAGS"

sixel_lto_cflags=""
sixel_lto_ldflags=""
sixel_lto_status="disabled"

AS_IF([test "x$using_cl" = "xyes"], [
  AC_CACHE_CHECK(
    [whether the compiler and linker support MSVC LTO (-GL + -LTCG)],
    [ac_cv_sixel_lto_full_msvc],
    [
     CFLAGS="$ac_sixel_save_CFLAGS -GL"
     dnl Probe with plain '-LTCG'. The actual build flags below route this
     dnl through libtool's pass-through options to avoid '-L<dir>' parsing.
     LDFLAGS="$ac_sixel_save_LDFLAGS -LTCG"
     AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                    [ac_cv_sixel_lto_full_msvc=yes],
                    [ac_cv_sixel_lto_full_msvc=no])
    ])

  CFLAGS="$ac_sixel_save_CFLAGS"
  LDFLAGS="$ac_sixel_save_LDFLAGS"

  AS_CASE([$enable_lto],
          [no],
          [sixel_lto_status="disabled"],
          [full],
          [AS_IF([test "x$ac_cv_sixel_lto_full_msvc" != "xyes"],
                 [AC_MSG_ERROR([--enable-lto=full requested, but -GL + -LTCG are not supported by the current MSVC toolchain])])
           sixel_lto_cflags="-GL"
           dnl Keep '-LTCG' intact by passing it via libtool (-XCClinker).
           dnl This also avoids MSYS '/LTCG' path conversion issues.
           sixel_lto_ldflags="-XCClinker -LTCG"
           sixel_lto_status="full"],
          [thin],
          [AC_MSG_ERROR([--enable-lto=thin is unsupported with MSVC (cl.exe)])])

  AS_IF([test "x$enable_thinlto_cache" = "xyes"], [
    AC_MSG_ERROR([--enable-thinlto-cache requires --enable-lto=thin, which is unsupported with MSVC (cl.exe)])
  ])
], [
  AC_CACHE_CHECK(
    [whether the compiler and linker support -flto],
    [ac_cv_sixel_lto_full],
    [
     CFLAGS="$ac_sixel_save_CFLAGS -flto"
     LDFLAGS="$ac_sixel_save_LDFLAGS -flto"
     AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                    [ac_cv_sixel_lto_full=yes],
                    [ac_cv_sixel_lto_full=no])
    ])

  AC_CACHE_CHECK(
    [whether the compiler and linker support -flto=thin],
    [ac_cv_sixel_lto_thin],
    [
     CFLAGS="$ac_sixel_save_CFLAGS -flto=thin"
     LDFLAGS="$ac_sixel_save_LDFLAGS -flto=thin"
     AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                    [ac_cv_sixel_lto_thin=yes],
                    [ac_cv_sixel_lto_thin=no])
    ])

  CFLAGS="$ac_sixel_save_CFLAGS"
  LDFLAGS="$ac_sixel_save_LDFLAGS"

  AS_CASE([$enable_lto],
          [no],
          [sixel_lto_status="disabled"],
          [full],
          [AS_IF([test "x$ac_cv_sixel_lto_full" != "xyes"],
                 [AC_MSG_ERROR([--enable-lto=full requested, but -flto is not supported by the current compiler/linker])])
           sixel_lto_cflags="-flto"
           sixel_lto_ldflags="-flto"
           sixel_lto_status="full"],
          [thin],
          [AS_IF([test "x$ac_cv_sixel_lto_thin" != "xyes"],
                 [AC_MSG_ERROR([--enable-lto=thin requested, but -flto=thin is not supported by the current compiler/linker])])
           sixel_lto_cflags="-flto=thin"
           sixel_lto_ldflags="-flto=thin"
           sixel_lto_status="thin"])

  AS_IF([test "x$enable_thinlto_cache" = "xyes"], [
    AS_IF([test "x$enable_lto" != "xthin"], [
      AC_MSG_ERROR([--enable-thinlto-cache requires --enable-lto=thin])
    ])

    AS_IF([test "x$thinlto_cache_dir" = "x"], [
      thinlto_cache_dir='${TMPDIR-/tmp}/libsixel-thinlto-cache'
    ])

    sixel_thinlto_cache_flag="-Wl,--thinlto-cache-dir=$thinlto_cache_dir"

    AC_CACHE_CHECK(
      [whether the linker supports --thinlto-cache-dir],
      [ac_cv_sixel_thinlto_cache],
      [
       CFLAGS="$ac_sixel_save_CFLAGS $sixel_lto_cflags"
       LDFLAGS="$ac_sixel_save_LDFLAGS $sixel_lto_ldflags $sixel_thinlto_cache_flag"
       AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                      [ac_cv_sixel_thinlto_cache=yes],
                      [ac_cv_sixel_thinlto_cache=no])
      ])

    CFLAGS="$ac_sixel_save_CFLAGS"
    LDFLAGS="$ac_sixel_save_LDFLAGS"

    AS_IF([test "x$ac_cv_sixel_thinlto_cache" != "xyes"], [
      AC_MSG_ERROR([--enable-thinlto-cache requested, but linker does not support --thinlto-cache-dir])
    ])

    sixel_lto_ldflags="$sixel_lto_ldflags $sixel_thinlto_cache_flag"
    sixel_lto_status="thin+cache"
  ])
])

AC_MSG_CHECKING([which LTO profile is enabled])
AC_MSG_RESULT([$sixel_lto_status])

AC_ARG_ENABLE([pgo],
              [AS_HELP_STRING([--enable-pgo=@<:@no|generate|use@:>@],
                              [enable profile guided optimization mode
                               (default: no)])],
              [enable_pgo="$enableval"],
              [enable_pgo=no])

AS_CASE([$enable_pgo],
        [no|generate|use],
        [],
        [AC_MSG_ERROR([invalid value for --enable-pgo: $enable_pgo])])

AC_ARG_WITH([pgo-data],
            [AS_HELP_STRING([--with-pgo-data=PATH],
                            [PGO profile data directory used by
                             --enable-pgo=@<:@generate|use@:>@])],
            [pgo_data_path="$withval"],
            [pgo_data_path=""])

AC_ARG_WITH([pgo-profdata],
            [AS_HELP_STRING([--with-pgo-profdata=FILE],
                            [LLVM merged profile data file used by
                             --enable-pgo=use])],
            [pgo_profdata_file="$withval"],
            [pgo_profdata_file=""])

sixel_pgo_toolchain="gnu"
AS_CASE([$host_os],
        [msvc*],
        [sixel_pgo_toolchain="msvc"])
AS_IF([test "x$using_cl" = "xyes"], [
  sixel_pgo_toolchain="msvc"
])

sixel_pgo_cflags=""
sixel_pgo_ldflags=""
sixel_pgo_status="disabled"

AS_IF([test "x$enable_pgo" = "xgenerate" -a "x$pgo_data_path" != "x"], [
  AS_IF([test ! -d "$pgo_data_path"], [
    AC_MSG_NOTICE([creating PGO data directory: $pgo_data_path])
    mkdir -p "$pgo_data_path" || AC_MSG_ERROR([failed to create --with-pgo-data directory: $pgo_data_path])
  ])
])

AS_IF([test "x$enable_pgo" = "xgenerate"], [
  AS_IF([test "x$sixel_pgo_toolchain" = "xmsvc"], [
    AS_IF([test "x$pgo_profdata_file" != "x"], [
      AC_MSG_WARN([
        --with-pgo-profdata is ignored when --enable-pgo=generate with MSVC
      ])
    ])

    sixel_pgo_cflags="-GL"
    sixel_pgo_ldflags="-XCClinker -LTCG:PGINSTRUMENT"
    AS_IF([test "x$pgo_data_path" != "x"], [
      sixel_pgo_ldflags="$sixel_pgo_ldflags -PGD:$pgo_data_path"
      sixel_pgo_status="generate(msvc-pgd=$pgo_data_path)"
    ], [
      sixel_pgo_status="generate(msvc)"
    ])
  ], [
    AS_IF([test "x$pgo_profdata_file" != "x"], [
      AC_MSG_WARN([
        --with-pgo-profdata is ignored when --enable-pgo=generate is selected
      ])
    ])

    AS_IF([test "x$pgo_data_path" != "x"], [
      sixel_pgo_cflags="-fprofile-generate=$pgo_data_path"
      sixel_pgo_ldflags="-fprofile-generate=$pgo_data_path"
      sixel_pgo_status="generate(data=$pgo_data_path)"
    ], [
      sixel_pgo_cflags="-fprofile-generate"
      sixel_pgo_ldflags="-fprofile-generate"
      sixel_pgo_status="generate"
    ])
  ])
])

AS_IF([test "x$enable_pgo" = "xuse"], [
  AS_IF([test "x$sixel_pgo_toolchain" = "xmsvc"], [
    AS_IF([test "x$pgo_profdata_file" != "x"], [
      AC_MSG_ERROR([
        --with-pgo-profdata is not supported with MSVC; use --with-pgo-data for -PGD
      ])
    ])
    sixel_pgo_cflags="-GL"
    sixel_pgo_ldflags="-XCClinker -LTCG:PGOPTIMIZE"
    AS_IF([test "x$pgo_data_path" != "x"], [
      sixel_pgo_ldflags="$sixel_pgo_ldflags -PGD:$pgo_data_path"
      sixel_pgo_status="use(msvc-pgd=$pgo_data_path)"
    ], [
      sixel_pgo_status="use(msvc)"
    ])
  ], [
    AS_IF([test "x$pgo_profdata_file" != "x"], [
      AS_IF([test ! -f "$pgo_profdata_file"], [
        AC_MSG_ERROR([--with-pgo-profdata file not found: $pgo_profdata_file])
      ])

      dnl Clang consumes .profdata during compilation.
      dnl Passing -fprofile-instr-use to the linker can fail capability
      dnl probes even when compile-time PGO use is fully supported.
      sixel_pgo_cflags="-fprofile-instr-use=$pgo_profdata_file"
      sixel_pgo_ldflags=""
      sixel_pgo_status="use(profdata=$pgo_profdata_file)"
    ], [
      AS_IF([test "x$pgo_data_path" != "x"], [
        AS_IF([test ! -d "$pgo_data_path"], [
          AC_MSG_ERROR([--with-pgo-data directory not found: $pgo_data_path])
        ])
        sixel_pgo_cflags="-fprofile-use=$pgo_data_path"
        sixel_pgo_ldflags="-fprofile-use=$pgo_data_path"
        sixel_pgo_status="use(data=$pgo_data_path)"
      ], [
        sixel_pgo_cflags="-fprofile-use"
        sixel_pgo_ldflags="-fprofile-use"
        sixel_pgo_status="use"
      ])
    ])
  ])
])

AS_IF([test "x$enable_pgo" = "xno"], [
  AS_IF([test "x$pgo_data_path" != "x"], [
    AC_MSG_WARN([--with-pgo-data is ignored unless --enable-pgo is generate or use])
  ])
  AS_IF([test "x$pgo_profdata_file" != "x"], [
    AC_MSG_WARN([--with-pgo-profdata is ignored unless --enable-pgo=use])
  ])
])

AS_IF([test "x$enable_pgo" != "xno"], [
  AS_IF([test "x$enable_pgo" = "xuse" \
              -a "x$sixel_pgo_toolchain" != "xmsvc" \
              -a "x$pgo_profdata_file" = "x"], [
    dnl -fprofile-use may fail during probe when profile data is missing.
    dnl Skip this probe unless a concrete profdata file is provided.
    AC_MSG_NOTICE([
      skipping PGO capability probe for --enable-pgo=use without --with-pgo-profdata
    ])
  ], [
    AS_IF([test "x$enable_pgo" = "xuse" \
                -a "x$sixel_pgo_toolchain" = "xmsvc" \
                -a "x$pgo_data_path" = "x"], [
      dnl MSVC -LTCG:PGOPTIMIZE may require existing profile artifacts.
      dnl Skip probing when -PGD path is not provided.
      AC_MSG_NOTICE([
        skipping PGO capability probe for MSVC --enable-pgo=use without --with-pgo-data
      ])
    ], [
      AC_CACHE_CHECK(
        [whether the compiler and linker support $sixel_pgo_cflags],
        [ac_cv_sixel_pgo_mode],
        [
         dnl This probe checks flag availability, not warning policy.
         dnl Keep user-visible builds strict, but drop bare -Werror only
         dnl for this capability test to avoid false negatives when
         dnl profile/hash diagnostics are emitted by the backend.
         ac_sixel_pgo_probe_cflags=`AS_ECHO([" $ac_sixel_save_CFLAGS "]) \
           | sed 's/ -Werror / /g'`
         CFLAGS="$ac_sixel_pgo_probe_cflags $sixel_pgo_cflags"
         LDFLAGS="$ac_sixel_save_LDFLAGS $sixel_pgo_ldflags"
         AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                        [ac_cv_sixel_pgo_mode=yes],
                        [ac_cv_sixel_pgo_mode=no])
        ])

      CFLAGS="$ac_sixel_save_CFLAGS"
      LDFLAGS="$ac_sixel_save_LDFLAGS"

      AS_IF([test "x$ac_cv_sixel_pgo_mode" != "xyes"], [
        AC_MSG_ERROR([
          --enable-pgo=$enable_pgo requested, but PGO flags are not supported
        ])
      ])
    ])
  ])
])

AC_MSG_CHECKING([which PGO profile is enabled])
AC_MSG_RESULT([$sixel_pgo_status])

# GCC may emit -Wmissing-profile under -fprofile-use when some .gcda files
# are absent or stale. Keep CI strict generally, but avoid failing the whole
# PGO-use build on this diagnostic alone.
AS_IF([test "x$CI" != "x" \
            -a "x$enable_pgo" = "xuse" \
            -a "x$sixel_pgo_toolchain" = "xgnu"], [
  AC_CACHE_CHECK(
    [whether $CC supports -Wno-error=missing-profile],
    [ac_cv_cc_wno_error_missing_profile],
    [ac_save_CFLAGS="$CFLAGS"
     CFLAGS="$CFLAGS -Werror -Wno-error=missing-profile"
     AC_COMPILE_IFELSE([AC_LANG_PROGRAM([],[])],
                       [ac_cv_cc_wno_error_missing_profile=yes],
                       [ac_cv_cc_wno_error_missing_profile=no])
     CFLAGS="$ac_save_CFLAGS"])
  AS_IF([test "x$ac_cv_cc_wno_error_missing_profile" = "xyes"], [
    CFLAGS="$CFLAGS -Wno-error=missing-profile"
    AM_CFLAGS="$AM_CFLAGS -Wno-error=missing-profile"
  ])
])

# Clang PGO-use may report profile hash/control-flow mismatches as
# -Wbackend-plugin diagnostics. Keep CI strict in general, but avoid
# failing the whole PGO-use rebuild on this backend warning alone.
AS_IF([test "x$CI" != "x" \
            -a "x$enable_pgo" = "xuse" \
            -a "x$pgo_profdata_file" != "x"], [
  AC_CACHE_CHECK(
    [whether $CC supports -Wno-error=backend-plugin],
    [ac_cv_cc_wno_error_backend_plugin],
    [ac_save_CFLAGS="$CFLAGS"
     CFLAGS="$CFLAGS -Werror -Wno-error=backend-plugin"
     AC_COMPILE_IFELSE([AC_LANG_PROGRAM([],[])],
                       [ac_cv_cc_wno_error_backend_plugin=yes],
                       [ac_cv_cc_wno_error_backend_plugin=no])
     CFLAGS="$ac_save_CFLAGS"])
  AS_IF([test "x$ac_cv_cc_wno_error_backend_plugin" = "xyes"], [
    CFLAGS="$CFLAGS -Wno-error=backend-plugin"
    AM_CFLAGS="$AM_CFLAGS -Wno-error=backend-plugin"
  ])
])

AC_CACHE_CHECK(
  [whether ThreadSanitizer instrumentation is enabled],
  [ac_cv_sixel_tsan],
  [
   ac_save_CFLAGS="$CFLAGS"
   CFLAGS="$CFLAGS -Werror"
   AC_COMPILE_IFELSE(
     [AC_LANG_SOURCE([[
       #if defined(__has_feature)
       #if !__has_feature(thread_sanitizer)
       #error "TSan is not enabled"
       #endif
       #elif !defined(__SANITIZE_THREAD__)
       #error "TSan is not enabled"
       #endif
       int main(void) { return 0; }
     ]])],
     [ac_cv_sixel_tsan=yes],
     [ac_cv_sixel_tsan=no])
   CFLAGS="$ac_save_CFLAGS"
  ])
SIXEL_TSAN_BUILD="$ac_cv_sixel_tsan"
AC_SUBST([SIXEL_TSAN_BUILD])

AC_CACHE_CHECK(
  [whether MemorySanitizer instrumentation is enabled],
  [ac_cv_sixel_msan],
  [
   ac_save_CFLAGS="$CFLAGS"
   CFLAGS="$CFLAGS -Werror"
   AC_COMPILE_IFELSE(
     [AC_LANG_SOURCE([[
       #if defined(__has_feature)
       #if !__has_feature(memory_sanitizer)
       #error "MSan is not enabled"
       #endif
       #elif !defined(__SANITIZE_MEMORY__)
       #error "MSan is not enabled"
       #endif
       int main(void) { return 0; }
     ]])],
     [ac_cv_sixel_msan=yes],
     [ac_cv_sixel_msan=no])
   CFLAGS="$ac_save_CFLAGS"
  ])
SIXEL_MSAN_BUILD="$ac_cv_sixel_msan"
AC_SUBST([SIXEL_MSAN_BUILD])

# Options
AC_ARG_ENABLE([img2sixel],
              [AS_HELP_STRING([--disable-img2sixel],
                              [disable building the img2sixel utility (default: no)])],
              [],
              [enable_img2sixel=yes])
AM_CONDITIONAL(WANT_IMG2SIXEL, test x$enable_img2sixel != xno)
AS_IF([test "x$enable_img2sixel" != "xno"], [
  AC_DEFINE([HAVE_IMG2SIXEL],
            [1],
            [Define to 1 if img2sixel is enabled])
])

AC_ARG_ENABLE([sixel2png],
              [AS_HELP_STRING([--disable-sixel2png],
                              [disable building the sixel2png utility (default: no)])],
              [],
              [enable_sixel2png=yes])
AM_CONDITIONAL(WANT_SIXEL2PNG, test x$enable_sixel2png != xno)
AS_IF([test "x$enable_sixel2png" != "xno"], [
  AC_DEFINE([HAVE_SIXEL2PNG],
            [1],
            [Define to 1 if sixel2png is enabled])
])

AC_ARG_ENABLE([abort-trace],
              [AS_HELP_STRING([--enable-abort-trace],
                              [enable abort stack trace support for CLI tools
                               (default: auto)])],
              [enable_abort_trace="$enableval"],
              [enable_abort_trace="auto"])
AS_CASE([$enable_abort_trace],
        [yes|no|auto],
        [],
        [AC_MSG_ERROR([invalid value for --enable-abort-trace: $enable_abort_trace])])
AS_CASE([$host_os],
        [*emscripten*],
        [AS_IF([test "x$enable_abort_trace" = "xyes"],
               [AC_MSG_ERROR([--enable-abort-trace is not supported on emscripten])])
         enable_abort_trace="no"
         dnl Silence emcc pthreads/memory growth warning at link time.
         LDFLAGS="$LDFLAGS -Wno-pthreads-mem-growth"],
        [wasi*],
        [AS_IF([test "x$enable_abort_trace" = "xyes"],
               [AC_MSG_ERROR([--enable-abort-trace is not supported on WASI])])
         enable_abort_trace="no"],
        [mingw*|*mingw*|*ucrt*|*win32*|*windows*],
        [AS_IF([test "x$enable_abort_trace" = "xyes"],
               [AC_MSG_ERROR([--enable-abort-trace is not supported on this Windows environment])])
         enable_abort_trace="no"])
AM_CONDITIONAL([HAVE_ABORT_TRACE],
               [test "x$enable_abort_trace" != "xno"])

AC_ARG_ENABLE([emscripten-retain_compiler_settings],
              [AS_HELP_STRING([--disable-emscripten-retain_compiler_settings],
                              [disable -sRETAIN_COMPILER_SETTINGS=1 on emscripten builds (default: enabled)])],
              [],
              [enable_emscripten_retain_compiler_settings=yes])

AC_ARG_ENABLE([emscripten-noderawfs],
              [AS_HELP_STRING([--disable-emscripten-noderawfs],
                              [disable -sNODERAWFS=1 on emscripten builds (default: enabled)])],
              [],
              [enable_emscripten_noderawfs=yes])

AC_ARG_WITH([emscripten-stack_size],
            [AS_HELP_STRING([--with-emscripten-stack_size=SIZE],
                            [set emscripten stack size (default: 786432)])],
            [with_emscripten_stack_size="$withval"],
            [with_emscripten_stack_size="786432"])

AC_ARG_WITH([emscripten-initial_memory],
            [AS_HELP_STRING([--with-emscripten-initial_memory=SIZE],
                            [set emscripten initial memory (default: 268435456)])],
            [with_emscripten_initial_memory="$withval"],
            [with_emscripten_initial_memory="268435456"])

AC_ARG_WITH([emscripten-environment],
            [AS_HELP_STRING([--with-emscripten-environment=LIST],
                            [set emscripten ENVIRONMENT list])],
            [with_emscripten_environment="$withval"],
            [with_emscripten_environment=""])

AC_ARG_ENABLE([emscripten-allow_memory_growth],
              [AS_HELP_STRING([--disable-emscripten-allow_memory_growth],
                              [disable -sALLOW_MEMORY_GROWTH=1 on emscripten builds (default: enabled)])],
              [],
              [enable_emscripten_allow_memory_growth=yes])

AC_ARG_ENABLE([emscripten-single_file],
              [AS_HELP_STRING([--disable-emscripten-single_file],
                              [enable -sSINGLE_FILE=1 on emscripten builds (default: disabled)])],
              [],
              [enable_emscripten_single_file=yes])

AC_ARG_ENABLE([emscripten-wasm_bigint],
              [AS_HELP_STRING([--disable-emscripten-wasm_bigint],
                              [enable -sWASM_BIGINT=1 on emscripten builds (default: disabled)])],
              [],
              [enable_emscripten_wasm_bigint=yes])

AC_ARG_ENABLE([emscripten-assertions],
              [AS_HELP_STRING([--disable-emscripten-assertions],
                              [add -sASSERTIONS=0 on emscripten builds (default: disabled)])],
              [],
              [enable_emscripten_assertions=yes])

AC_ARG_ENABLE([emscripten-webgpu],
    [AS_HELP_STRING([--enable-emscripten-webgpu],
        [enable WebGPU palette application with Asyncify])],
    [], [enable_emscripten_webgpu=no])
AM_CONDITIONAL([HAVE_WEBGPU], [test "x$enable_emscripten_webgpu" = xyes])
EMSCRIPTEN_LDFLAGS=""
AS_IF([test "x$enable_emscripten_webgpu" = xyes], [
    AS_CASE([$host_os], [emscripten*], [],
        [AC_MSG_ERROR([--enable-emscripten-webgpu requires Emscripten])])
    AC_DEFINE([HAVE_WEBGPU], [1], [Enable WebGPU palette application.])
    EMSCRIPTEN_LDFLAGS="-sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=131072"
])
SIXEL_EMSCRIPTEN_STDIO=""
AC_SUBST(SIXEL_EMSCRIPTEN_STDIO)
AS_CASE([$host_os],
        [emscripten*],
        [AS_IF([test "x$enable_emscripten_retain_compiler_settings" = "xyes"],
               [EMSCRIPTEN_LDFLAGS="$EMSCRIPTEN_LDFLAGS -sRETAIN_COMPILER_SETTINGS=1"])
         AS_IF([test "x$enable_emscripten_noderawfs" = "xyes"],
               [SIXEL_EMSCRIPTEN_STDIO="`cd "$srcdir" && pwd`/build-aux/node-blocking-stdio.js"
                EMSCRIPTEN_LDFLAGS="$EMSCRIPTEN_LDFLAGS -sNODERAWFS=1 --pre-js $SIXEL_EMSCRIPTEN_STDIO"])
         AS_IF([test -n "$with_emscripten_stack_size"],
               [EMSCRIPTEN_LDFLAGS="$EMSCRIPTEN_LDFLAGS -sSTACK_SIZE=$with_emscripten_stack_size"])
         AS_IF([test -n "$with_emscripten_initial_memory"],
               [EMSCRIPTEN_LDFLAGS="$EMSCRIPTEN_LDFLAGS -sINITIAL_MEMORY=$with_emscripten_initial_memory"])
         AS_IF([test -n "$with_emscripten_environment"],
               [EMSCRIPTEN_LDFLAGS="$EMSCRIPTEN_LDFLAGS -sENVIRONMENT=$with_emscripten_environment"])
         AS_IF([test "x$enable_emscripten_allow_memory_growth" = "xyes"],
               [EMSCRIPTEN_LDFLAGS="$EMSCRIPTEN_LDFLAGS -sALLOW_MEMORY_GROWTH=1"])
         dnl These toggles intentionally follow the user-requested disable syntax.
         AS_IF([test "x$enable_emscripten_single_file" = "xno"],
               [EMSCRIPTEN_LDFLAGS="$EMSCRIPTEN_LDFLAGS -sSINGLE_FILE=1"])
         AS_IF([test "x$enable_emscripten_wasm_bigint" = "xno"],
               [EMSCRIPTEN_LDFLAGS="$EMSCRIPTEN_LDFLAGS -sWASM_BIGINT=1"])
         AS_IF([test "x$enable_emscripten_assertions" = "xno"],
               [EMSCRIPTEN_LDFLAGS="$EMSCRIPTEN_LDFLAGS -sASSERTIONS=0"])
         AS_IF([test -n "$EMSCRIPTEN_LDFLAGS"],
               [LDFLAGS="$LDFLAGS $EMSCRIPTEN_LDFLAGS"])])

sixel_emscripten_split_mode=no
AS_CASE([$host_os],
        [emscripten*],
        [AS_IF([test "x$enable_emscripten_single_file" = "xyes"],
               [sixel_emscripten_split_mode=yes])])
AM_CONDITIONAL([WITH_EMSCRIPTEN_SPLIT_MODE],
               [test "x$sixel_emscripten_split_mode" = "xyes"])

AC_ARG_ENABLE([threads],
              [AS_HELP_STRING([--disable-threads],
                              [disable internal threadpool support (default: auto)])],
              [],
              [enable_threads=auto])

AC_ARG_ENABLE([amalgamated-lib],
              [AS_HELP_STRING([--enable-amalgamated-lib],
                              [build libsixel from the amalgamated source
                               (default: no)])],
              [],
              [enable_amalgamated_lib=no])

AC_ARG_ENABLE([amalgamated-tools],
              [AS_HELP_STRING([--enable-amalgamated-tools],
                              [build CLI tools from the amalgamated source
                               (default: no)])],
              [],
              [enable_amalgamated_tools=no])

AS_IF([test "x$ac_cv_sixel_cc_is_pcc" = "xyes"], [
  AS_IF([test "x$enable_amalgamated_lib" = "xyes" \
      || test "x$enable_amalgamated_tools" = "xyes"], [
    AC_MSG_ERROR(
      [pcc does not support --enable-amalgamated-lib or --enable-amalgamated-tools; disable those options or use another compiler])
  ])
])

AM_CONDITIONAL([WANT_AMALGAMATED_LIB],
               [test "x$enable_amalgamated_lib" = "xyes"])
AM_CONDITIONAL([WANT_AMALGAMATED_TOOLS],
               [test "x$enable_amalgamated_tools" = "xyes"])

# This condition isolates "amalgamated tools only" builds so top-level make
# can serialize one-time amalgamation generation before phase2 starts.
AM_CONDITIONAL([WANT_AMALGAMATED_TOOLS_ONLY],
               [test "x$enable_amalgamated_tools" = "xyes" \
                && test "x$enable_amalgamated_lib" != "xyes"])

if test "x$enable_amalgamated_lib" = "xyes" \
   || test "x$enable_amalgamated_tools" = "xyes"; then
  want_amalgamated_sources=yes
else
  want_amalgamated_sources=no
fi
AM_CONDITIONAL([WANT_AMALGAMATED_SOURCES],
               [test "x$want_amalgamated_sources" = "xyes"])

AC_ARG_WITH([shebang-file],
            [AS_HELP_STRING([--with-shebang-file=PATH],
                            [prepend PATH contents to generated executables])],
            [with_shebang_file="$withval"],
            [with_shebang_file=""])

SIXEL_SHEBANG_FILE=""
if test -n "$with_shebang_file"; then
  AS_CASE([$host_os], [wasi*],
    [AC_MSG_ERROR([WASI executables use separate launchers])])
  AS_IF([test -f "$with_shebang_file"],
        [:],
        [AC_MSG_ERROR([unable to read --with-shebang-file: $with_shebang_file])])
  shebang_dir=`AS_DIRNAME(["$with_shebang_file"])`
  shebang_base=`AS_BASENAME(["$with_shebang_file"])`
  shebang_abs_dir=`cd "$shebang_dir" && pwd`
  SIXEL_SHEBANG_FILE="$shebang_abs_dir/$shebang_base"
fi

AC_SUBST([SIXEL_SHEBANG_FILE])
AC_SUBST([SIXEL_SHEBANG_HELPER],
         ["${top_srcdir}/build-aux/sixel-apply-shebang.sh"])
AM_CONDITIONAL([WITH_SHEBANG_FILE],
               [test -n "$SIXEL_SHEBANG_FILE"])

AC_ARG_ENABLE([thumbnailer-command],
              [AS_HELP_STRING([--enable-thumbnailer-command],
                              [install the sixel thumbnailer command (default: auto)])],
              [enable_thumbnailer_command=$enableval],
              [enable_thumbnailer_command=auto])

AS_CASE([$enable_thumbnailer_command],
        [yes|no|auto],
        [],
        [AC_MSG_ERROR([invalid value for --enable-thumbnailer-command: $enable_thumbnailer_command])])

THREAD_CPPFLAGS=""
THREAD_CFLAGS=""
THREAD_LIBS=""
ABORTTRACE_LIBS=""
have_threads="no"

# Emscripten may emit a post-link optimization warning when debug
# information is enabled. In CI we globally enable -Werror, so downgrade
# this specific diagnostic to keep capability checks deterministic.
EMCC_WNO_ERROR_LIMITED_POSTLINK_OPT=""
case "$host_os" in
  emscripten*)
    AC_CACHE_CHECK([
      whether $CC supports -Wno-error=limited-postlink-optimizations
    ],
    [ac_cv_cc_wno_error_limited_postlink_optimizations],
    [ac_save_CFLAGS="$CFLAGS"
     CFLAGS="$CFLAGS -Werror -Wno-error=limited-postlink-optimizations"
     AC_COMPILE_IFELSE([AC_LANG_PROGRAM([],[])],
                       [ac_cv_cc_wno_error_limited_postlink_optimizations=yes],
                       [ac_cv_cc_wno_error_limited_postlink_optimizations=no])
     CFLAGS="$ac_save_CFLAGS"])
    AS_IF([test "x$ac_cv_cc_wno_error_limited_postlink_optimizations" = xyes],
          [EMCC_WNO_ERROR_LIMITED_POSTLINK_OPT="-Wno-error=limited-postlink-optimizations"])
    ;;
esac

if test "x$enable_threads" != "xno"; then
  if test "x$build_windows" = "xyes"; then
    have_threads="yes"
  else
    AC_MSG_CHECKING([for pthreads])
    save_CFLAGS="$CFLAGS"
    save_LIBS="$LIBS"
    pthread_check_cflags="$CFLAGS -pthread"
    AS_IF([test -n "$EMCC_WNO_ERROR_LIMITED_POSTLINK_OPT"],
          [pthread_check_cflags="$pthread_check_cflags $EMCC_WNO_ERROR_LIMITED_POSTLINK_OPT"])
    CFLAGS="$pthread_check_cflags"
    LIBS="$LIBS -pthread"
    AC_LINK_IFELSE([AC_LANG_SOURCE([[
#include "$srcdir/build-aux/pthread-probe.c"
]])],
      [have_threads="yes"
       THREAD_CFLAGS="-pthread"
       THREAD_LIBS="-pthread"],
      [have_threads="no"])
    CFLAGS="$save_CFLAGS"
    LIBS="$save_LIBS"
    AC_MSG_RESULT([$have_threads])
    if test "x$have_threads" != "xyes"; then
      AC_MSG_CHECKING([for pthreads with -lpthread])
      LIBS="$save_LIBS -lpthread"
      AC_LINK_IFELSE([AC_LANG_SOURCE([[
#include "$srcdir/build-aux/pthread-probe.c"
]])],
        [have_threads="yes"
         THREAD_LIBS="-lpthread"])
      LIBS="$save_LIBS"
      AC_MSG_RESULT([$have_threads])
    fi
    if test "x$have_threads" != "xyes"; then
      if test "x$enable_threads" = "xyes"; then
        AC_MSG_FAILURE([pthread support is required when threads are enabled])
      fi
    fi
  fi
  if test "x$have_threads" = "xyes"; then
    AC_DEFINE([SIXEL_ENABLE_THREADS],
              [1],
              [Define to 1 if internal threadpool support is enabled])
    THREAD_CPPFLAGS="-DSIXEL_ENABLE_THREADS=1"
  else
    enable_threads=no
  fi
else
  enable_threads=no
fi
AM_CONDITIONAL([SIXEL_ENABLE_THREADS],
               [test "x$have_threads" = "xyes"])

AC_SUBST([THREAD_CPPFLAGS])
AC_SUBST([THREAD_CFLAGS])
AC_SUBST([THREAD_LIBS])

# A synchronous main must not starve JavaScript's worker cleanup messages.
# Apply these only to command-line programs, not library consumers/probes.
SIXEL_PROGRAM_LDFLAGS=""
AS_IF([test "x$have_threads" = "xyes"], [
  AS_CASE([$host_os], [emscripten*], [
    SIXEL_PROGRAM_LDFLAGS="-sPROXY_TO_PTHREAD=1 -sEXIT_RUNTIME=1"
  ])
])
AC_SUBST([SIXEL_PROGRAM_LDFLAGS])

thumbnailer_command_mode=$enable_thumbnailer_command
thumbnailer_auto_installed=no
message_thumbnailer=no

if test x$enable_sixel2png = xno; then
  enable_thumbnailer_command=no
  message_thumbnailer=no
fi

if test x$enable_thumbnailer_command = xauto; then
  datadir_expanded=`eval echo "$datadir"`
  sixel_thumbnailer_install=no
  xdg_data_dirs=$XDG_DATA_DIRS
  if test -z "$xdg_data_dirs"; then
    xdg_data_dirs="/usr/local/share:/usr/share"
  fi
  old_IFS=$IFS
  IFS=:
  for xdg_dir in $xdg_data_dirs; do
    if test -n "$xdg_dir"; then
      sixel_thumbnailer_candidate="$xdg_dir/thumbnailers"
      if test -d "$sixel_thumbnailer_candidate"; then
        sixel_thumbnailer_install=yes
        break
      fi
    fi
  done
  IFS=$old_IFS
  if test x$sixel_thumbnailer_install = xno; then
    if test -n "$HOME"; then
      sixel_thumbnailer_candidate="$HOME/.local/share/thumbnailers"
      if test -d "$sixel_thumbnailer_candidate"; then
        sixel_thumbnailer_install=yes
      fi
    fi
  fi
  if test x$sixel_thumbnailer_install = xno; then
    sixel_thumbnailer_candidate="$datadir_expanded/thumbnailers"
    if test -d "$sixel_thumbnailer_candidate"; then
      sixel_thumbnailer_install=yes
    fi
  fi
  if test x$sixel_thumbnailer_install = xyes; then
    enable_thumbnailer_command=yes
    thumbnailer_auto_installed=yes
  else
    enable_thumbnailer_command=no
  fi
fi
if test x$message_thumbnailer = xno; then
  if test x$enable_thumbnailer_command = xyes; then
    if test x$thumbnailer_command_mode = xauto; then
      if test x$thumbnailer_auto_installed = xyes; then
        message_thumbnailer=yes
      else
        message_thumbnailer=yes
      fi
    else
      message_thumbnailer=yes
    fi
  elif test x$thumbnailer_command_mode = xauto; then
    message_thumbnailer=no
  fi
fi

AM_CONDITIONAL([WANT_THUMBNAILER], [test x$enable_thumbnailer_command = xyes])

AC_ARG_WITH([gdk-pixbuf2],
            [AS_HELP_STRING([--with-gdk-pixbuf2],
                            [whether to build with gdk-pixbuf2 (default: no)])],
            [],
            [with_gdk_pixbuf2=no])

AC_ARG_ENABLE([gdk-pixbuf-loader],
              [AS_HELP_STRING([--enable-gdk-pixbuf-loader],
                              [Build gdk-pixbuf SIXEL loader])],
              [],
              [enable_gdk_pixbuf_loader=no])

AC_ARG_WITH([gd],
            [AS_HELP_STRING([--with-gd],
                            [whether to build with gd (default: no)])],
            [],
            [with_gd=no])

AC_ARG_WITH([coregraphics],
            [AS_HELP_STRING([--with-coregraphics],
                            [whether to build with CoreGraphics (default: auto)])],
            [],
            [with_coregraphics=auto])

AC_ARG_WITH([metal],
            [AS_HELP_STRING([--with-metal],
                            [whether to build with Metal GPU palette apply
                             (default: auto)])],
            [],
            [with_metal=auto])

AC_ARG_WITH([vulkan],
            [AS_HELP_STRING([--with-vulkan],
                            [whether to build with Vulkan compute GPU palette
                             apply on non-Metal hosts (default: auto)])],
            [],
            [with_vulkan=auto])

AC_ARG_WITH([shaderc],
            [AS_HELP_STRING([--with-shaderc],
                            [whether to compile Vulkan GLSL at runtime with
                             libshaderc (default: auto)])],
            [],
            [with_shaderc=auto])

AC_ARG_ENABLE([appkit],
              [AS_HELP_STRING([--disable-appkit],
                              [build the macOS clipboard backend without AppKit
                               (default: enable AppKit when available)])],
              [],
              [enable_appkit=yes])

# Require opt-in because installing the extension changes user applications.
AC_ARG_ENABLE([quicklook-extension],
              [AS_HELP_STRING([--enable-quicklook-extension],
                              [build the macOS Quick Look extension
                               (default: no)])],
              [],
              [enable_quicklook_extension=no])

AC_ARG_WITH([quicklook-package-version],
            [AS_HELP_STRING([--with-quicklook-package-version=M.m.p],
                            [Quick Look distribution build (default: 1.0.0)])],
            [QUICKLOOK_PACKAGE_VERSION=$withval],
            [QUICKLOOK_PACKAGE_VERSION=1.0.0])
AC_SUBST(QUICKLOOK_PACKAGE_VERSION)

AC_ARG_ENABLE([quicklook-preview],
              [AS_HELP_STRING([--enable-quicklook-preview],
                              [use macOS Quick Look for preview extraction
                               (default: auto)])],
              [enable_quicklook_preview=$enableval],
              [enable_quicklook_preview=auto])

AC_ARG_WITH([libcurl],
            [AS_HELP_STRING([--with-libcurl],
                            [whether to build with libcurl (default: auto)])],
            [],
            [with_libcurl=auto])

AC_ARG_WITH([libfetch],
            [AS_HELP_STRING([--with-libfetch],
                            [whether to build with libfetch (default: auto)])],
            [],
            [with_libfetch=auto])

AC_ARG_WITH([jpeg],
            [AS_HELP_STRING([--with-jpeg],
                            [whether to build with libjpeg (default: auto)])],
            [],
            [with_jpeg=auto])

AC_ARG_WITH([png],
            [AS_HELP_STRING([--with-png],
                            [whether to build with libpng (default: auto)])],
            [],
            [with_png=auto])

AC_ARG_WITH([tiff],
            [AS_HELP_STRING([--with-tiff],
                            [whether to build with libtiff (default: auto)])],
            [],
            [with_tiff=auto])

AC_ARG_WITH([webp],
            [AS_HELP_STRING([--with-webp],
                            [whether to build with libwebp (default: auto)])],
            [],
            [with_webp=auto])

AC_ARG_WITH([lcms2],
            [AS_HELP_STRING([--with-lcms2],
                            [whether to build with lcms2 (default: auto)])],
            [],
            [with_lcms2=auto])

AC_ARG_WITH([librsvg],
            [AS_HELP_STRING([--with-librsvg],
                            [whether to build with librsvg and cairo (default: auto)])],
            [],
            [with_librsvg=auto])

AS_IF([test "x$ac_cv_sixel_cc_is_pcc" = "xyes" &&
       test "x$with_librsvg" = "xauto"], [
  # GCC/clang-oriented glib/cairo headers emit pcc diagnostics and
  # occasionally hard errors. Keep pcc auto builds warning-free by default.
  AC_MSG_NOTICE([pcc detected; disabling auto-detected librsvg loader])
  with_librsvg=no
])

AC_ARG_WITH([winpthread],
            [AS_HELP_STRING([--with-winpthread],
                            [whether to build with libwinpthread, windows only (default: no)])],
            [],
            [with_winpthread=no])

AC_ARG_WITH([wic],
            [AS_HELP_STRING([--with-wic],
                            [whether to build with Windows Imaging Component (WIC), windows only (default: auto)])],
            [],
            [with_wic=auto])

AC_ARG_WITH([winhttp],
            [AS_HELP_STRING([--with-winhttp],
                            [whether to build with WinHTTP, windows only (default: auto)])],
            [],
            [with_winhttp=auto])

AC_ARG_WITH(pkgconfigdir,
            AS_HELP_STRING([--with-pkgconfigdir],
                           [Use the specified pkgconfig dir (default is libdir/pkgconfig)]),
                           [pkgconfigdir=${withval}],
                           [pkgconfigdir=${libdir}/pkgconfig])
AC_MSG_NOTICE([pkgconfig directory is ${pkgconfigdir}])
AC_SUBST(pkgconfigdir)

# Auto-detect bash-completion directory with a v2 -> v1 fallback chain.
AC_ARG_WITH(bashcompletiondir,
            AS_HELP_STRING([--with-bashcompletiondir[=DIR]],
                           [Install bash completion to DIR (default: no)]),
                           [bashcompletiondir_request=$withval],
                           [bashcompletiondir_request=no])
AS_CASE([$bashcompletiondir_request],
        [yes|auto|''], [
            bashcompletiondir=
            for candidate in \
                "${datadir}/bash-completion/completions" \
                "/usr/share/bash-completion/completions" \
                "/usr/local/share/bash-completion/completions"
            do
                if test -d "$candidate"; then
                    bashcompletiondir=$candidate
                    break
                fi
            done
            if test -z "$bashcompletiondir"; then
                for candidate in \
                    "${sysconfdir}/bash_completion.d" \
                    "/etc/bash_completion.d" \
                    "/usr/local/etc/bash_completion.d"
                do
                    if test -d "$candidate"; then
                        bashcompletiondir=$candidate
                        break
                    fi
                done
            fi
            if test -z "$bashcompletiondir"; then
                bashcompletiondir=${datadir}/bash-completion/completions
            fi
        ],
        [no], [bashcompletiondir=],
        [bashcompletiondir=${bashcompletiondir_request}])
AS_IF([test -n "$bashcompletiondir"],
      [AC_MSG_NOTICE([bash-completion directory is ${bashcompletiondir}])],
      [AC_MSG_NOTICE([bash-completion installation disabled])])
AC_SUBST(bashcompletiondir)

# Auto-detect zsh completion directory by preferring vendor locations.
AC_ARG_WITH(zshcompletiondir,
            AS_HELP_STRING([--with-zshcompletiondir[=DIR]],
                           [Install zsh completion to DIR (default: no)]),
                           [zshcompletiondir_request=$withval],
                           [zshcompletiondir_request=no])
AS_CASE([$zshcompletiondir_request],
        [yes|auto|''], [
            zshcompletiondir=
            for candidate in \
                "${datadir}/zsh/vendor-completions" \
                "${datadir}/zsh/site-functions" \
                "/usr/share/zsh/vendor-completions" \
                "/usr/local/share/zsh/vendor-completions" \
                "/usr/share/zsh/site-functions" \
                "/usr/local/share/zsh/site-functions"
            do
                if test -d "$candidate"; then
                    zshcompletiondir=$candidate
                    break
                fi
            done
            if test -z "$zshcompletiondir"; then
                zshcompletiondir=${datadir}/zsh/vendor-completions
            fi
        ],
        [no], [zshcompletiondir=],
        [zshcompletiondir=${zshcompletiondir_request}])
AS_IF([test -n "$zshcompletiondir"],
      [AC_MSG_NOTICE([zsh-completion directory is ${zshcompletiondir}])],
      [AC_MSG_NOTICE([zsh-completion installation disabled])])
AC_SUBST(zshcompletiondir)

AC_ARG_ENABLE([simd],
              [AS_HELP_STRING([--enable-simd],
                              [enable SS2 and NEON (default: auto)])],
              [],
              [])

AC_ARG_ENABLE([xsave-probe],
              [AS_HELP_STRING([--enable-xsave-probe],
                              [control _xgetbv probing for AVX detection
                               (default: auto)])],
              [],
              [enable_xsave_probe=auto])

AC_ARG_ENABLE([wiccodec],
              [AS_HELP_STRING([--enable-wiccodec],
                              [build WIC codec DLL and installer (default: no)])],
              [],
              [enable_wiccodec=no])

AC_ARG_ENABLE([register-dll],
              [AS_HELP_STRING([--enable-register-dll],
                              [deprecated; WIC installation uses an installer (default: no)])],
              [enable_register_dll=$enableval],
              [enable_register_dll=no])

AC_ARG_ENABLE([python],
              [AS_HELP_STRING([--enable-python],
                              [Python wheel package (default: no)])],
              [],
              [enable_python=no])

# Ruby bindings option
AC_ARG_ENABLE([ruby],
              [AS_HELP_STRING([--enable-ruby],
                              [Ruby interface (default: no)])],
              [],
              [enable_ruby=no])

# Perl bindings option (reserved for compatibility checks in build scripts)
AC_ARG_ENABLE([perl],
              [AS_HELP_STRING([--enable-perl],
                              [Perl interface (default: no)])],
              [],
              [enable_perl=no])

# PHP bindings option
AC_ARG_ENABLE([php],
              [AS_HELP_STRING([--enable-php],
                              [PHP interface (default: no)])],
              [],
              [enable_php=no])

AS_IF([test "x$enable_shared" = xno], [
  # Shared-library based bindings cannot run on a static-only build.
  # Keep this as a hard failure so unsupported combinations are rejected
  # before nested build steps start.
  AS_IF([test "x$enable_python" != xno], [
    AC_MSG_ERROR([--enable-python requires shared library builds; remove --disable-shared])
  ])
  AS_IF([test "x$enable_ruby" != xno], [
    AC_MSG_ERROR([--enable-ruby requires shared library builds; remove --disable-shared])
  ])
  AS_IF([test "x$enable_perl" != xno], [
    AC_MSG_ERROR([--enable-perl requires shared library builds; remove --disable-shared])
  ])
  AS_IF([test "x$enable_php" != xno], [
    AC_MSG_ERROR([--enable-php requires shared library builds; remove --disable-shared])
  ])
])

AC_ARG_ENABLE([debug],
              [AS_HELP_STRING([--enable-debug],
                              [Use debug macro and specific CFLAGS])],
              [AC_DEFINE(HAVE_DEBUG, [1], [enable debugging support])],
              [enable_debug=no])
AM_CONDITIONAL([COND_DEBUG], [test x$enable_debug != xno])

AC_ARG_ENABLE([coverage],
              [AS_HELP_STRING([--enable-coverage],
                              [Enable compiler coverage instrumentation])],
              [],
              [enable_coverage=no])
AC_ARG_ENABLE([gcov],
              [AS_HELP_STRING([--enable-gcov],
                              [Deprecated alias for --enable-coverage])],
              [enable_gcov_alias=$enableval],
              [enable_gcov_alias=])
AS_IF([test x$enable_gcov_alias != x],
      [AS_IF([test x$enable_coverage = xno],
             [enable_coverage=$enable_gcov_alias])
       AC_MSG_WARN([
         --enable-gcov is deprecated; use --enable-coverage instead
       ])])
coverage_from_cflags=no
case " $CFLAGS " in
  *" --coverage "*|*" -fprofile-arcs "*|*" -ftest-coverage "*)
    coverage_from_cflags=yes
    ;;
esac
AS_IF([test x$enable_coverage = xno \
            -a x$coverage_from_cflags = xyes],
      [enable_coverage=yes
       AC_MSG_NOTICE([
         enabling coverage because coverage flags are present in CFLAGS
       ])])
enable_gcov=$enable_coverage
AM_CONDITIONAL([COND_GCOV], [test x$enable_coverage != xno])
AM_CONDITIONAL([CFLAGS_HAVE_COVERAGE],
               [test x$coverage_from_cflags = xyes])

AC_ARG_ENABLE([tests],
              [AS_HELP_STRING([--disable-tests],
                              [Do not build tests for make check])],
              [enable_tests="$enableval"],
              [enable_tests=yes])
AS_IF([test "x$enable_tests" != xno],
      [AC_DEFINE(HAVE_TESTS, [1], [enable tests])])
AM_CONDITIONAL([COND_TESTS], [test x$enable_tests != xno])

AC_ARG_ENABLE([fuzz],
              [AS_HELP_STRING([--enable-fuzz],
                              [Build libFuzzer targets under fuzz/ (default: no)])],
              [enable_fuzz="$enableval"],
              [enable_fuzz=no])
AS_CASE([$enable_fuzz],
        [yes|no],
        [],
        [AC_MSG_ERROR([invalid value for --enable-fuzz: $enable_fuzz])])

AC_ARG_VAR([FUZZ_CFLAGS],
           [C compiler flags used for fuzz targets when --enable-fuzz=yes])
AC_ARG_VAR([FUZZ_LDFLAGS],
           [linker flags used for fuzz targets when --enable-fuzz=yes])
sixel_default_fuzz_cflags="-O1 -g -fno-omit-frame-pointer -fsanitize=fuzzer-no-link,address,undefined"
sixel_default_fuzz_ldflags="-fsanitize=fuzzer,address,undefined"
sixel_fuzz_summary="$enable_fuzz"

AS_IF([test "x$enable_fuzz" = "xyes"], [
  AC_DEFINE([SIXEL_FUZZ_MAX_FRAME_PIXELS], [16777216],
            [Maximum number of pixels in a fuzzed frame])
  if test "x$FUZZ_CFLAGS" = "x"; then
    FUZZ_CFLAGS="$sixel_default_fuzz_cflags"
    AC_MSG_NOTICE([FUZZ_CFLAGS was not set; using default: $FUZZ_CFLAGS])
  fi
  if test "x$FUZZ_LDFLAGS" = "x"; then
    FUZZ_LDFLAGS="$sixel_default_fuzz_ldflags"
    AC_MSG_NOTICE([FUZZ_LDFLAGS was not set; using default: $FUZZ_LDFLAGS])
  fi

  AC_MSG_CHECKING([whether $CC can link a minimal libFuzzer harness])
  ac_save_CFLAGS="$CFLAGS"
  ac_save_LDFLAGS="$LDFLAGS"
  CFLAGS="$CFLAGS $FUZZ_CFLAGS"
  LDFLAGS="$LDFLAGS $FUZZ_LDFLAGS"
  AC_LINK_IFELSE(
    [AC_LANG_SOURCE([[
      #include <stddef.h>
      int LLVMFuzzerTestOneInput(unsigned char const *data, size_t size) {
          (void)data;
          (void)size;
          return 0;
      }
    ]])],
    [ac_cv_sixel_fuzz_flags=yes],
    [ac_cv_sixel_fuzz_flags=no])
  CFLAGS="$ac_save_CFLAGS"
  LDFLAGS="$ac_save_LDFLAGS"
  AC_MSG_RESULT([$ac_cv_sixel_fuzz_flags])

  AS_IF([test "x$ac_cv_sixel_fuzz_flags" != "xyes"], [
    AC_MSG_ERROR([--enable-fuzz was requested, but configure could not link a minimal libFuzzer target.
CC='$CC'
FUZZ_CFLAGS='$FUZZ_CFLAGS'
FUZZ_LDFLAGS='$FUZZ_LDFLAGS'

Hints:
  1) install/use a clang toolchain with compiler-rt libFuzzer runtime
  2) override FUZZ_CFLAGS/FUZZ_LDFLAGS for your environment
  3) disable fuzz targets via --disable-fuzz

See config.log for the exact compiler/linker error from this probe.])
  ], [
    sixel_fuzz_summary="yes"
  ])
], [
  FUZZ_CFLAGS=""
  FUZZ_LDFLAGS=""
  sixel_fuzz_summary="no"
])
AC_SUBST([FUZZ_CFLAGS])
AC_SUBST([FUZZ_LDFLAGS])
AM_CONDITIONAL([COND_FUZZ], [test x$enable_fuzz != xno])

AS_IF([test x$cross_compile != xyes],
      [PKG_PROG_PKG_CONFIG()
       AS_IF([test -z "$PKG_CONFIG"],
             [AC_MSG_WARN([pkg-config not found, continuing without it])
              PKG_CONFIG=false])],
      [])

AC_DEFUN([LS_CHECK_CFLAG],
         [AC_CACHE_CHECK([if $CC supports $1],
                         [ac_cv_cc_flag_[]AS_TR_SH([$4])],
                         [saved_cflags="$CFLAGS"
                          CFLAGS="$1 -Werror"
                          AC_COMPILE_IFELSE([AC_LANG_PROGRAM([],[])],
                                            [ac_cv_cc_flag_$4=yes],
                                            [ac_cv_cc_flag_$4=no])
                          CFLAGS="$saved_cflags"])
          AS_IF([eval test \"x\$ac_cv_cc_flag_[]AS_TR_SH([$4])\" = xyes],
                [m4_default([$2], :)],
                [m4_default([$3], :)])
         ])

AC_DEFUN([LS_CHECK_LDFLAG],
         [AC_CACHE_CHECK([if $CC linker supports $1],
                         [ac_cv_ld_flag_[]AS_TR_SH([$4])],
                         [saved_ldflags="$LDFLAGS"
                          LDFLAGS="$LDFLAGS $1"
                          AC_LINK_IFELSE([AC_LANG_PROGRAM([],[])],
                                         [ac_cv_ld_flag_$4=yes],
                                         [ac_cv_ld_flag_$4=no])
                          LDFLAGS="$saved_ldflags"])
          AS_IF([eval test \"x\$ac_cv_ld_flag_[]AS_TR_SH([$4])\" = xyes],
                [m4_default([$2], :)],
                [m4_default([$3], :)])
         ])

LIBSIXEL_LDFLAGS=""

  if test "x$using_cl" = "xyes"; then
    # Keep the MSVC banner quiet during compilation and preprocessing.
    CPPFLAGS="-nologo $CPPFLAGS"
    LDFLAGS="-nologo $LDFLAGS"
    AC_DEFINE([HAVE_MSVC], [1], [Define if building with MSVC])
else
  attr_var_deprecated=
  attr_func_deprecated=
  AS_IF([test "x$sixel_openvms_mode" != "xyes"], [
    AX_GCC_VAR_ATTRIBUTE([deprecated])
    if test x$ax_cv_have_var_attribute_deprecated != x; then
        attr_var_deprecated='__attribute__((deprecated))'
    fi
    # PCC accepts the attribute but warns when its inliner declines a call.
    AS_IF([test "x$ac_cv_sixel_cc_is_pcc" != "xyes"], [
      AX_GCC_FUNC_ATTRIBUTE([always_inline])
    ])
    AX_GCC_FUNC_ATTRIBUTE([deprecated])
    if test x$ax_cv_have_func_attribute_deprecated != x; then
        attr_func_deprecated='__attribute__((deprecated))'
    fi
  ])
  AC_SUBST([attr_var_deprecated])
  AC_SUBST([attr_func_deprecated])
  AX_GCC_BUILTIN([__builtin_unreachable])
  AS_IF([test "x$sixel_openvms_mode" != "xyes"], [
    LS_CHECK_CFLAG([-std=c99],
                   [CFLAGS="$CFLAGS -std=c99"],
                   [],
                   [std_c99])
  ])
  LS_CHECK_CFLAG([-Wall],
                 [AM_CFLAGS="$AM_CFLAGS -Wall"],
                 [],
                 [wall])
  LS_CHECK_CFLAG([-Wextra],
                 [AM_CFLAGS="$AM_CFLAGS -Wextra"],
                 [],
                 [wextra])
  AS_IF([test "x$sixel_openvms_mode" != "xyes"], [
    LS_CHECK_CFLAG([-Wformat=2],
                   [AM_CFLAGS="$AM_CFLAGS -Wformat=2"],
                   [],
                   [wformat_2])
  ])
  LS_CHECK_CFLAG([-Wsign-conversion],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_SIGN_CONVERSION,
                            [1],
                            [define 1 if GCC supports -Wsign-conversion])],
                 [],
                 [wsign_conversion])
  LS_CHECK_CFLAG([-Wuninitialized],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_UNINITIALIZED,
                            [1],
                            [define 1 if GCC supports -Wuninitialized])],
                 [],
                 [wuninitialized])
  LS_CHECK_CFLAG([-Wstrict-overflow],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_STRICT_OVERFLOW,
                            [1],
                            [define 1 if GCC supports -Wstrict-overeflow=1])],
                 [],
                 [wstrict_overflow])
  LS_CHECK_CFLAG([-Wshadow],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_SHADOW,
                            [1],
                            [define 1 if GCC supports -Wshadow])],
                 [],
                 [wshadow])
  LS_CHECK_CFLAG([-Wdouble-promotion],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_DOUBLE_PROMOTION,
                            [1],
                            [define 1 if GCC supports -Wdouble-promotion])],
                 [],
                 [wdouble_promotions])
  LS_CHECK_CFLAG([-Wswitch-default],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_SWITCH_DEFAULT,
                            [1],
                            [define 1 if GCC supports -Wswitch-default])],
                 [],
                 [wswitch_default])
  LS_CHECK_CFLAG([-Wunused-function],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_UNUSED_FUNCTION,
                            [1],
                            [define 1 if GCC supports -Wunused-function])],
                 [],
                 [wunused_function])
  LS_CHECK_CFLAG([-Wclobbered],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_CLOBBERED,
                            [1],
                            [define 1 if GCC supports -Wclobbered])],
                 [],
                 [wclobbered])
  LS_CHECK_CFLAG([-Wunused-but-set-variable],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_UNUSED_BUT_SET_VARIABLE,
                            [1],
                            [define 1 if GCC supports -Wunused-but-set-variable])],
                 [],
                 [wunused_but_set_variable])
  LS_CHECK_CFLAG([-Wformat-nonliteral],
                 [AC_DEFINE(HAVE_DIAGNOSTIC_FORMAT_NONLITERAL,
                            [1],
                            [define 1 if GCC supports -Wformat-nonliteral])],
                 [],
                 [wformat_nonliteral])
  case "$host_os" in
    openbsd*|vms*)
      # Align Autotools with Meson: OpenBSD links shared objects with
      # --no-allow-shlib-undefined, and enabling -fno-emulated-tls can leave
      # __tls_get_addr unresolved when final tools link against libsixel.
      # OpenVMS rejects the option at compile time despite the configure probe.
      ;;
    *)
      LS_CHECK_LDFLAG([-Wl,-Bsymbolic],
                     [LIBSIXEL_LDFLAGS="$LIBSIXEL_LDFLAGS -Wl,-Bsymbolic"
                      AC_DEFINE(HAVE_BSYMBOLIC,
                                [1],
                                [define 1 if linker supports -Wl,-Bsymbolic])],
                     [],
                     [wl_bsymbolic])
      LS_CHECK_CFLAG([-fno-emulated-tls],
                     [AM_CFLAGS="$AM_CFLAGS -fno-emulated-tls"
                      AC_DEFINE(HAVE_FNO_EMULATED_TLS,
                                [1],
                                [define 1 if GCC supports -fno-emulated-tls])],
                     [],
                     [fno_emulated_tls])
      ;;
  esac
  AS_IF([test x$enable_debug = xyes],
        [LS_CHECK_CFLAG([-Werror], [AM_CFLAGS="$AM_CFLAGS -Werror"], [])])
fi

# A compiler may accept TLS syntax even when the executable cannot access
# its TLS segment. Use the same compiler flags as the production objects.
AC_CACHE_CHECK([whether executable thread-local storage works],
               [sixel_cv_working_tls], [
  sixel_tls_saved_cflags="$CFLAGS"
  CFLAGS="$AM_CFLAGS $CFLAGS"
  AC_RUN_IFELSE([AC_LANG_SOURCE([[
#include "$srcdir/build-aux/native-tls-probe.c"
]])],
    [sixel_cv_working_tls=yes],
    [sixel_cv_working_tls=no],
    [AS_CASE([$host_os], [minix*], [sixel_cv_working_tls=no],
             [sixel_cv_working_tls=unknown])])
  CFLAGS="$sixel_tls_saved_cflags"
])
AS_IF([test "x$sixel_cv_working_tls" = xno], [
  AC_DEFINE([SIXEL_DISABLE_TLS], [1],
            [Use fallbacks when executable thread-local storage is unusable])
])

# Preserve one contiguous distance grid where the native heap supports it.
AC_CACHE_CHECK([whether malloc can reserve the R=256 FHEDT distance grid],
               [sixel_cv_fhedt_heap], [
  AC_RUN_IFELSE([AC_LANG_SOURCE([[
#include "$srcdir/build-aux/fhedt-heap-probe.c"
]])], [sixel_cv_fhedt_heap=yes], [sixel_cv_fhedt_heap=no], [
    AS_CASE([$host_os], [minix*], [sixel_cv_fhedt_heap=no],
            [sixel_cv_fhedt_heap=unknown])
  ])
])
AS_IF([test "x$sixel_cv_fhedt_heap" = xno], [
  AC_DEFINE([SIXEL_SPLIT_FHEDT_DISTANCE_GRID], [1],
            [Split the FHEDT distance grid for limited native heaps])
])

# Check the active printf format dialect without running target code.
AC_CACHE_CHECK([whether snprintf and fprintf accept %zu],
  [sixel_cv_printf_size_t_format], [
    sixel_saved_cflags="$CFLAGS"
    sixel_saved_c_werror_flag="$ac_c_werror_flag"
    CFLAGS="$AM_CFLAGS $CFLAGS"
    AC_LANG_WERROR
    AC_COMPILE_IFELSE(
      [AC_LANG_PROGRAM([[#include <stdio.h>]],
        [[char buffer[64];
          return snprintf(buffer, sizeof(buffer), "%zu", sizeof(buffer)) +
                 fprintf(stderr, "%zu", sizeof(buffer));]])],
      [sixel_cv_printf_size_t_format=yes],
      [sixel_cv_printf_size_t_format=no])
    CFLAGS="$sixel_saved_cflags"
    ac_c_werror_flag="$sixel_saved_c_werror_flag"
  ])
SIXEL_TEST_PRINTF_CFLAGS=
AS_IF([test "$sixel_cv_printf_size_t_format" = no], [
  AC_DEFINE([SIXEL_SNPRINTF_NEEDS_PRIUMAX], [1],
    [Define if printf-family functions need PRIuMAX for size_t formatting.])
  AS_CASE([$host_os], [mingw*], [
    # Use MinGW's ANSI stdio declarations for the test runner. The compiler's
    # MSVCRT builtins would otherwise override their GNU format attributes.
    sixel_mingw_test_stdio="-D__USE_MINGW_ANSI_STDIO=1 -fno-builtin-printf -fno-builtin-fprintf -fno-builtin-sprintf -fno-builtin-snprintf"
    AC_CACHE_CHECK([whether MinGW ANSI stdio accepts %zu],
      [sixel_cv_mingw_test_stdio], [
        sixel_saved_cflags="$CFLAGS"
        sixel_saved_c_werror_flag="$ac_c_werror_flag"
        CFLAGS="$AM_CFLAGS $CFLAGS $sixel_mingw_test_stdio"
        AC_LANG_WERROR
        AC_COMPILE_IFELSE(
          [AC_LANG_PROGRAM([[#include <stdio.h>]],
            [[char buffer[64];
              return snprintf(buffer, sizeof(buffer), "%zu", sizeof(buffer)) +
                     fprintf(stderr, "%zu", sizeof(buffer));]])],
          [sixel_cv_mingw_test_stdio=yes],
          [sixel_cv_mingw_test_stdio=no])
        CFLAGS="$sixel_saved_cflags"
        ac_c_werror_flag="$sixel_saved_c_werror_flag"
      ])
    AS_IF([test "$sixel_cv_mingw_test_stdio" = yes], [
      SIXEL_TEST_PRINTF_CFLAGS="$sixel_mingw_test_stdio"
    ])
  ])
])
AC_SUBST([SIXEL_TEST_PRINTF_CFLAGS])

# In CI, CFLAGS includes -Werror. Keep emcc post-link optimization warnings
# non-fatal in normal build compilation as well as feature checks.
AS_IF([test -n "$EMCC_WNO_ERROR_LIMITED_POSTLINK_OPT" -a -n "$CI"],
      [AM_CFLAGS="$AM_CFLAGS $EMCC_WNO_ERROR_LIMITED_POSTLINK_OPT"
       LDFLAGS="$LDFLAGS $EMCC_WNO_ERROR_LIMITED_POSTLINK_OPT"])

AS_IF([test "x$enable_sanitizer" != "xno"], [
  # Target-specific Automake CFLAGS in this tree are based on AM_CFLAGS, so
  # apply sanitizer compile flags there without contaminating configure probes.
  AM_CFLAGS="$AM_CFLAGS $sixel_sanitizer_cflags"
])

AS_IF([test "x$sixel_openvms_mode" = "xyes"], [
  # VSI C may emit assert() as an external reference that is not resolved by
  # the GNV link path.  Disable runtime assertions for the OpenVMS port until
  # the native linker integration is complete.
  AM_CFLAGS="$AM_CFLAGS -DNDEBUG"
])

# Preserve native scalar rounding. A supported switch alone does not prove
# that adding it leaves the user's compiler settings unchanged. Admit explicit
# contract-off builds or x86-64 targets without any FMA instruction set; all
# other builds retain memoization and the native scalar expression.
# VP-tree and Delaunay float kernels share this isolated arithmetic gate.
FLOAT_LOOKUP_CFLAGS=""
sixel_float_contract=unknown
for sixel_float_arg in $CPPFLAGS $CFLAGS; do
  case "$sixel_float_arg" in
    -ffp-contract=*) sixel_float_contract="$sixel_float_arg" ;;
  esac
done
LS_CHECK_CFLAG([-ffp-contract=off], [
  # Match Automake's CPPFLAGS-before-CFLAGS order for target/FP switches.
  sixel_float_saved_cflags="$CFLAGS"
  sixel_float_saved_cppflags="$CPPFLAGS"
  CFLAGS="$CPPFLAGS $CFLAGS"
  CPPFLAGS=""
  AS_IF([test "x$sixel_float_contract" = "x-ffp-contract=off"], [
    AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
#include <float.h>
#if defined(__FAST_MATH__) || FLT_EVAL_METHOD != 0
#error Exact double arithmetic is not established
#endif
int main(void) { return 0; }
]])], [sixel_float_exact=yes], [sixel_float_exact=no])
  ], [
    AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
#include <float.h>
#if !defined(__x86_64__) || defined(__FMA__) || defined(__FMA4__) \
    || defined(__AVX512F__) || defined(__FAST_MATH__) || FLT_EVAL_METHOD != 0
#error Native noncontracting arithmetic is not established
#endif
int main(void) { return 0; }
]])], [sixel_float_exact=yes], [sixel_float_exact=no])
  ])
  CFLAGS="$sixel_float_saved_cflags"
  CPPFLAGS="$sixel_float_saved_cppflags"
  AS_IF([test "x$sixel_float_exact" = xyes \
      && test "x$want_amalgamated_sources" != xyes], [
    FLOAT_LOOKUP_CFLAGS="-ffp-contract=off -DSIXEL_FLOAT_LOOKUP_EXACT_SIMD=1"
  ])
], [], [fp_contract_off])
AC_MSG_CHECKING([whether float lookup can preserve native scalar arithmetic with SIMD])
AS_IF([test -n "$FLOAT_LOOKUP_CFLAGS"],
      [AC_MSG_RESULT([yes])], [AC_MSG_RESULT([no; using native scalar lookup])])
AC_SUBST([FLOAT_LOOKUP_CFLAGS])

AC_SUBST([AM_CFLAGS])
AC_SUBST([LIBSIXEL_LDFLAGS])

# Use the real prototype: Clang rejects AC_CHECK_LIB's char floor(void)
# declaration under -Werror, falsely reporting that libm is unavailable.
AC_CACHE_CHECK([for floor in -lm], [ac_cv_lib_m_floor], [
  sixel_math_save_LIBS="$LIBS"
  LIBS="-lm $LIBS"
  AC_LINK_IFELSE([AC_LANG_PROGRAM([[#include <math.h>]], [[
    double (*volatile math_floor)(double) = floor;
    return math_floor(0.5) != 0.0;
  ]])], [ac_cv_lib_m_floor=yes], [ac_cv_lib_m_floor=no])
  LIBS="$sixel_math_save_LIBS"
])
AS_IF([test "x$ac_cv_lib_m_floor" = xyes], [
  AC_DEFINE([HAVE_LIBM], [1], [Define to 1 if you have the 'm' library (-lm).])
  LIBS="-lm $LIBS"
])

# Test the cancellation behavior needed to recover a product's roundoff.
# FP_FAST_FMA describes speed, not whether a particular libm is correct.
AC_CACHE_CHECK([whether fma preserves product residuals],
               [sixel_cv_exact_libm_fma], [
  # GNV can report success for a failed C runtime probe. Require an explicit
  # marker written only after the numeric checks pass.
  test ! -f conftest.fma || rm -f conftest.fma
  sixel_fma_save_CFLAGS="$CFLAGS"
  sixel_fma_save_CPPFLAGS="$CPPFLAGS"
  CFLAGS="$CPPFLAGS $CFLAGS"
  CPPFLAGS=""
  AC_RUN_IFELSE([AC_LANG_PROGRAM([[#include <math.h>
#include <stdio.h>]], [[
    double (*volatile libm_fma)(double, double, double) = fma;
    volatile double a = 1.0 + 0x1p-23;
    volatile double b = 0.5 + 0x1p-31;
    volatile double product = a * b;
    FILE *marker;
    int inexact = libm_fma(a, b, -product) != 0x1p-54 ||
        libm_fma(-a, b, product) != -0x1p-54;
    /* MinGW's MSVCRT fma can lose low bits of a non-power-of-two tail. */
    a = -0x1.c083126e978d5p-2;
    b = 0x1.47ae147ae147bp-1;
    product = a * b;
    if (inexact || libm_fma(a, b, -product) != 0x1.143bf727136a4p-57) {
      return 1;
    }
    marker = fopen("conftest.fma", "w");
    return marker == NULL || fclose(marker) != 0;
  ]])], [AS_IF([test -f conftest.fma], [sixel_cv_exact_libm_fma=yes],
               [sixel_cv_exact_libm_fma=no])], [sixel_cv_exact_libm_fma=no],
        [sixel_cv_exact_libm_fma=no])
  CFLAGS="$sixel_fma_save_CFLAGS"
  CPPFLAGS="$sixel_fma_save_CPPFLAGS"
])
AS_IF([test "x$sixel_cv_exact_libm_fma" = xyes], [
  AC_DEFINE([HAVE_WORKING_FMA], [1],
            [Define to 1 if fma preserves product residuals.])
], [
  AC_CACHE_CHECK([for FMA3 residuals with runtime dispatch],
                 [sixel_cv_icc_fma3], [
    AC_LINK_IFELSE([AC_LANG_PROGRAM([[
      #include <immintrin.h>
      __attribute__((target("avx,fma")))
      static double residual(double a, double b, double product)
      {
        return _mm_cvtsd_f64(_mm_fmsub_sd(_mm_set_sd(a), _mm_set_sd(b),
                                        _mm_set_sd(product)));
      }
    ]], [[
      volatile double a = 1.0;
      if (__builtin_cpu_supports("avx") && __builtin_cpu_supports("fma"))
        return residual(a, a, a) != 0.0;
      return 0;
    ]])], [sixel_cv_icc_fma3=yes], [sixel_cv_icc_fma3=no])
  ])
  AS_IF([test "x$sixel_cv_icc_fma3" = xyes], [
    AC_DEFINE([HAVE_ICC_FMA3], [1],
              [Define if ICC FMA3 residuals compile for runtime dispatch.])
  ])
])

# Checks for header files.
AC_CHECK_HEADERS_PARALLEL([assert.h \
                           math.h \
                           ctype.h \
                           memory.h \
                           unistd.h \
                           stdint.h \
                           stddef.h \
                           stdarg.h \
                           sys/unistd.h \
                           getopt.h \
                           sys/types.h \
                           sys/stat.h \
                           fcntl.h \
                           io.h \
                           errno.h \
                           limits.h \
                           sys/time.h \
                           time.h \
                           signal.h \
                           setjmp.h \
                           sys/select.h \
                           sys/signal.h \
                           sys/param.h \
                           termios.h \
                           sys/ioctl.h \
                           sys/ttycom.h \
                           sys/wait.h \
                           spawn.h \
                           strings.h \
                           inttypes.h \
                           intrin.h \
                           emmintrin.h \
                           immintrin.h \
                           cpuid.h \
                           arm_neon.h \
                           dirent.h \
                           sys/sysctl.h \
                           float.h \
                           process.h \
                           execinfo.h \
                           windows.h \
                          ])

# AVX2 kernels are compiled per function and chosen at run time. GCC and
# clang need a target attribute; MSVC accepts the intrinsics in any function.
AS_CASE([$host_cpu], [x86_64 | amd64 | i*86], [
  AC_CACHE_CHECK([how a function can use AVX2], [sixel_cv_avx2_kernels], [
    sixel_cv_avx2_kernels=no
    AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
#define SIXEL_PROBE_TARGET_AVX2 __attribute__((target("avx2")))
#include "$srcdir/build-aux/avx2-target-probe.c"
]])], [sixel_cv_avx2_kernels=attribute], [
      AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
#define SIXEL_PROBE_TARGET_AVX2
#include "$srcdir/build-aux/avx2-target-probe.c"
]])], [sixel_cv_avx2_kernels=plain])])
  ])
  AS_CASE([$sixel_cv_avx2_kernels],
    [attribute], [
      AC_DEFINE([HAVE_AVX2_KERNELS], [1],
                [Define if AVX2 kernels compile for run-time dispatch])
      AC_DEFINE([SIXEL_TARGET_AVX2], [__attribute__((target("avx2")))],
                [Function attribute that enables AVX2 intrinsics])],
    [plain], [
      AC_DEFINE([HAVE_AVX2_KERNELS], [1],
                [Define if AVX2 kernels compile for run-time dispatch])
      AC_DEFINE([SIXEL_TARGET_AVX2], [],
                [Function attribute that enables AVX2 intrinsics])])
])
# cosmocc builds both architectures with one configured header. Pass the
# active architecture to each compiler so it can use its configured kernels.
AC_MSG_CHECKING([whether the compiler builds Cosmopolitan fat objects])
AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
#ifndef __FATCOSMOCC__
#error A separate configuration is used for each target
#endif
int main(void) { return 0; }
]])], [
  AC_MSG_RESULT([yes])
  AC_DEFINE([SIXEL_SIMD_SHARED_CONFIG], [1],
            [Define if x86-64 and AArch64 share the SIMD configuration])
  AM_CFLAGS="$AM_CFLAGS -Xx86_64-DSIXEL_SIMD_TARGET_X86=1 -Xaarch64-DSIXEL_SIMD_TARGET_A64=1"
], [AC_MSG_RESULT([no])])

# Kernels that view vector lanes as packed bytes need the byte order.
AC_C_BIGENDIAN(
  [AC_DEFINE([WORDS_BIGENDIAN], [1],
             [Define if the host stores multibyte words big-endian])],
  [],
  [AC_MSG_WARN([unknown byte order; assuming little-endian])],
  [])

AC_MSG_CHECKING([for __builtin_cpu_supports])
AC_LINK_IFELSE([
    AC_LANG_PROGRAM([], [[
        #if !defined(__GNUC__) && !defined(__clang__)
        # error
        #endif
        __builtin_cpu_supports("sse2");
    ]])],
    [AC_DEFINE([HAVE_BUILTIN_CPU_SUPPORTS], [1],
               [Define if __builtin_cpu_supports is available])
     AC_MSG_RESULT([yes])],
    [AC_MSG_RESULT([no])])

AC_MSG_CHECKING([for __builtin_cpu_init])
AC_LINK_IFELSE([
    AC_LANG_PROGRAM([], [[
        #if !defined(__GNUC__) && !defined(__clang__)
        # error
        #endif
        __builtin_cpu_init();
    ]])],
    [AC_DEFINE([HAVE_BUILTIN_CPU_INIT], [1],
               [Define if __builtin_cpu_init is available])
     AC_MSG_RESULT([yes])],
    [AC_MSG_RESULT([no])])

AC_MSG_CHECKING([for __builtin_prefetch])
AC_COMPILE_IFELSE([
    AC_LANG_PROGRAM([], [[
        #if !defined(__GNUC__) && !defined(__clang__)
        # error
        #endif
        double distances[32];
        __builtin_prefetch(distances, 0, 3);
    ]])],
    [AC_DEFINE([HAVE_BUILTIN_PREFETCH], [1],
               [Define if __builtin_prefetch is available])
     AC_MSG_RESULT([yes])],
    [AC_MSG_RESULT([no])])

# Link a call on a runtime operand so an undeclared intrinsic cannot pass
# as an implicit external function declaration.
AC_DEFUN([LS_CHECK_BIT_SCAN], [
  AS_VAR_PUSHDEF([sixel_bit_scan_cache], [sixel_cv_have_$1])
  AC_CACHE_CHECK([for $1], [sixel_bit_scan_cache], [
    AC_LINK_IFELSE([AC_LANG_PROGRAM([$3], [$4])],
      [AS_VAR_SET([sixel_bit_scan_cache], [yes])],
      [AS_VAR_SET([sixel_bit_scan_cache], [no])])
  ])
  AS_VAR_IF([sixel_bit_scan_cache], [yes], [
    AC_DEFINE([$2], [1], [Define if $1 is available.])
  ])
  AS_VAR_POPDEF([sixel_bit_scan_cache])
])
LS_CHECK_BIT_SCAN([__builtin_ctzll], [HAVE_BUILTIN_CTZLL], [], [[
  volatile unsigned long long bits = 16;
  return __builtin_ctzll(bits);
]])
LS_CHECK_BIT_SCAN([__builtin_clzll], [HAVE_BUILTIN_CLZLL], [], [[
  volatile unsigned long long bits = 16;
  return __builtin_clzll(bits);
]])
LS_CHECK_BIT_SCAN([_BitScanForward64], [HAVE_BITSCAN_FORWARD64],
  [[#include <intrin.h>]], [[
  volatile unsigned long long bits = 16;
  unsigned long index = 0;
  return _BitScanForward64(&index, bits) ? (int)index : 0;
]])
LS_CHECK_BIT_SCAN([_BitScanReverse64], [HAVE_BITSCAN_REVERSE64],
  [[#include <intrin.h>]], [[
  volatile unsigned long long bits = 16;
  unsigned long index = 0;
  return _BitScanReverse64(&index, bits) ? (int)index : 0;
]])
AC_CACHE_CHECK([for __builtin_types_compatible_p with __typeof__],
               [sixel_cv_builtin_types_compatible_p], [
  AC_COMPILE_IFELSE([AC_LANG_PROGRAM([], [[
    int value = 0;
    typedef char match[__builtin_types_compatible_p(__typeof__(value), int)
                       && !__builtin_types_compatible_p(__typeof__(value), long)
                       ? 1 : -1];
    return (int)sizeof(match);
  ]])], [sixel_cv_builtin_types_compatible_p=yes],
        [sixel_cv_builtin_types_compatible_p=no])
])
AS_IF([test "x$sixel_cv_builtin_types_compatible_p" = xyes], [
  AC_DEFINE([HAVE_BUILTIN_TYPES_COMPATIBLE_P], [1],
            [Define if __builtin_types_compatible_p with __typeof__ works.])
])

# Checks for typedefs, structures, and compiler characteristics.
AC_C_INLINE
AC_TYPE_INT16_T
AC_TYPE_INT32_T
AC_TYPE_SIZE_T
AC_CACHE_CHECK([for ssize_t], [ls_cv_type_ssize_t], [
    AC_COMPILE_IFELSE(
        [AC_LANG_PROGRAM([[
#if !defined(_POSIX_C_SOURCE)
# define _POSIX_C_SOURCE 200809L
#endif
#if HAVE_SYS_TYPES_H
# include <sys/types.h>
#endif
        ]], [[
            ssize_t value;
            value = (ssize_t)0;
            (void)value;
        ]])],
        [ls_cv_type_ssize_t=yes],
        [ls_cv_type_ssize_t=no])
])
AS_IF([test "x$ls_cv_type_ssize_t" = xyes], [
    AC_DEFINE([HAVE_SSIZE_T], [1],
              [Define to 1 if the system has the type `ssize_t'.])
])
AC_CACHE_CHECK([for struct timeval], [ls_cv_type_struct_timeval], [
    AC_COMPILE_IFELSE(
        [AC_LANG_PROGRAM([[
#if !defined(_POSIX_C_SOURCE)
# define _POSIX_C_SOURCE 200809L
#endif
#if HAVE_SYS_TYPES_H
# include <sys/types.h>
#endif
#if HAVE_TIME_H
# include <time.h>
#endif
#if HAVE_SYS_TIME_H
# include <sys/time.h>
#endif
        ]], [[
            struct timeval value;
            value.tv_sec = 0;
            value.tv_usec = 0;
        ]])],
        [ls_cv_type_struct_timeval=yes],
        [ls_cv_type_struct_timeval=no])
])
AS_IF([test "x$ls_cv_type_struct_timeval" = xyes], [
    AC_DEFINE([HAVE_STRUCT_TIMEVAL], [1],
              [Define to 1 if the system has the type `struct timeval'.])
])
AC_TYPE_UINT16_T
AC_TYPE_UINT32_T

# Checks for library functions.
AC_FUNC_MALLOC
AC_FUNC_REALLOC

CLOCK_GETTIME_LIBS=""
LS_SAVED_LIBS=$LIBS
AC_SEARCH_LIBS([clock_gettime], [rt],
               [CLOCK_GETTIME_LIBS="$ac_cv_search_clock_gettime"])
AS_IF([test "x$CLOCK_GETTIME_LIBS" = "xnone required"],
      [CLOCK_GETTIME_LIBS=""])
AS_IF([test "x$CLOCK_GETTIME_LIBS" != "x" && \
       test "x$CLOCK_GETTIME_LIBS" != "xno"],
      [LIBS="$LIBS $CLOCK_GETTIME_LIBS"])

if test "x$using_cl" = "xyes"; then
    ac_cv_func_memcpy=yes
    ac_cv_func_memmove=yes
    ac_cv_func_memset=yes

    # Seed secure CRT symbols for cl/clang-cl builds where these APIs are
    # guaranteed by the Microsoft CRT family. This avoids redundant probes
    # while keeping MinGW/MSYS/Cygwin builds on the regular detection path.
    #
    # Seed policy table:
    #   +----------------+--------------------+
    #   | Cache variable | Seed value         |
    #   +----------------+--------------------+
    #   | ac_cv_func__*  | yes (MS CRT API)  |
    #   +----------------+--------------------+
    ac_cv_func__setmode=yes
    ac_cv_func__fileno=yes
    ac_cv_func__isatty=yes
    ac_cv_func__open=yes
    ac_cv_func__write=yes
    ac_cv_func__close=yes
    ac_cv_func__sopen_s=yes
fi

# Seed cache entries that are effectively fixed by host ABI families.
#
# Rationale:
# 1) fork() is unavailable on native Windows CRT environments.
# 2) Emscripten may expose fork() at link time in some SDK versions, but the
#    runtime path is ENOSYS, so shell/test flows must treat it as unavailable.
#
# Keeping this decision here avoids paying repeated probe costs while keeping
# behavior aligned with the existing platform policy below.
AS_CASE([$host_os],
        [*emscripten*|mingw*|*mingw*|*ucrt*|*win32*|*windows*],
        [ac_cv_func_fork=no])

AC_CHECK_FUNCS_PARALLEL([assert \
                         setmode \
                         _setmode \
                         memcpy \
                         memmove \
                         memset \
                         getopt \
                         getopt_long \
                         fileno \
                         _fileno \
                         _mktemp \
                         mkstemp \
                         mktemp \
                         fopen_s \
                         fsync \
                         _mkdir \
                         mkdir \
                         _chmod \
                         chmod \
                         signal \
                         strdup \
                         strcpy \
                         strcpy_s \
                         strtoul \
                         calloc \
                         clearerr \
                         stat \
                         fstat \
                         ftruncate \
                         setjmp \
                         longjmp \
                         strerror \
                         strerror_r \
                         _strerror_r \
                         _isatty \
                         isatty \
                         tcgetattr \
                         tcsetattr \
                         clock_gettime \
                         _sopen_s \
                         _open \
                         _write \
                         _close \
                         open \
                         sscanf_s \
                         strncmp \
                         tolower \
                         _stricmp \
                         _strcmpi \
                         strcasecmp \
                         ldiv \
                         floor \
                         pow \
                         select \
                         _fullpath \
                         _realpath \
                         _dupenv_s \
                         _putenv_s \
                         setenv \
                         realpath \
                         sqrt \
                         strchr \
                         strerror \
                         strstr \
                         fchmod \
                         strtol \
                         tmpnam \
                         gettimeofday \
                        ])

AC_CACHE_CHECK([for encoder process signal hook],
  [sixel_cv_encoder_sigint_sync], [
  AC_LINK_IFELSE([AC_LANG_SOURCE([[
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
#error The encoder signal hook is unavailable on this target
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <signal.h>
#include <unistd.h>
int main(void) { return kill(0, SIGUSR1); }
  ]])], [sixel_cv_encoder_sigint_sync=yes],
         [sixel_cv_encoder_sigint_sync=no])
])
AS_IF([test "x$sixel_cv_encoder_sigint_sync" = xyes], [
  AC_DEFINE([SIXEL_HAVE_ENCODER_SIGINT_SYNC], [1],
            [Define to 1 for the encoder process signal hook.])
])

AC_CACHE_CHECK([for Win32 output file APIs], [sixel_cv_win32_output_file], [
  AC_LINK_IFELSE([AC_LANG_SOURCE([[
#ifndef _WIN32
#error Windows file handles are unavailable on this target
#endif
#include <windows.h>
#include <io.h>
int main(void) {
    BY_HANDLE_FILE_INFORMATION info;
    HANDLE handle = (HANDLE)_get_osfhandle(0);
    return !(GetFileInformationByHandle(handle, &info) &&
             SetEndOfFile(handle));
}
  ]])], [sixel_cv_win32_output_file=yes], [sixel_cv_win32_output_file=no])
])
AS_IF([test "x$sixel_cv_win32_output_file" = xyes], [
  AC_DEFINE([HAVE_WIN32_OUTPUT_FILE_API], [1],
            [Define to 1 for Win32 output file identity and truncation.])
])

AC_CACHE_CHECK([for CLI nonblocking foreground terminal I/O],
  [sixel_cv_cli_color_tty], [
  AC_LINK_IFELSE([AC_LANG_SOURCE([[
#include "$srcdir/build-aux/cli-color-tty-probe.c"
  ]])], [sixel_cv_cli_color_tty=yes], [sixel_cv_cli_color_tty=no])
])
AS_IF([test "x$sixel_cv_cli_color_tty" = xyes], [
  AC_DEFINE([HAVE_CLI_COLOR_TTY], [1],
            [Define to 1 for CLI nonblocking foreground terminal I/O.])
  AC_CACHE_CHECK([for CLI scripted pseudo-terminal tests],
    [sixel_cv_cli_color_pty], [
    AC_LINK_IFELSE([AC_LANG_SOURCE([[
#define IMG2SIXEL_COLOR_PTY_PROBE 1
#include "$srcdir/build-aux/cli-color-tty-probe.c"
    ]])], [sixel_cv_cli_color_pty=yes], [sixel_cv_cli_color_pty=no])
  ])
  AS_IF([test "x$sixel_cv_cli_color_pty" = xyes], [
    AC_DEFINE([HAVE_CLI_COLOR_PTY], [1],
              [Define to 1 for CLI scripted pseudo-terminal tests.])
  ])
])

AS_IF([test "x$sixel_openvms_mode" = "xyes"], [
  # OpenVMS CRTL exposes several POSIX names through headers rather than as
  # plain lowercase linker symbols.  Re-check those functions with the normal
  # headers visible instead of relying on Autoconf's prototype-free fallback.
  for ac_func in chmod clock_gettime fchmod fileno fstat fsync ftruncate gettimeofday \
                 getopt isatty mkdir mkstemp mktemp open realpath select \
                 setenv stat strcasecmp strerror_r strdup waitpid; do
    eval "sixel_openvms_func_result=\${ac_cv_func_$ac_func-no}"
    AS_IF([test "x$sixel_openvms_func_result" != "xyes"], [
      AC_MSG_CHECKING([for $ac_func with OpenVMS CRTL headers])
      case "$ac_func" in
        chmod) sixel_openvms_func_body='return chmod("conftest.no", 0600);' ;;
        clock_gettime) sixel_openvms_func_body='struct timespec ts; return clock_gettime(CLOCK_REALTIME, &ts);' ;;
        fchmod) sixel_openvms_func_body='return fchmod(0, 0600);' ;;
        fileno) sixel_openvms_func_body='return fileno(stdin);' ;;
        fstat) sixel_openvms_func_body='struct stat st; return fstat(0, &st);' ;;
        fsync) sixel_openvms_func_body='return fsync(0);' ;;
        ftruncate) sixel_openvms_func_body='return ftruncate(0, 0);' ;;
        gettimeofday) sixel_openvms_func_body='struct timeval tv; return gettimeofday(&tv, 0);' ;;
        getopt) sixel_openvms_func_body='return getopt(0, (char * const *)0, "");' ;;
        isatty) sixel_openvms_func_body='return isatty(0);' ;;
        mkdir) sixel_openvms_func_body='return mkdir("conftest.dir", 0777);' ;;
        mkstemp) sixel_openvms_func_body='char tmpl[] = "tmpXXXXXX"; return mkstemp(tmpl);' ;;
        mktemp) sixel_openvms_func_body='char tmpl[] = "tmpXXXXXX"; return mktemp(tmpl) == 0;' ;;
        open) sixel_openvms_func_body='return open("conftest.no", O_RDONLY);' ;;
        realpath) sixel_openvms_func_body='char path[4096]; return realpath(".", path) == 0;' ;;
        select) sixel_openvms_func_body='return select(0, 0, 0, 0, 0);' ;;
        setenv) sixel_openvms_func_body='return setenv("A", "B", 1);' ;;
        stat) sixel_openvms_func_body='struct stat st; return stat("conftest.no", &st);' ;;
        strcasecmp) sixel_openvms_func_body='return strcasecmp("a", "A");' ;;
        strerror_r) sixel_openvms_func_body='char buf[64]; return strerror_r(1, buf, sizeof(buf));' ;;
        strdup) sixel_openvms_func_body='return strdup("x") == 0;' ;;
        waitpid) sixel_openvms_func_body='int status; return waitpid(-1, &status, 0);' ;;
      esac
      cat confdefs.h - <<_ACEOF >conftest.$ac_ext
/* end confdefs.h.  */
#if HAVE_CTYPE_H
# include <ctype.h>
#endif
#if HAVE_FCNTL_H
# include <fcntl.h>
#endif
#if HAVE_MATH_H
# include <math.h>
#endif
#if HAVE_SETJMP_H
# include <setjmp.h>
#endif
#if HAVE_SIGNAL_H
# include <signal.h>
#elif HAVE_SYS_SIGNAL_H
# include <sys/signal.h>
#endif
#if HAVE_STDIO_H
# include <stdio.h>
#endif
#if HAVE_STDLIB_H
# include <stdlib.h>
#endif
#if HAVE_STRING_H
# include <string.h>
#endif
#if HAVE_STRINGS_H
# include <strings.h>
#endif
#if HAVE_SYS_STAT_H
# include <sys/stat.h>
#endif
#if HAVE_SYS_TIME_H
# include <sys/time.h>
#endif
#if HAVE_SYS_TYPES_H
# include <sys/types.h>
#endif
#if HAVE_SYS_WAIT_H
# include <sys/wait.h>
#endif
#if HAVE_TIME_H
# include <time.h>
#endif
#if HAVE_UNISTD_H
# include <unistd.h>
#elif HAVE_SYS_UNISTD_H
# include <sys/unistd.h>
#endif
int
main (void)
{
  $sixel_openvms_func_body
}
_ACEOF
      AS_IF([ac_fn_c_try_link "$LINENO"],
            [sixel_openvms_func_result=yes],
            [sixel_openvms_func_result=no])
      rm -f core conftest.err conftest.$ac_objext conftest.beam \
        conftest$ac_exeext conftest.$ac_ext
      eval "ac_cv_func_$ac_func=\$sixel_openvms_func_result"
      AC_MSG_RESULT([$sixel_openvms_func_result])
      AS_IF([test "x$sixel_openvms_func_result" = "xyes"], [
        sixel_openvms_func_define=`printf '%s\n' "$ac_func" | $as_tr_cpp`
        AC_DEFINE_UNQUOTED([HAVE_$sixel_openvms_func_define], [1],
                           [Define to 1 if you have the `$ac_func' function.])
      ])
    ])
  done

  AS_IF([test "x$ac_cv_func_setjmp" != "xyes"], [
    AC_MSG_CHECKING([for setjmp with OpenVMS CRTL headers])
    AC_LINK_IFELSE(
      [AC_LANG_PROGRAM([[
#if HAVE_SETJMP_H
# include <setjmp.h>
#endif
      ]], [[
        jmp_buf sixel_openvms_setjmp_buf;
        return setjmp(sixel_openvms_setjmp_buf);
      ]])],
      [ac_cv_func_setjmp=yes],
      [ac_cv_func_setjmp=no])
    AC_MSG_RESULT([$ac_cv_func_setjmp])
    AS_IF([test "x$ac_cv_func_setjmp" = "xyes"], [
      AC_DEFINE([HAVE_SETJMP], [1],
                [Define to 1 if you have the `setjmp' function.])
    ])
  ])
])
LIBS=$LS_SAVED_LIBS
AC_SUBST([CLOCK_GETTIME_LIBS])
AC_CHECK_FUNCS([_sopen_s], [], [], [[#include <io.h>
#include <share.h>]])
AC_CACHE_CHECK([for _commit declared by io.h],
               [ac_cv_func__commit],
               [AC_LINK_IFELSE(
                  [AC_LANG_PROGRAM([[#include <io.h>]],
                                   [[int (*probe)(int) = _commit;
                                     return probe(0);]])],
                  [ac_cv_func__commit=yes],
                  [ac_cv_func__commit=no])])
AS_IF([test "x$ac_cv_func__commit" = xyes],
      [AC_DEFINE([HAVE__COMMIT], [1],
                 [Define to 1 if you have the '_commit' function.])])
AC_CHECK_FUNCS([open], [], [], [[#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>]])

AS_IF([test "x$ac_cv_func_gettimeofday" = xyes], [
    AC_MSG_CHECKING([whether gettimeofday uses a void* timezone argument])
    AC_COMPILE_IFELSE([
        AC_LANG_PROGRAM([
            #include <sys/types.h>
            #include <sys/time.h>
        ], [
            int (*probe)(struct timeval *, void *) = gettimeofday;
            return probe(0, 0);
        ])
    ], [
        AC_MSG_RESULT([yes])
        AC_DEFINE([HAVE_GETTIMEOFDAY_TZ_VOID], [1],
                  [gettimeofday timezone argument is void*])
    ], [
        AC_MSG_RESULT([no])
        AC_MSG_CHECKING([
            whether gettimeofday uses a struct timezone* argument
        ])
        AC_COMPILE_IFELSE([
            AC_LANG_PROGRAM([
                #include <sys/types.h>
                #include <sys/time.h>
            ], [
                int (*probe)(struct timeval *, struct timezone *) =
                    gettimeofday;
                return probe(0, 0);
            ])
        ], [
            AC_MSG_RESULT([yes])
            AC_DEFINE([HAVE_GETTIMEOFDAY_TZ_TIMEZONE], [1],
                      [gettimeofday timezone argument is struct timezone*])
        ], [
            AC_MSG_RESULT([no])
        ])
    ])
])

case "${host_os}" in
  mingw*)
    ;;
  emscripten*)
    AC_CHECK_HEADERS_PARALLEL([emscripten.h])
    AC_CHECK_FUNCS([emscripten_get_compiler_setting], [], [],
                   [[#include <emscripten.h>]])
    dnl fork() cache is pre-seeded above for emscripten hosts.
    AC_CHECK_FUNCS_PARALLEL([ \
        clock \
        nanosleep \
        usleep \
        fork \
        waitpid \
        posix_spawnp \
        execvp \
    ])
    ;;
  *)
    AC_CHECK_FUNCS_PARALLEL([ \
        clock \
        nanosleep \
        usleep \
        fork \
        getpgid \
        waitpid \
        posix_spawnp \
        execvp \
    ])
    ;;
esac

have_freedesktop_thumbnailing_prereqs=no
AS_IF([test "x$ac_cv_header_unistd_h" = "xyes" &&
       test "x$ac_cv_header_sys_wait_h" = "xyes" &&
       test "x$ac_cv_func_fork" = "xyes" &&
       test "x$ac_cv_header_emscripten_h" != "xyes"],
      [have_freedesktop_thumbnailing_prereqs=yes])

AC_PATH_PROG([FILE_CMD], [file])
AC_PATH_PROG([CP_CMD], [cp])
sixel_file_mime_option=''
if test -n "$FILE_CMD"; then
    AC_MSG_CHECKING([for file(1) MIME option])
    sixel_file_mime_fixture="${srcdir}/tests/data/inputs/formats/rgba.png"
    sixel_carriage_return=`printf '\r'`
    for sixel_candidate in '--mime-type' '-I' '-i'; do
        sixel_file_mime_output=`"$FILE_CMD" "$sixel_candidate" \
            "$sixel_file_mime_fixture" 2>/dev/null`
        # file(1) may emit CRLF on some platforms; trim only trailing CR
        # without spawning extra helpers inside this probe loop.
        sixel_file_mime_output=${sixel_file_mime_output%"$sixel_carriage_return"}
        case "$sixel_file_mime_output" in
            image/*|*:[[:space:]]image/*|*" image/"*)
                sixel_file_mime_option="$sixel_candidate"
                break
                ;;
        esac
    done
    if test -n "$sixel_file_mime_option"; then
        AC_MSG_RESULT([$sixel_file_mime_option])
    else
        AC_MSG_RESULT([none])
    fi
fi
AC_DEFINE_UNQUOTED([SIXEL_FILE_MIME_OPTION], ["$sixel_file_mime_option"],
                   [file(1) option used to obtain MIME type in thumbnailer
                    loader.])

AS_IF([test "x$have_freedesktop_thumbnailing_prereqs" = "xyes" &&
       test -n "$sixel_file_mime_option"],
      [AC_DEFINE([HAVE_FREEDESKTOP_THUMBNAILING], [1],
                 [Define to 1 when freedesktop thumbnailing loader
                  prerequisites are available.])])

if test x$ac_cv_header_windows_h = xyes; then
    AC_DEFINE([HAVE_WINDOWS_PROC], [1],
              [Define to 1 if Win32 process APIs are available.])
fi

# The opt-in timer needs monotonic time and nonblocking process supervision.
# Probe the full primitive set; unsupported hosts keep the legacy timeout CLI.
sixel_child_time_save_LIBS="$LIBS"
LIBS="$CLOCK_GETTIME_LIBS $LIBS"
AC_CACHE_CHECK([for complete-command POSIX timing primitives],
  [sixel_cv_lso_child_time], [
  AC_LINK_IFELSE([AC_LANG_SOURCE([[
#if defined(__COSMOPOLITAN__) || defined(__EMSCRIPTEN__) || \
    defined(__wasm__) || defined(__CYGWIN__)
#error The timing supervisor requires a native POSIX process executable.
#endif
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
int main(void) {
  struct timespec t;
  struct pollfd p;
  struct sigaction a;
  sigset_t s;
  siginfo_t info;
  int f[2];
  sigemptyset(&s);
  sigaction(SIGCHLD, &a, 0);
  sigprocmask(SIG_BLOCK, &s, 0);
  pipe(f);
  fcntl(f[0], F_SETFL, O_NONBLOCK);
  poll(&p, 0, 0);
  setsid();
  setpgid(0, 0);
  kill(0, 0);
  waitpid(-1, 0, WNOHANG);
  waitid(P_PID, 1, &info, WEXITED | WNOWAIT | WNOHANG);
  fork();
  return clock_gettime(CLOCK_MONOTONIC, &t);
}
]])], [sixel_cv_lso_child_time=yes], [sixel_cv_lso_child_time=no])
])
LIBS="$sixel_child_time_save_LIBS"
AS_IF([test "x$sixel_cv_lso_child_time" = "xyes"],
      [AC_DEFINE([HAVE_LSO_CHILD_TIME], [1],
        [Define if complete-command POSIX timing primitives are available.])])
AM_CONDITIONAL([HAVE_LSO_CHILD_TIME],
               [test "x$sixel_cv_lso_child_time" = "xyes" &&
                test "x$build_lso_timeout" = "xyes"])

AC_CHECK_DECLS([SIGINT, SIGTERM, SIGHUP],,,
               [
                   #ifdef HAVE_SIGNAL_H
                   # include <signal.h>
                   #elif HAVE_SYS_SIGNAL_H
                   # include <sys/signal.h>
                   #endif
               ])

loaders="stb_image"
have_curl="no"
have_fetch="no"
have_jpeg="no"
LIBJPEG_PKG_NAME=""
have_lcms2="no"
have_webp="no"
LIBWEBP_PKG_NAME=""
have_png="no"
have_tiff="no"
LIBTIFF_PKG_NAME=""
have_winpthread="no"
have_wic="no"
have_coregraphics="no"
have_gdk_pixbuf2="no"
have_gdk_pixbuf_244="no"
have_gdk_pixbuf_pkg="no"
have_gdk_pixbuf_loader="no"
have_librsvg="no"
GDK_PIXBUF_QUERY_LOADERS=""
have_sse2=no
have_xgetbv_intrin=no
have_neon=no

REQUIRES_PRIVATE=""
LIBS_PRIVATE="$LIBS"
AS_IF([test "x$enable_emscripten_webgpu" = xyes],
    [LIBS_PRIVATE="$LIBS_PRIVATE -sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=131072"])

AS_IF([test "x$enable_abort_trace" != "xno"], [
  AC_DEFINE([SIXEL_ENABLE_ABORT_TRACE],
            [1],
            [Define to 1 if CLI abort tracing is enabled])
  AC_CHECK_LIB([execinfo],
               [backtrace],
               [ABORTTRACE_LIBS="$ABORTTRACE_LIBS -lexecinfo"],
               [],
               [])
  ac_save_LIBS="$LIBS"
  LIBS="$LIBS $ABORTTRACE_LIBS"
  AC_CHECK_FUNCS([backtrace backtrace_symbols_fd],
                 [],
                 [],
                 [[#include <execinfo.h>]])
  LIBS="$ac_save_LIBS"
  AC_CHECK_LIB([dbghelp],
               [SymInitialize],
               [ABORTTRACE_LIBS="$ABORTTRACE_LIBS -ldbghelp"
                AC_DEFINE([HAVE_DBGHELP],
                          [1],
                          [Define to 1 if dbghelp is available])],
               [],
               [])
])
AC_SUBST([ABORTTRACE_LIBS])


if test "x$THREAD_LIBS" != x; then
    LIBS_PRIVATE="$LIBS_PRIVATE $THREAD_LIBS"
fi

case "${host_cpu}" in
  x86_64|amd64|i*86)
    if test "x$enable_xsave_probe" != xno && \
       test "x$ac_cv_header_immintrin_h" = xyes; then
        AC_MSG_CHECKING([whether _xgetbv(0) links without extra flags])
        AC_LINK_IFELSE([
            AC_LANG_PROGRAM([[#include <immintrin.h>]],
                            [[unsigned long long xcr0;
                              xcr0 = _xgetbv(0);
                              return (int)xcr0;]])],
            [have_xgetbv_intrin=yes],
            [have_xgetbv_intrin=no])
        AC_MSG_RESULT([$have_xgetbv_intrin])
    fi
    ;;
  *)
    ;;
esac

if test "x$enable_xsave_probe" = xyes && \
   test "x$have_xgetbv_intrin" != xyes; then
    AC_MSG_ERROR([--enable-xsave-probe requested but _xgetbv is unavailable])
fi

if test "x$enable_xsave_probe" != xno && \
   test "x$have_xgetbv_intrin" = xyes; then
    AC_DEFINE([HAVE_XGETBV_INTRIN], [1],
              [Define to 1 if _xgetbv is available without extra flags])
    AC_DEFINE([ENABLE_XSAVE_PROBE], [1],
              [Define to 1 to enable XGETBV probing for AVX support])
fi

message_gdk_pixbuf_loader=
if test x$with_gdk_pixbuf2 != xno || \
   test x$enable_gdk_pixbuf_loader != xno; then
    AC_MSG_NOTICE([checking for gdk-pixbuf-2.0])
    if test x${PKG_CONFIG} != x; then
        PKG_CHECK_MODULES([GDK_PIXBUF],
                          [gdk-pixbuf-2.0 >= 2.28 gmodule-2.0],
                          [have_gdk_pixbuf_pkg=yes],
                          [have_gdk_pixbuf_pkg=no])
        if test x$have_gdk_pixbuf_pkg = xyes; then
            AC_MSG_NOTICE([gdk-pixbuf-2.0 cflags is ${GDK_PIXBUF_CFLAGS}])
            AC_MSG_NOTICE([gdk-pixbuf-2.0 libs is ${GDK_PIXBUF_LIBS}])
        elif test x$with_gdk_pixbuf2 = xyes || \
                test x$enable_gdk_pixbuf_loader = xyes; then
            AC_MSG_ERROR([gdk-pixbuf-2.0 not found via pkg-config])
        else
            AC_MSG_NOTICE([gdk-pixbuf-2.0 not found; disabling gdk-pixbuf2])
        fi
    else
        AC_MSG_NOTICE([pkg-config is not available])
        if test x${GDK_PIXBUF_CFLAGS} != x && \
           test x${GDK_PIXBUF_LIBS} != x; then
            have_gdk_pixbuf_pkg=yes
            AC_MSG_NOTICE([gdk-pixbuf-2.0 cflags is ${GDK_PIXBUF_CFLAGS}])
            AC_MSG_NOTICE([gdk-pixbuf-2.0 libs is ${GDK_PIXBUF_LIBS}])
        elif test x$with_gdk_pixbuf2 = xyes || \
                test x$enable_gdk_pixbuf_loader = xyes; then
            AC_MSG_ERROR([please set GDK_PIXBUF_CFLAGS and GDK_PIXBUF_LIBS, or install pkg-config.])
        else
            AC_MSG_NOTICE([gdk-pixbuf-2.0 not found; disabling gdk-pixbuf2])
        fi
    fi
fi

if test x$have_gdk_pixbuf_pkg = xyes ; then
    if test x$enable_gdk_pixbuf_loader != xno ; then
        have_gdk_pixbuf_loader=yes
        message_gdk_pixbuf_loader=yes
        if test x${PKG_CONFIG} != x; then
            PKG_CHECK_VAR([GDK_PIXBUF_BINARY_VERSION],
                          [gdk-pixbuf-2.0],
                          [gdk_pixbuf_binary_version],
                          [GDK_PIXBUF_BINARY_VERSION=])
            PKG_CHECK_VAR([GDK_PIXBUF_MODULEDIR],
                          [gdk-pixbuf-2.0],
                          [gdk_pixbuf_moduledir],
                          [GDK_PIXBUF_MODULEDIR=])
        fi
    fi

    if test x$with_gdk_pixbuf2 != xno ; then
        AC_DEFINE(HAVE_GDK_PIXBUF2, 1, [whether gdk-pixbuf2 is available])
        loaders="${loaders} gdk-pixbuf2"
        REQUIRES_PRIVATE="$REQUIRES_PRIVATE gdk-pixbuf-2.0"
        LIBS_PRIVATE="$LIBS_PRIVATE $GDK_PIXBUF_LIBS"
        if test x${PKG_CONFIG} != x; then
            PKG_CHECK_EXISTS([gdk-pixbuf-2.0 >= 2.44],
                             [have_gdk_pixbuf_244=yes],
                             [have_gdk_pixbuf_244=no])
        fi
    elif test x$with_gdk_pixbuf2 = xyes; then
        AC_MSG_ERROR([unable to find gdk-pixbuf-2.0])
    fi
fi

if test x$have_gdk_pixbuf_244 = xyes ; then
    AC_DEFINE(HAVE_GDK_PIXBUF_244, 1,
              [whether gdk-pixbuf2 2.44 or later is available])
fi

if test "x$GDK_PIXBUF_BINARY_VERSION" = x; then
    GDK_PIXBUF_BINARY_VERSION=2.10.0
fi

if test "x$GDK_PIXBUF_MODULEDIR" = x; then
    if test x${PKG_CONFIG} != x; then
        GDK_PIXBUF_MODULEDIR=`$PKG_CONFIG --variable=gdk_pixbuf_moduledir \
                                         gdk-pixbuf-2.0 2>/dev/null`
    fi
fi

if test "x$GDK_PIXBUF_MODULEDIR" = x; then
    GDK_PIXBUF_MODULEDIR='${libdir}/gdk-pixbuf-2.0/${GDK_PIXBUF_BINARY_VERSION}/loaders'
fi

if test "x$GDK_PIXBUF_MODULEDIR" != x; then
    AC_MSG_NOTICE([gdk-pixbuf moduledir is ${GDK_PIXBUF_MODULEDIR}])
fi

if test x$have_gdk_pixbuf_loader = xyes; then
    if test x${PKG_CONFIG} != x; then
        PKG_CHECK_VAR([GDK_PIXBUF_QUERY_LOADERS],
                      [gdk-pixbuf-2.0],
                      [gdk_pixbuf_query_loaders],
                      [],
                      [GDK_PIXBUF_QUERY_LOADERS=])
    fi
    if test "x$GDK_PIXBUF_QUERY_LOADERS" = x; then
        AC_PATH_PROG([GDK_PIXBUF_QUERY_LOADERS],
                     [gdk-pixbuf-query-loaders])
    fi
    if test "x$GDK_PIXBUF_QUERY_LOADERS" != x; then
        AC_MSG_NOTICE([gdk-pixbuf-query-loaders is ${GDK_PIXBUF_QUERY_LOADERS}])
    else
        AC_MSG_WARN([gdk-pixbuf-query-loaders not found; skipping cache updates during install])
    fi
fi

AM_CONDITIONAL([ENABLE_GDK_PIXBUF_LOADER],
               [test "x$enable_gdk_pixbuf_loader" = "xyes" -a \
                     "x$have_gdk_pixbuf_pkg" = "xyes"])

AC_SUBST(GDK_PIXBUF_BINARY_VERSION)
AC_SUBST(GDK_PIXBUF_MODULEDIR)
AC_SUBST(GDK_PIXBUF_CFLAGS)
AC_SUBST(GDK_PIXBUF_LIBS)
AC_SUBST(GDK_PIXBUF_QUERY_LOADERS)

# CoreGraphics, Metal, and AppKit do not depend on one another.  Queue only
# requested, uncached probes, then consume their answers in the usual order.
# Quick Look and the Carbon fallback retain their prerequisite checks below.
AS_CASE([$host_os], [darwin*], [
    sixel_macos_probe_dir="$ac_pwd/conftest-frameworks$$"
    sixel_macos_probe_pids=
    sixel_macos_probe_pending=
    sixel_macos_probe_active=0
    sixel_macos_probe_max=$CPU_COUNT
    case $sixel_macos_probe_max in
      ''|0|*[[!0-9]]*) sixel_macos_probe_max=1 ;;
    esac
    sixel_wait_macos_probes () {
        sixel_macos_probe_status=0
        for sixel_macos_probe_pid in $sixel_macos_probe_pids; do
            wait "$sixel_macos_probe_pid" || sixel_macos_probe_status=$?
        done
        sixel_macos_probe_pids=
        sixel_macos_probe_active=0
        return "$sixel_macos_probe_status"
    }
    AS_IF([test x$with_coregraphics != xno], [
        LS_QUEUE_MACOS_PROBE([sixel_cv_macos_coregraphics],
                            [LS_PROBE_COREGRAPHICS])
    ])
    AS_IF([test x$with_metal != xno], [
        LS_QUEUE_MACOS_PROBE([sixel_cv_macos_metal], [LS_PROBE_METAL])
    ])
    AS_IF([test x$enable_appkit != xno], [
        LS_QUEUE_MACOS_PROBE([sixel_cv_macos_appkit], [LS_PROBE_APPKIT])
    ])
    sixel_wait_macos_probes ||
        AC_MSG_ERROR([could not run macOS framework probes])
    for sixel_macos_probe_name in $sixel_macos_probe_pending; do
        cat "$sixel_macos_probe_dir/$sixel_macos_probe_name/probe.log" >&5
        IFS= read -r sixel_macos_probe_result \
            < "$sixel_macos_probe_dir/$sixel_macos_probe_name/result" ||
            AC_MSG_ERROR([could not read macOS framework probe result])
        case $sixel_macos_probe_result in
          yes|no) ;;
          *) AC_MSG_ERROR([invalid macOS framework probe result]) ;;
        esac
        eval "$sixel_macos_probe_name=\$sixel_macos_probe_result"
    done
    if test -d "$sixel_macos_probe_dir"; then
        rm -rf "$sixel_macos_probe_dir"
    fi
])

if test x$with_coregraphics != xno; then
    AC_CACHE_CHECK([for CoreGraphics and ImageIO],
                   [sixel_cv_macos_coregraphics], [LS_PROBE_COREGRAPHICS])
    have_coregraphics=$sixel_cv_macos_coregraphics
    if test x$have_coregraphics = xyes; then
        AC_DEFINE(HAVE_COREGRAPHICS, 1, [whether CoreGraphics is available])
        COREGRAPHICS_LIBS="-framework CoreFoundation -framework CoreGraphics -framework ImageIO"
        COREGRAPHICS_CFLAGS=""
        loaders="${loaders} coregraphics"
        LIBS_PRIVATE="$LIBS_PRIVATE $COREGRAPHICS_LIBS"
    elif test x$with_coregraphics = xyes; then
        AC_MSG_ERROR([unable to find CoreGraphics])
    fi
fi
AC_SUBST(COREGRAPHICS_CFLAGS)
AC_SUBST(COREGRAPHICS_LIBS)

METAL_LIBS=""
METAL_CFLAGS=""
have_metal=no
case $host_os in
  darwin*)
    if test x$with_metal != xno; then
        AC_CACHE_CHECK([for Metal],
                       [sixel_cv_macos_metal], [LS_PROBE_METAL])
        have_metal=$sixel_cv_macos_metal
        if test x$have_metal = xyes; then
            AC_DEFINE(HAVE_METAL, 1,
                      [whether Metal GPU palette apply is available])
            METAL_LIBS="-framework Metal -framework Foundation"
            METAL_CFLAGS=""
            LIBS_PRIVATE="$LIBS_PRIVATE $METAL_LIBS"
        elif test x$with_metal = xyes; then
            AC_MSG_ERROR([unable to find Metal framework])
        fi
    fi
    ;;
  *)
    if test x$with_metal = xyes; then
        AC_MSG_ERROR([Metal GPU palette apply requires macOS])
    fi
    ;;
esac
AC_SUBST(METAL_CFLAGS)
AC_SUBST(METAL_LIBS)
AM_CONDITIONAL([HAVE_METAL], [test x$have_metal = xyes])
AS_IF([test x$have_metal = xyes], [
    AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
#if !defined(__clang__) || defined(__FAST_MATH__)
#error The histogram probe requires Clang with ordered floating point
#endif
__attribute__((noinline)) int sixel_probe_noinline(void) { return 0; }
    ]])], [
        AC_DEFINE([HAVE_METAL_KMEANS_FMA_PROBE], [1],
                  [Define if Metal K-means can probe FP64 contraction])
    ])
])

# The C and Objective-C compilers can support different diagnostic pragmas.
AS_IF([test "x$have_metal" = xyes], [
  AC_LANG_PUSH([Objective C])
  AC_CACHE_CHECK(
    [whether Objective-C can silence -Wanalyzer-malloc-leak via pragmas],
    [ac_cv_objc_diag_wanalyzer_malloc_leak],
    [
     ac_save_OBJCFLAGS="$OBJCFLAGS"
     OBJCFLAGS="$OBJCFLAGS -Werror"
     AC_COMPILE_IFELSE(
       [AC_LANG_SOURCE([[
         #pragma GCC diagnostic push
         #pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
         int main(void) { return 0; }
         #pragma GCC diagnostic pop
       ]])],
       [ac_cv_objc_diag_wanalyzer_malloc_leak=yes],
       [ac_cv_objc_diag_wanalyzer_malloc_leak=no])
     OBJCFLAGS="$ac_save_OBJCFLAGS"
    ])
  AC_LANG_POP([Objective C])
  AS_IF([test "x$ac_cv_objc_diag_wanalyzer_malloc_leak" = xyes], [
    AC_DEFINE([HAVE_OBJC_DIAGNOSTIC_WANALYZER_MALLOC_LEAK], [1],
              [Define to 1 if Objective-C can ignore -Wanalyzer-malloc-leak])
  ])
])

# Vulkan compute backend. Metal stays the GPU engine on Apple hosts. Shaders
# come from build-time glslc SPIR-V, runtime libshaderc, or both.
VULKAN_LIBS=""
VULKAN_CFLAGS=""
SHADERC_LIBS=""
SHADERC_CFLAGS=""
have_vulkan=no
have_shaderc=no
have_vulkan_prebuilt_spirv=no
if test x$with_vulkan != xno; then
    if test x$enable_emscripten_webgpu = xyes; then
        if test x$with_vulkan = xyes; then
            AC_MSG_ERROR([The WebGPU backend cannot be combined with Vulkan])
        fi
    elif test x$have_metal = xyes; then
        if test x$with_vulkan = xyes; then
            AC_MSG_ERROR([Vulkan GPU palette apply cannot be combined with Metal])
        fi
    elif test "x$enable_amalgamated_lib" = "xyes" ||
            test "x$enable_amalgamated_tools" = "xyes"; then
        # The amalgamation generator does not embed Vulkan shaders yet.
        if test x$with_vulkan = xyes; then
            AC_MSG_ERROR([Vulkan GPU palette apply is not supported in amalgamated builds yet])
        fi
    else
        case $host_os in
          mingw*|cygwin*|msys*)
            if test x$with_vulkan = xyes; then
                AC_MSG_ERROR([Vulkan GPU palette apply is not supported on Windows yet])
            fi
            ;;
          *)
            PKG_CHECK_MODULES([VULKAN], [vulkan],
                              [have_vulkan_dep=yes], [have_vulkan_dep=no])
            if test x$have_vulkan_dep = xyes; then
                AC_PATH_PROG([GLSLC], [glslc], [])
                if test -n "$GLSLC"; then
                    have_vulkan_prebuilt_spirv=yes
                fi
                if test x$with_shaderc != xno; then
                    PKG_CHECK_MODULES([SHADERC], [shaderc],
                                      [have_shaderc=yes], [have_shaderc=no])
                    if test x$have_shaderc = xno && test x$with_shaderc = xyes; then
                        AC_MSG_ERROR([unable to find libshaderc])
                    fi
                fi
                if test x$have_shaderc = xyes ||
                        test x$have_vulkan_prebuilt_spirv = xyes; then
                    have_vulkan=yes
                elif test x$with_vulkan = xyes; then
                    AC_MSG_ERROR([Vulkan needs glslc at build time or libshaderc at runtime])
                fi
            elif test x$with_vulkan = xyes; then
                AC_MSG_ERROR([unable to find the Vulkan loader])
            fi
            ;;
        esac
    fi
fi
if test x$have_vulkan = xyes; then
    AC_DEFINE(HAVE_VULKAN, 1,
              [whether Vulkan GPU palette apply is available])
    REQUIRES_PRIVATE="$REQUIRES_PRIVATE vulkan"
    LIBS_PRIVATE="$LIBS_PRIVATE $VULKAN_LIBS"
    if test x$have_shaderc = xyes; then
        AC_DEFINE(HAVE_SHADERC, 1,
                  [whether libshaderc compiles Vulkan GLSL at runtime])
        REQUIRES_PRIVATE="$REQUIRES_PRIVATE shaderc"
        LIBS_PRIVATE="$LIBS_PRIVATE $SHADERC_LIBS"
    fi
    if test x$have_vulkan_prebuilt_spirv = xyes; then
        AC_DEFINE(HAVE_VULKAN_PREBUILT_SPIRV, 1,
                  [whether Vulkan SPIR-V is compiled at build time])
    fi
else
    have_shaderc=no
    have_vulkan_prebuilt_spirv=no
    VULKAN_LIBS=""
    VULKAN_CFLAGS=""
    SHADERC_LIBS=""
    SHADERC_CFLAGS=""
fi
AC_SUBST(VULKAN_CFLAGS)
AC_SUBST(VULKAN_LIBS)
AC_SUBST(SHADERC_CFLAGS)
AC_SUBST(SHADERC_LIBS)
AC_SUBST(GLSLC)
AM_CONDITIONAL([HAVE_VULKAN], [test x$have_vulkan = xyes])
AM_CONDITIONAL([HAVE_SHADERC], [test x$have_shaderc = xyes])
AM_CONDITIONAL([HAVE_VULKAN_PREBUILT_SPIRV],
               [test x$have_vulkan_prebuilt_spirv = xyes])

QUICKLOOK_LIBS=""
QUICKLOOK_CFLAGS=""
have_quicklook_preview=no
have_quicklook_thumbnailing=no
case $host_os in
  darwin*)
    if test x$enable_quicklook_preview != xno; then
        if test x$have_coregraphics != xyes; then
            if test x$enable_quicklook_preview = xyes; then
                AC_MSG_ERROR([Quick Look preview requires CoreGraphics support])
            fi
        else
            saved_LIBS="$LIBS"
            LIBS="$LIBS -framework QuickLook -framework CoreServices \
                  -framework ApplicationServices -framework CoreGraphics"
            AC_CACHE_CHECK([for Quick Look preview],
                           [sixel_cv_macos_quicklook], [
                AC_LINK_IFELSE(
                    [AC_LANG_PROGRAM([[#include <CoreServices/CoreServices.h>
#include <QuickLook/QuickLook.h>
#include <CoreGraphics/CoreGraphics.h>]],
                                 [[CGSize size = CGSizeMake(1.0f, 1.0f);
#if defined(__clang__)
# pragma clang diagnostic push
# pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(__GNUC__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
CGImageRef image = QLThumbnailImageCreate(NULL, NULL, size, NULL);
if (image) {
    CGImageRelease(image);
}
#if defined(__clang__)
# pragma clang diagnostic pop
#elif defined(__GNUC__)
# pragma GCC diagnostic pop
#endif
]])],
                    [sixel_cv_macos_quicklook=yes],
                    [sixel_cv_macos_quicklook=no])
            ])
            have_quicklook_preview=$sixel_cv_macos_quicklook
            LIBS="$saved_LIBS"
            if test x$have_quicklook_preview = xyes; then
                AC_DEFINE(HAVE_QUICKLOOK, 1,
                          [whether macOS Quick Look is available])
                QUICKLOOK_LIBS="-framework QuickLook -framework CoreServices \
                                -framework ApplicationServices \
                                -framework CoreGraphics"
                QUICKLOOK_CFLAGS=""
                loaders="${loaders} quicklook"
                AC_LANG_PUSH([Objective C])
                saved_LIBS_OBJC="$LIBS"
                added_OBJC_LIBS="-framework QuickLookThumbnailing \
                                   -framework UniformTypeIdentifiers \
                                   -framework Foundation"
                LIBS="$LIBS $added_OBJC_LIBS"
                AC_CACHE_CHECK([for Quick Look Thumbnailing],
                               [sixel_cv_macos_quicklook_thumbnailing], [
                    AC_LINK_IFELSE(
                        [AC_LANG_PROGRAM([[#import <Foundation/Foundation.h>
#import <QuickLookThumbnailing/QuickLookThumbnailing.h>]],
                                     [[@autoreleasepool {
    NSURL *url = [NSURL fileURLWithPath:@"/"];
    CGSize size = CGSizeMake(16.0f, 16.0f);
    QLThumbnailGenerationRequest *request =
        [[QLThumbnailGenerationRequest alloc]
            initWithFileAtURL:url
                         size:size
                        scale:1.0f
          representationTypes:
              QLThumbnailGenerationRequestRepresentationTypeThumbnail];
    [[QLThumbnailGenerator sharedGenerator] cancelRequest:request];
    [request release];
} return 0;]])],
                        [sixel_cv_macos_quicklook_thumbnailing=yes],
                        [sixel_cv_macos_quicklook_thumbnailing=no])
                ])
                have_quicklook_thumbnailing=$sixel_cv_macos_quicklook_thumbnailing
                LIBS="$saved_LIBS_OBJC"
                AC_LANG_POP([Objective C])
                if test x$have_quicklook_thumbnailing = xyes; then
                    AC_DEFINE(HAVE_QUICKLOOK_THUMBNAILING, 1,
                              [whether macOS Quick Look Thumbnailing is available])
                    QUICKLOOK_LIBS="$QUICKLOOK_LIBS $added_OBJC_LIBS"
                fi
                # Static consumers need the complete loader framework set.
                LIBS_PRIVATE="$LIBS_PRIVATE $QUICKLOOK_LIBS"
            elif test x$enable_quicklook_preview = xyes; then
                AC_MSG_ERROR([unable to find Quick Look framework])
            fi
        fi
    fi
    ;;
  *)
    if test x$enable_quicklook_preview = xyes; then
        AC_MSG_ERROR([Quick Look preview requires macOS])
    fi
    ;;
esac

AC_SUBST(QUICKLOOK_CFLAGS)
AC_SUBST(QUICKLOOK_LIBS)
AM_CONDITIONAL([HAVE_QUICKLOOK_THUMBNAILING],
               [test x$have_quicklook_thumbnailing = xyes])

CLIPBOARD_LIBS=""
CLIPBOARD_CFLAGS=""
have_clipboard_macos=no
have_clipboard_macos_appkit=no
have_clipboard_macos_carbon=no
have_clipboard_windows=no
have_clipboard_linux=no
case $host_os in
  darwin*)
    if test x$enable_appkit != xno; then
        AC_CACHE_CHECK([for the AppKit clipboard],
                       [sixel_cv_macos_appkit], [LS_PROBE_APPKIT])
        have_clipboard_macos_appkit=$sixel_cv_macos_appkit
        have_clipboard_macos=$sixel_cv_macos_appkit
        if test x$have_clipboard_macos_appkit = xyes; then
            AC_DEFINE(HAVE_APPKIT, 1,
                      [whether AppKit clipboard backend is available])
            CLIPBOARD_LIBS="-framework AppKit -framework Foundation"
        fi
    fi
    if test x$have_clipboard_macos != xyes; then
        AC_LANG_PUSH([C])
        saved_LIBS="$LIBS"
        LIBS="$LIBS -framework Carbon -framework CoreGraphics \
            -framework CoreFoundation"
        AC_CACHE_CHECK([for the Carbon clipboard],
                       [sixel_cv_macos_carbon], [
            AC_LINK_IFELSE(
                [AC_LANG_PROGRAM([[#include <ApplicationServices/ApplicationServices.h>]],
                             [[PasteboardRef pasteboard;
    OSStatus status;

    pasteboard = NULL;
    status = PasteboardCreate(kPasteboardClipboard, &pasteboard);
    if (status != noErr) {
        return 1;
    }
    status = PasteboardSynchronize(pasteboard);
    return status != noErr;]])],
                [sixel_cv_macos_carbon=yes],
                [sixel_cv_macos_carbon=no])
        ])
        have_clipboard_macos=$sixel_cv_macos_carbon
        if test x$have_clipboard_macos = xyes; then
            have_clipboard_macos_carbon=yes
            CLIPBOARD_LIBS="-framework Carbon -framework CoreGraphics \
                -framework CoreFoundation"
        fi
        LIBS="$saved_LIBS"
        AC_LANG_POP([C])
    fi
    if test x$have_clipboard_macos = xyes; then
        LIBS_PRIVATE="$LIBS_PRIVATE $CLIPBOARD_LIBS"
        AC_DEFINE(HAVE_CLIPBOARD_MACOS, 1,
                  [whether macOS clipboard backend is available])
    fi
    ;;
  mingw* | msys*)
    AC_CHECK_LIB([user32], [OpenClipboard],
        [have_clipboard_windows=yes
         AC_DEFINE(HAVE_CLIPBOARD_WINDOWS, 1,
                   [whether Windows clipboard backend is available])
         CLIPBOARD_LIBS="-luser32"],
        [have_clipboard_windows=no])
    ;;
  linux*)
    have_clipboard_linux=yes
    AC_DEFINE(HAVE_CLIPBOARD_LINUX, 1,
              [whether Linux clipboard backend is available])
    ;;
esac

AC_SUBST(CLIPBOARD_CFLAGS)
AC_SUBST(CLIPBOARD_LIBS)
AM_CONDITIONAL([HAVE_CLIPBOARD_MACOS],
               [test x$have_clipboard_macos = xyes])
AM_CONDITIONAL([HAVE_CLIPBOARD_MACOS_APPKIT],
               [test x$have_clipboard_macos_appkit = xyes])
AM_CONDITIONAL([HAVE_CLIPBOARD_MACOS_CARBON],
               [test x$have_clipboard_macos_carbon = xyes])

APPLE_QUICKLOOK_EXTENSION_LIBS=""
APPLE_QUICKLOOK_REGISTER_LIBS=""
APPLE_QUICKLOOK_OBJCFLAGS="-fobjc-arc -fmodules"
have_nsworkspace_openurls_returns_running_application=no
have_nsworkspace_openurls_returns_bool=no
have_quicklook_extension=no
message_quicklook_extension=no
case $host_os in
  darwin*)
    if test x$enable_quicklook_extension != xno; then
        AS_IF([! "$SHELL" "$srcdir/quicklook-extension/check-package-tools.sh"             "$QUICKLOOK_PACKAGE_VERSION" "$PACKAGE_VERSION"],
            [AC_MSG_ERROR([Quick Look package prerequisites are not satisfied])])
        AS_IF([test -n "$SIXEL_SHEBANG_FILE"],
              [AC_MSG_ERROR([Quick Look bundles require native Mach-O executables; --with-shebang-file is incompatible])])
        quicklook_os_version_ok=yes
        quicklook_os_reason="requires macOS 10.15 or newer"
        macos_product_version=""
        if command -v sw_vers >/dev/null 2>&1; then
            macos_product_version=`sw_vers -productVersion 2>/dev/null`
        fi
        if test "x$macos_product_version" != x; then
            # Parse version components with shell parameter expansion to
            # reduce process spawning in configure.
            macos_version_major=${macos_product_version%%.*}
            macos_version_minor=${macos_product_version#*.}
            if test "x$macos_version_minor" = "x$macos_product_version"; then
                macos_version_minor=0
            else
                macos_version_minor=${macos_version_minor%%.*}
                if test "x$macos_version_minor" = x; then
                    macos_version_minor=0
                fi
            fi
            case $macos_version_major in
              ''|*[[!0-9]]*)
                quicklook_os_version_ok=no
                quicklook_os_reason="unable to parse macOS version ($macos_product_version)"
                ;;
              10)
                case $macos_version_minor in ''|*[[!0-9]]*) macos_version_minor=0 ;; esac
                if test "$macos_version_minor" -lt 15; then
                    quicklook_os_version_ok=no
                fi
                ;;
              *)
                if test "$macos_version_major" -lt 10; then
                    quicklook_os_version_ok=no
                fi
                ;;
            esac
        else
            quicklook_os_version_ok=no
            quicklook_os_reason="unable to determine macOS version"
        fi

        if test x$quicklook_os_version_ok != xyes; then
            if test x$enable_quicklook_extension = xyes; then
                AC_MSG_ERROR([Quick Look extension requires macOS 10.15 or newer ($quicklook_os_reason)])
            else
                message_quicklook_extension="no (${quicklook_os_reason})"
            fi
        else
        AC_LANG_PUSH([Objective C])
        saved_LIBS="$LIBS"
        added_LIBS=
        added_LIBS="$added_LIBS -framework Foundation "
        added_LIBS="$added_LIBS -framework AppKit "
        added_LIBS="$added_LIBS -framework QuickLookUI "
        added_LIBS="$added_LIBS -framework QuickLookThumbnailing "
        added_LIBS="$added_LIBS -framework UniformTypeIdentifiers "
        added_LIBS="$added_LIBS -framework CoreGraphics "
        added_LIBS="$added_LIBS -framework ImageIO "
        LIBS="$LIBS $added_LIBS"
        AC_CACHE_CHECK([for Quick Look extension frameworks],
                       [sixel_cv_macos_quicklook_extension], [
            AC_LINK_IFELSE(
                [AC_LANG_PROGRAM([[
#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>
#import <QuickLookUI/QuickLookUI.h>
#import <QuickLookThumbnailing/QuickLookThumbnailing.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>]],
                             [[QLThumbnailReply *reply = nil; (void)reply;]])],
                [sixel_cv_macos_quicklook_extension=yes],
                [sixel_cv_macos_quicklook_extension=no])
        ])
        have_quicklook_extension=$sixel_cv_macos_quicklook_extension
        LIBS="$saved_LIBS"
        AC_LANG_POP([Objective C])
        if test x$have_quicklook_extension = xyes; then
            AC_MSG_CHECKING([whether NSWorkspace openURLs returns NSRunningApplication *])
            AC_LANG_PUSH([Objective C])
            saved_LIBS_OBJC="$LIBS"
            LIBS="$LIBS $added_LIBS"
            AC_CACHE_VAL([sixel_cv_macos_nsworkspace_running_application], [
                AC_COMPILE_IFELSE(
                    [AC_LANG_PROGRAM([[
#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>]],
                                 [[NSURL *url = [NSURL fileURLWithPath:@"/tmp"];
NSError *error = nil;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
NSRunningApplication *app = [[NSWorkspace sharedWorkspace]
    openURLs:@[url]
    withApplicationAtURL:url
    options:NSWorkspaceLaunchDefault
    configuration:@{}
    error:&error];
#pragma clang diagnostic pop
(void)app;
(void)error;]])],
                    [sixel_cv_macos_nsworkspace_running_application=yes],
                    [sixel_cv_macos_nsworkspace_running_application=no])
            ])
            have_nsworkspace_openurls_returns_running_application=\
$sixel_cv_macos_nsworkspace_running_application
            AC_LANG_POP([Objective C])
            LIBS="$saved_LIBS_OBJC"
            AC_MSG_RESULT([$have_nsworkspace_openurls_returns_running_application])

            if test x$have_nsworkspace_openurls_returns_running_application != xyes; then
                AC_MSG_CHECKING([whether NSWorkspace openURLs returns BOOL])
                AC_LANG_PUSH([Objective C])
                saved_LIBS_OBJC="$LIBS"
                LIBS="$LIBS $added_LIBS"
                AC_CACHE_VAL([sixel_cv_macos_nsworkspace_bool], [
                    AC_COMPILE_IFELSE(
                        [AC_LANG_PROGRAM([[
#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>]],
                                     [[NSURL *url = [NSURL fileURLWithPath:@"/tmp"];
NSError *error = nil;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
BOOL success = [[NSWorkspace sharedWorkspace]
    openURLs:@[url]
    withApplicationAtURL:url
    options:NSWorkspaceLaunchDefault
    configuration:@{}
    error:&error];
#pragma clang diagnostic pop
(void)success;
(void)error;]])],
                        [sixel_cv_macos_nsworkspace_bool=yes],
                        [sixel_cv_macos_nsworkspace_bool=no])
                ])
                have_nsworkspace_openurls_returns_bool=$sixel_cv_macos_nsworkspace_bool
                AC_LANG_POP([Objective C])
                LIBS="$saved_LIBS_OBJC"
                AC_MSG_RESULT([$have_nsworkspace_openurls_returns_bool])
            fi

            if test x$have_nsworkspace_openurls_returns_running_application = xyes; then
                AC_DEFINE(
                    HAVE_NSWORKSPACE_OPENURLS_RETURNS_RUNNING_APPLICATION,
                    1,
                    [whether NSWorkspace openURLs returns NSRunningApplication *])
            fi
            if test x$have_nsworkspace_openurls_returns_bool = xyes; then
                AC_DEFINE(
                    HAVE_NSWORKSPACE_OPENURLS_RETURNS_BOOL,
                    1,
                    [whether NSWorkspace openURLs returns BOOL])
            fi

            APPLE_QUICKLOOK_EXTENSION_LIBS="$added_LIBS"
            APPLE_QUICKLOOK_REGISTER_LIBS=
            APPLE_QUICKLOOK_REGISTER_LIBS="$APPLE_QUICKLOOK_REGISTER_LIBS -framework Foundation "
            APPLE_QUICKLOOK_REGISTER_LIBS="$APPLE_QUICKLOOK_REGISTER_LIBS -framework CoreServices "
            APPLE_QUICKLOOK_REGISTER_LIBS="$APPLE_QUICKLOOK_REGISTER_LIBS -framework UniformTypeIdentifiers "
            message_quicklook_extension=yes
        elif test x$enable_quicklook_extension = xyes; then
            AC_MSG_ERROR([Quick Look extension requested, but required frameworks were not found])
        else
            message_quicklook_extension="no (required frameworks unavailable)"
        fi
    fi
    fi
    ;;
  *)
    if test x$enable_quicklook_extension = xyes; then
        AC_MSG_ERROR([Quick Look extension requires macOS])
    fi
    ;;
esac

AMALGAMATION_NEEDS_OBJC=no
if test x$want_amalgamated_sources = xyes; then
    if test x$have_clipboard_macos_appkit = xyes \
        || test x$have_quicklook_thumbnailing = xyes \
        || test x$have_metal = xyes; then
        AMALGAMATION_NEEDS_OBJC=yes
    fi
fi
AM_CONDITIONAL([AMALGAMATION_NEEDS_OBJC],
               [test x$AMALGAMATION_NEEDS_OBJC = xyes])

AC_SUBST(APPLE_QUICKLOOK_EXTENSION_LIBS)
AC_SUBST(APPLE_QUICKLOOK_REGISTER_LIBS)
AC_SUBST(APPLE_QUICKLOOK_OBJCFLAGS)
AM_CONDITIONAL([HAVE_APPLE_QUICKLOOK_EXTENSION], [test x$have_quicklook_extension = xyes])

if test x$with_gd != xno && test "x$using_cl" != "xyes"; then
    AC_MSG_NOTICE([checking for GD])
    CFLAGS_BACKUP=$CFLAGS
    LDFLAGS_BACKUP=$LDFLAGS
    if test x$with_gd != xyes -a x$with_gd != xauto; then
        if test ! -d "$with_gd"; then
            AC_MSG_ERROR(["${with_gd}" is not directory])
        fi
        ADDED_CFLAGS="-I${with_gd}/include"
        ADDED_LIBS="-L${with_gd}/lib -lgd"
    else
        if test x${prefix} != x -a x${prefix} != xNONE; then
            ADDED_CFLAGS="-I${prefix}/include"
            ADDED_LIBS="-L${prefix}/lib -lgd"
        else
            ADDED_CFLAGS="-I/usr/local/include"
            ADDED_LIBS="-L/usr/local/lib -lgd"
        fi
    fi
    CFLAGS="${CFLAGS} ${GD_CFLAGS}"
    LDFLAGS="${LDFLAGS} ${GD_LIBS}"
    AC_CHECK_HEADER([gd.h],
                    [AC_CHECK_LIB([gd],
                                  [gdImageCreateFromGifPtr],
                                  [have_gd="yes"
                                   GD_CFLAGS=$ADDED_CFLAGS
                                   GD_LIBS=$ADDED_LIBS],
                                  [have_gd="no"])])
    CFLAGS=$CFLAGS_BACKUP
    LDFLAGS=$LDFLAGS_BACKUP
    if test x${PKG_CONFIG} != x; then
        if test x$have_gd != xyes -a ! -d "$with_gd"; then
            PKG_CHECK_MODULES(GD, [gdlib], [have_gd=yes], [have_gd=no])
        fi
    fi
    if test x$have_gd = xyes; then
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        CFLAGS="$CFLAGS $GD_CFLAGS"
        LDFLAGS="${LDFLAGS} ${GD_LIBS}"
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromGifPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromGifPtr],   [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromGifAnimPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromGifAnimPtr], [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromPngPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromPngPtr],   [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromBmpPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromBmpPtr],   [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromJpegPtrEx],
                     [AC_CHECK_DECLS([gdImageCreateFromJpegPtrEx],[], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromJpegPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromJpegPtr],  [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromTgaPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromTgaPtr],   [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromWBMPPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromWBMPPtr],  [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromTiffPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromTiffPtr], [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromGdPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromGdPtr],   [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromGd2Ptr],
                     [AC_CHECK_DECLS([gdImageCreateFromGd2Ptr],   [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImageCreateFromWebpPtr],
                     [AC_CHECK_DECLS([gdImageCreateFromWebpPtr], [], [], [ #include <gd.h> ])])
        AC_CHECK_LIB([gd],
                     [gdImagePaletteToTrueColor],
                     [AC_CHECK_DECLS([gdImagePaletteToTrueColor], [], [], [ #include <gd.h> ])])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        AC_DEFINE(HAVE_GD, 1, [whether gd is available])
        loaders="${loaders} gd"
        REQUIRES_PRIVATE="$REQUIRES_PRIVATE gdlib"
        LIBS_PRIVATE="$LIBS_PRIVATE $GD_LIBS"
    else
        GD_CFLAGS=
        GD_LIBS=
        AC_MSG_ERROR(gd is not available.)
    fi

    case $host in
        *-*-cygwin)
            AC_CHECK_LIB(iconv, [libiconv], [],
                         [AC_CHECK_LIB(iconv, [iconv], [],
                                       [AC_MSG_ERROR([please install libiconv])])
                         ])
            ;;
        *-*-interix)
            AM_CPPFLAGS="-D_ALL_SOURCES"
            AC_SUBST([AM_CPPFLAGS])
            ;;
    esac

    AC_MSG_NOTICE([gd cflags is ${GD_CFLAGS}])
    AC_MSG_NOTICE([gd libs is ${GD_LIBS}])
fi
AC_SUBST(GD_CFLAGS)
AC_SUBST(GD_LIBS)

if test x$with_libcurl != xno && test "x$using_cl" != "xyes"; then
    dnl When building with MSVC from MSYS2, build/host differ even though
    dnl feature checks still need to run against the active compiler setup.
    if test x$build = x$host -o x$using_cl = xyes; then
        AC_MSG_NOTICE([checking for libcurl])
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        if test x$with_libcurl != xyes -a x$with_libcurl != xauto; then
            if test ! -d "$with_libcurl"; then
                AC_MSG_ERROR(["${with_libcurl}" is not directory])
            fi
            ADDED_CFLAGS="-I${with_libcurl}/include"
            ADDED_LIBS="-L${with_libcurl}/lib -lcurl"
        else
            if test x${prefix} != x -a x${prefix} != xNONE; then
                ADDED_CFLAGS="-I${prefix}/include"
                ADDED_LIBS="-L${prefix}/lib -lcurl"
            else
                ADDED_CFLAGS="-I/usr/local/include"
                ADDED_LIBS="-L/usr/local/lib -lcurl"
            fi
        fi
        CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
        LDFLAGS="${LDFLAGS} ${ADDED_LIBS}"
        AC_CHECK_HEADER([curl/curl.h],
                        [AC_CHECK_LIB([curl],
                                      [curl_easy_cleanup],
                                      [have_curl=yes
                                       LIBCURL_CFLAGS=$ADDED_CFLAGS
                                       LIBCURL_LIBS=$ADDED_LIBS],
                                      [have_curl=no])])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$have_curl != xyes -a ! -d "$with_libcurl"; then
            if test x${PKG_CONFIG} != x; then
                PKG_CHECK_MODULES(LIBCURL,
                                  [libcurl],
                                  [have_curl=yes],
                                  [have_curl=no])
            fi
        fi
    fi
    if test x$have_curl = xyes; then
        if test x${net} = x; then
            net="libcurl"
        else
            net="${net} libcurl"
        fi
        REQUIRES_PRIVATE="$REQUIRES_PRIVATE libcurl"
        LIBS_PRIVATE="$LIBS_PRIVATE $LIBCURL_LIBS"
        AC_DEFINE(HAVE_LIBCURL, 1, [whether libcurl is available])
    else
        if test x$with_libcurl != xauto; then
            AC_MSG_ERROR([unable to find libcurl])
        fi
    fi
    AC_MSG_NOTICE([libcurl cflags is ${LIBCURL_CFLAGS}])
    AC_MSG_NOTICE([libcurl libs is ${LIBCURL_LIBS}])
fi
AC_SUBST(LIBCURL_CFLAGS)
AC_SUBST(LIBCURL_LIBS)

if test x$with_libfetch != xno; then
    AC_MSG_NOTICE([checking for libfetch])
    if test x$host_os = xemscripten; then
        dnl Emscripten provides network fetch via -sFETCH=1 instead of BSD
        dnl libfetch headers/libraries.
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        LDFLAGS="$LDFLAGS -sFETCH=1"
        AC_MSG_CHECKING([whether emscripten accepts -sFETCH=1])
        AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                       [sixel_emscripten_fetch=yes],
                       [sixel_emscripten_fetch=no])
        AC_MSG_RESULT([$sixel_emscripten_fetch])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$sixel_emscripten_fetch = xyes; then
            have_fetch=yes
            LIBFETCH_CFLAGS=""
            LIBFETCH_LIBS=""
            dnl Ensure -sFETCH=1 reaches final executable link lines even
            dnl when libsixel is built as a static archive.
            case " $LDFLAGS " in
            *" -sFETCH=1 "*) ;;
            *) LDFLAGS="$LDFLAGS -sFETCH=1" ;;
            esac
        elif test x$with_libfetch = xyes; then
            AC_MSG_ERROR([-sFETCH=1 is not supported by this emscripten])
        fi
    else
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        if test x$with_libfetch != xyes -a x$with_libfetch != xauto; then
            if test ! -d "$with_libfetch"; then
                AC_MSG_ERROR(["${with_libfetch}" is not directory])
            fi
            ADDED_CFLAGS="-I${with_libfetch}/include"
            ADDED_LIBS="-L${with_libfetch}/lib -lfetch"
        else
            if test x${prefix} != x -a x${prefix} != xNONE; then
                ADDED_CFLAGS="-I${prefix}/include"
                ADDED_LIBS="-L${prefix}/lib -lfetch"
            else
                ADDED_CFLAGS="-I/usr/local/include"
                ADDED_LIBS="-L/usr/local/lib -lfetch"
            fi
        fi

        CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
        LDFLAGS="${LDFLAGS} ${ADDED_LIBS}"
        AC_COMPILE_IFELSE(
            [AC_LANG_PROGRAM([[#include <fetch.h>]], [[]])],
            [AC_CHECK_LIB([fetch],
                          [fetchGetURL],
                          [have_fetch=yes
                           LIBFETCH_CFLAGS=$ADDED_CFLAGS
                           LIBFETCH_LIBS=$ADDED_LIBS],
                          [have_fetch=no])],
            [have_fetch=no])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP

        if test x$have_fetch != xyes -a ! -d "$with_libfetch"; then
            if test x${PKG_CONFIG} != x; then
                PKG_CHECK_MODULES(LIBFETCH,
                                  [libfetch],
                                  [have_fetch=yes],
                                  [have_fetch=no])
            fi
        fi
    fi

    if test x$have_fetch = xyes; then
        AS_CASE([$host_os], [emscripten*], [], [
          sixel_saved_fetch_cflags="$CFLAGS"
          CFLAGS="$CFLAGS $LIBFETCH_CFLAGS"
          AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
#include <fetch.h>
typedef fetchIO sixel_fetch_probe_type;
]])], [AC_DEFINE([HAVE_LIBFETCH_FETCHIO], [1],
                 [Define to 1 if libfetch exposes the fetchIO API])])
          CFLAGS="$sixel_saved_fetch_cflags"
        ])
        if test x${net} = x; then
            net="libfetch"
        else
            net="${net} libfetch"
        fi
        AC_DEFINE(HAVE_LIBFETCH, 1, [whether libfetch is available])
        LIBS_PRIVATE="$LIBS_PRIVATE $LIBFETCH_LIBS"
    else
        if test x$with_libfetch != xauto; then
            AC_MSG_ERROR([unable to find libfetch])
        fi
    fi
    AC_MSG_NOTICE([libfetch cflags is ${LIBFETCH_CFLAGS}])
    AC_MSG_NOTICE([libfetch libs is ${LIBFETCH_LIBS}])
fi
AC_SUBST(LIBFETCH_CFLAGS)
AC_SUBST(LIBFETCH_LIBS)

if test x$with_winhttp != xno; then
    case "$host_os" in
    mingw* | cygwin* | msys* | msvc*)
        AC_MSG_NOTICE([checking for WinHTTP])
        CFLAGS_BACKUP="$CFLAGS"
        LIBS_BACKUP="$LIBS"
        if test x$with_winhttp != xyes -a x$with_winhttp != xauto; then
            if test ! -d "$with_winhttp"; then
                AC_MSG_ERROR(["${with_winhttp}" is not directory])
            fi
            if test "x${using_cl}" = xyes; then
                if test "x${using_clangcl}" = xyes; then
                    ADDED_CFLAGS="-I${with_winhttp}/include"
                    ADDED_LIBS="-L${with_winhttp}/lib -lwinhttp"
                else
                ADDED_CFLAGS="-I${with_winhttp}\\include"
                ADDED_LIBS="-LIBPATH:${with_winhttp}/lib winhttp.lib"
                fi
            else
                ADDED_CFLAGS="-I${with_winhttp}/include"
                ADDED_LIBS="-L${with_winhttp}/lib -lwinhttp"
            fi
        else
            if test x${prefix} != x -a x${prefix} != xNONE; then
                if test "x${using_cl}" = xyes; then
                    if test "x${using_clangcl}" = xyes; then
                        ADDED_CFLAGS="-I${prefix}/include"
                        ADDED_LIBS="-L${prefix}/lib -lwinhttp"
                    else
                        ADDED_CFLAGS=
                        ADDED_LIBS="winhttp.lib"
                    fi
                else
                    ADDED_CFLAGS="-I${prefix}/include"
                    ADDED_LIBS="-L${prefix}/lib -lwinhttp"
                fi
            else
                if test "x${using_cl}" = xyes; then
                    if test "x${using_clangcl}" = xyes; then
                        ADDED_CFLAGS="-I/usr/local/include"
                        ADDED_LIBS="-L/usr/local/lib -lwinhttp"
                    else
                        ADDED_CFLAGS=
                        ADDED_LIBS="winhttp.lib"
                    fi
                else
                    ADDED_CFLAGS="-I/usr/local/include"
                    ADDED_LIBS="-L/usr/local/lib -lwinhttp"
                fi
            fi
        fi
        CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
        LIBS="${LIBS} ${ADDED_LIBS}"
        have_winhttp=yes
        if test "x${using_cl}" = xyes -a "x${using_clangcl}" != xyes; then
            AC_LINK_IFELSE(
                [AC_LANG_PROGRAM([[#include <windows.h>
#include <winhttp.h>
                ]], [[
                  HINTERNET session;

                  session = WinHttpOpen(L"libsixel",
                                        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                        WINHTTP_NO_PROXY_NAME,
                                        WINHTTP_NO_PROXY_BYPASS,
                                        0);
                  if (session != NULL) {
                      WinHttpCloseHandle(session);
                  }
                  return 0;
                ]])],
                [],
                [have_winhttp=no
                 AC_MSG_WARN([winhttp is not available.])])
        else
            AC_COMPILE_IFELSE(
                [AC_LANG_PROGRAM([[#include <windows.h>
#include <winhttp.h>
                ]], [[]])],
                [AC_CHECK_LIB([winhttp],
                              [WinHttpOpen],
                              [],
                              [have_winhttp=no
                               AC_MSG_WARN([library winhttp is not avilable.])
                              ])],
                [have_winhttp=no
                 AC_MSG_WARN([windows.h or winhttp.h is not avilable.])
                ])
        fi
        CFLAGS=$CFLAGS_BACKUP
        LIBS=$LIBS_BACKUP

        AS_IF([test "x$have_winhttp" = "xyes"],
              [AC_DEFINE([HAVE_WINHTTP],
                         [1],
                         [whether WinHTTP is available])
               if test x${net} = x; then
                   net="winhttp"
               else
                   net="${net} winhttp"
               fi
               WINHTTP_CFLAGS=$ADDED_CFLAGS
               WINHTTP_LIBS=$ADDED_LIBS],
              [])

        AC_MSG_NOTICE([winhttp cflags is ${WINHTTP_CFLAGS}])
        AC_MSG_NOTICE([winhttp libs is ${WINHTTP_LIBS}])
        ;;
    *)
        have_winhttp=no
        ;;
    esac
fi

AC_SUBST(WINHTTP_CFLAGS)
AC_SUBST(WINHTTP_LIBS)

if test x$with_jpeg != xno; then
    if test x$host_os = xemscripten -a x$with_jpeg != xno; then
        dnl Validate Emscripten codec flag support before enabling jpeg.
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        CFLAGS="$CFLAGS -sUSE_LIBJPEG=1"
        LDFLAGS="$LDFLAGS -sUSE_LIBJPEG=1"
        AC_MSG_CHECKING([whether emscripten accepts -sUSE_LIBJPEG=1])
        AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                       [sixel_emscripten_use_libjpeg=yes],
                       [sixel_emscripten_use_libjpeg=no])
        AC_MSG_RESULT([$sixel_emscripten_use_libjpeg])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$sixel_emscripten_use_libjpeg = xyes; then
            have_jpeg=yes
            LIBJPEG_CFLAGS="-sUSE_LIBJPEG=1"
            LIBJPEG_LIBS="-sUSE_LIBJPEG=1"
            LIBJPEG_PKG_NAME=libjpeg
        elif test x$with_jpeg = xyes; then
            AC_MSG_ERROR([-sUSE_LIBJPEG=1 is not supported by this emscripten])
        fi
    fi
    dnl When building with MSVC from MSYS2, build/host differ even though
    dnl feature checks still need to run against the active compiler setup.
    if test x$build = x$host -o x$using_cl = xyes; then
        AC_MSG_NOTICE([checking for jpeg])
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        if test x$with_jpeg != xyes -a x$with_jpeg != xauto; then
            if test ! -d "$with_jpeg"; then
                AC_MSG_ERROR(["${with_jpeg}" is not directory])
            fi
            ADDED_CFLAGS="-I${with_jpeg}/include"
            ADDED_LIBS="-L${with_jpeg}/lib -ljpeg"
        else
            if test x${prefix} != x -a x${prefix} != xNONE; then
                ADDED_CFLAGS="-I${prefix}/include"
                ADDED_LIBS="-L${prefix}/lib -ljpeg"
            else
                ADDED_CFLAGS="-I/usr/local/include"
                ADDED_LIBS="-L/usr/local/lib -ljpeg"
            fi
        fi
        CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
        LDFLAGS="${LDFLAGS} ${ADDED_LIBS}"
        AC_CHECK_HEADER([jpeglib.h],
                        [AC_CHECK_LIB([jpeg],
                                      [jpeg_read_header],
                                      [have_jpeg=yes
                                       LIBJPEG_CFLAGS=$ADDED_CFLAGS
                                       LIBJPEG_LIBS=$ADDED_LIBS],
                                      [have_jpeg=no])],
                        [have_jpeg=no])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$have_jpeg != xyes -a ! -d "$with_jpeg"; then
            if test x${PKG_CONFIG} != x; then
                PKG_CHECK_MODULES(LIBJPEG,
                                  [libjpeg],
                                  [have_jpeg=yes
                                   LIBJPEG_PKG_NAME=libjpeg],
                                  [have_jpeg=no])
                if test x$have_jpeg != xyes; then
                    PKG_CHECK_MODULES(LIBJPEG,
                                      [libjpeg-turbo],
                                      [have_jpeg=yes
                                       LIBJPEG_PKG_NAME=libjpeg-turbo],
                                      [have_jpeg=no])
                fi
            fi
        fi
    fi
    if test x$have_jpeg = xyes; then
        dnl pkg-config can describe libraries for another compiler or CRT.
        dnl Validate the base header and symbol before enabling the loader.
        JPEG_CHECK_CFLAGS_BACKUP=$CFLAGS
        JPEG_CHECK_LIBS_BACKUP=$LIBS
        CFLAGS="$CFLAGS $LIBJPEG_CFLAGS"
        LIBS="$LIBJPEG_LIBS $LIBS"
        AC_MSG_CHECKING([whether libjpeg headers and library are usable])
        AC_LINK_IFELSE([AC_LANG_PROGRAM(
            [[#include <stdio.h>
#include <jpeglib.h>]],
            [[struct jpeg_error_mgr error;
              (void)jpeg_std_error(&error);]])],
            [have_jpeg=yes],
            [have_jpeg=no
             LIBJPEG_CFLAGS=
             LIBJPEG_LIBS=
             LIBJPEG_PKG_NAME=])
        AC_MSG_RESULT([$have_jpeg])
        CFLAGS=$JPEG_CHECK_CFLAGS_BACKUP
        LIBS=$JPEG_CHECK_LIBS_BACKUP
    fi
    if test x$have_jpeg = xyes; then
        have_jpeg12_api=no
        have_jpeg16_api=no
        have_jpeg_arith_decoder=no

        JPEG_CHECK_CFLAGS_BACKUP=$CFLAGS
        JPEG_CHECK_LIBS_BACKUP=$LIBS
        CFLAGS="${CFLAGS} ${LIBJPEG_CFLAGS}"
        LIBS="${LIBS} ${LIBJPEG_LIBS}"

        AC_MSG_CHECKING([for libjpeg 12-bit scanline API])
        AC_LINK_IFELSE(
            [AC_LANG_PROGRAM(
                [[
#include <stdio.h>
#include <jpeglib.h>
                ]],
                [[
#if !defined(MAXJ12SAMPLE)
# error "missing MAXJ12SAMPLE"
#endif
                    j_decompress_ptr cinfo = (j_decompress_ptr)0;
                    J12SAMPLE sample = MAXJ12SAMPLE;
                    J12SAMPROW row = &sample;
                    J12SAMPARRAY scanlines = &row;
                    (void)jpeg12_read_scanlines(cinfo, scanlines, (JDIMENSION)0);
                ]])],
            [have_jpeg12_api=yes],
            [have_jpeg12_api=no])
        AC_MSG_RESULT([$have_jpeg12_api])

        AC_MSG_CHECKING([for libjpeg 16-bit scanline API])
        AC_LINK_IFELSE(
            [AC_LANG_PROGRAM(
                [[
#include <stdio.h>
#include <jpeglib.h>
                ]],
                [[
#if !defined(MAXJ16SAMPLE)
# error "missing MAXJ16SAMPLE"
#endif
                    j_decompress_ptr cinfo = (j_decompress_ptr)0;
                    J16SAMPLE sample = MAXJ16SAMPLE;
                    J16SAMPROW row = &sample;
                    J16SAMPARRAY scanlines = &row;
                    (void)jpeg16_read_scanlines(cinfo, scanlines, (JDIMENSION)0);
                ]])],
            [have_jpeg16_api=yes],
            [have_jpeg16_api=no])
        AC_MSG_RESULT([$have_jpeg16_api])

        AC_MSG_CHECKING([for libjpeg arithmetic decode support])
        AC_LINK_IFELSE(
            [AC_LANG_PROGRAM(
                [[
#include <stdio.h>
#include <jpeglib.h>
                ]],
                [[
#ifndef D_ARITH_CODING_SUPPORTED
# error "missing D_ARITH_CODING_SUPPORTED"
#endif
                    return 0;
                ]])],
            [have_jpeg_arith_decoder=yes],
            [have_jpeg_arith_decoder=no])
        AC_MSG_RESULT([$have_jpeg_arith_decoder])

        CFLAGS=$JPEG_CHECK_CFLAGS_BACKUP
        LIBS=$JPEG_CHECK_LIBS_BACKUP

        AC_DEFINE(HAVE_JPEG, 1, [whether jpeg codec library is available])
        if test x$have_jpeg12_api = xyes; then
            AC_DEFINE(HAVE_JPEG12_API, 1,
                      [whether libjpeg 12-bit scanline API is available])
        fi
        if test x$have_jpeg16_api = xyes; then
            AC_DEFINE(HAVE_JPEG16_API, 1,
                      [whether libjpeg 16-bit scanline API is available])
        fi
        if test x$have_jpeg_arith_decoder = xyes; then
            AC_DEFINE(HAVE_JPEG_ARITH_DECODER, 1,
                      [whether libjpeg arithmetic decode support is available])
        fi
        loaders="${loaders} jpeg"
        dnl Emscripten ports are link flags, not installed pkg-config modules.
        if test x$host_os != xemscripten; then
            if test x$LIBJPEG_PKG_NAME != x; then
                REQUIRES_PRIVATE="$REQUIRES_PRIVATE $LIBJPEG_PKG_NAME"
            else
                REQUIRES_PRIVATE="$REQUIRES_PRIVATE libjpeg"
            fi
        fi
        LIBS_PRIVATE="$LIBS_PRIVATE $LIBJPEG_LIBS"
        AC_MSG_NOTICE([jpeg cflags is ${LIBJPEG_CFLAGS}])
        AC_MSG_NOTICE([jpeg libs is ${LIBJPEG_LIBS}])
    else
        if test x$with_jpeg != xauto; then
            AC_MSG_ERROR([unable to find jpeg codec library])
        fi
        AC_MSG_NOTICE([libjpeg is not available])
    fi
fi
AC_SUBST(LIBJPEG_CFLAGS)
AC_SUBST(LIBJPEG_LIBS)

if test x$with_png != xno; then
    if test x$host_os = xemscripten -a x$with_png != xno; then
        dnl Validate Emscripten codec flag support before enabling png.
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        CFLAGS="$CFLAGS -sUSE_LIBPNG=1"
        LDFLAGS="$LDFLAGS -sUSE_LIBPNG=1"
        AC_MSG_CHECKING([whether emscripten accepts -sUSE_LIBPNG=1])
        AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                       [sixel_emscripten_use_libpng=yes],
                       [sixel_emscripten_use_libpng=no])
        AC_MSG_RESULT([$sixel_emscripten_use_libpng])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$sixel_emscripten_use_libpng = xyes; then
            have_png=yes
            LIBPNG_CFLAGS="-sUSE_LIBPNG=1"
            LIBPNG_LIBS="-sUSE_LIBPNG=1"
            LIBPNG_PKG_NAME=libpng
        elif test x$with_png = xyes; then
            AC_MSG_ERROR([-sUSE_LIBPNG=1 is not supported by this emscripten])
        fi
    fi
    dnl When building with MSVC from MSYS2, build/host differ even though
    dnl feature checks still need to run against the active compiler setup.
    if test x$build = x$host -o x$using_cl = xyes; then
        AC_MSG_NOTICE([checking for png])
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        PNG_LIBNAME=png
        if test "x$using_cl" = "xyes"; then
            PNG_LIBNAME=png16
        fi
        if test x$with_png != xyes -a x$with_png != xauto; then
            if test ! -d "$with_png"; then
                AC_MSG_ERROR(["${with_png}" is not directory])
            fi
            ADDED_CFLAGS="-I${with_png}/include"
            ADDED_LDFLAGS="-L${with_png}/lib"
        else
            if test x${prefix} != x -a x${prefix} != xNONE; then
                ADDED_CFLAGS="-I${prefix}/include"
                ADDED_LDFLAGS="-L${prefix}/lib"
            else
                ADDED_CFLAGS="-I/usr/local/include"
                ADDED_LDFLAGS="-L/usr/local/lib"
            fi
        fi
        CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
        LDFLAGS="${LDFLAGS} ${ADDED_LDFLAGS}"
        AC_CHECK_HEADER([png.h],
                        [AC_CHECK_LIB([png16],
                                      [png_sig_cmp],
                                      [have_png=yes
                                       LIBPNG_CFLAGS=$ADDED_CFLAGS
                                       LIBPNG_LIBS="${ADDED_LDFLAGS} -lpng16"
                                       LIBPNG_PKG_NAME=libpng16],
                                      [AC_CHECK_LIB([png],
                                                    [png_sig_cmp],
                                                    [have_png=yes
                                                     LIBPNG_CFLAGS=$ADDED_CFLAGS
                                                     LIBPNG_LIBS="${ADDED_LDFLAGS} -lpng"
                                                     LIBPNG_PKG_NAME=libpng],
                                                    [have_png=no])])])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$have_png != xyes -a ! -d "$with_png"; then
            if test x${PKG_CONFIG} != x; then
                PKG_CHECK_MODULES(LIBPNG,
                                  [libpng],
                                  [have_png=yes
                                   LIBPNG_PKG_NAME=libpng],
                                  [have_png=no])
                if test x$have_png != xyes; then
                    PKG_CHECK_MODULES(LIBPNG,
                                      [libpng16],
                                      [have_png=yes
                                       LIBPNG_PKG_NAME=libpng16],
                                      [have_png=no])
                fi
            fi
        fi
    fi
    if test x$have_png = xyes; then
        dnl Dependency discovery alone does not guarantee the required API.
        dnl Link the same probe as Meson without running target programs.
        CFLAGS_BACKUP=$CFLAGS
        LIBS_BACKUP=$LIBS
        CFLAGS="$CFLAGS $LIBPNG_CFLAGS"
        LIBS="$LIBPNG_LIBS $LIBS"
        AC_CHECK_DECLS([png_set_gray_1_2_4_to_8, png_set_expand_gray_1_2_4_to_8],
                       [], [], [ #include <png.h> ])
        AC_MSG_CHECKING([for required libpng reader and writer APIs])
        AC_LINK_IFELSE([AC_LANG_SOURCE([[
#include "$srcdir/build-aux/libpng-api-probe.c"
        ]])], [have_png=yes], [have_png=no])
        AC_MSG_RESULT([$have_png])
        CFLAGS=$CFLAGS_BACKUP
        LIBS=$LIBS_BACKUP
        if test x$have_png != xyes; then
            LIBPNG_CFLAGS=
            LIBPNG_LIBS=
            LIBPNG_PKG_NAME=
            if test x$with_png != xauto; then
                AC_MSG_ERROR([libpng lacks required reader/writer APIs; see config.log])
            fi
        fi
    fi
    if test x$have_png = xyes; then
        if test x$LIBPNG_PKG_NAME = x; then
            LIBPNG_PKG_NAME=${PNG_LIBNAME}
        fi
        AC_DEFINE(HAVE_LIBPNG, 1, [whether libpng is available])
        loaders="${loaders} png"
        if test x$host_os != xemscripten; then
            REQUIRES_PRIVATE="$REQUIRES_PRIVATE ${LIBPNG_PKG_NAME}"
        fi
        LIBS_PRIVATE="$LIBS_PRIVATE $LIBPNG_LIBS"
        AC_MSG_NOTICE([libpng cflags is ${LIBPNG_CFLAGS}])
        AC_MSG_NOTICE([libpng libs is ${LIBPNG_LIBS}])
    else
        if test x$with_png != xauto; then
            AC_MSG_ERROR([unable to find libpng])
        fi
        AC_MSG_NOTICE([libpng is not available])
    fi
fi
AC_SUBST(LIBPNG_CFLAGS)
AC_SUBST(LIBPNG_LIBS)

if test x$with_tiff != xno; then
    if test x$host_os = xemscripten -a x$with_tiff != xno; then
        dnl Validate Emscripten codec flag support before enabling tiff.
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        CFLAGS="$CFLAGS -sUSE_LIBTIFF=1"
        LDFLAGS="$LDFLAGS -sUSE_LIBTIFF=1"
        AC_MSG_CHECKING([whether emscripten accepts -sUSE_LIBTIFF=1])
        AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                       [sixel_emscripten_use_libtiff=yes],
                       [sixel_emscripten_use_libtiff=no])
        AC_MSG_RESULT([$sixel_emscripten_use_libtiff])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$sixel_emscripten_use_libtiff = xyes; then
            have_tiff=yes
            LIBTIFF_CFLAGS="-sUSE_LIBTIFF=1"
            LIBTIFF_LIBS="-sUSE_LIBTIFF=1"
            LIBTIFF_PKG_NAME=libtiff-4
        elif test x$with_tiff = xyes; then
            AC_MSG_ERROR([-sUSE_LIBTIFF=1 is not supported by this emscripten])
        fi
    fi
    if test x$build = x$host -o x$using_cl = xyes; then
        AC_MSG_NOTICE([checking for tiff])
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        if test x$with_tiff != xyes -a x$with_tiff != xauto; then
            if test ! -d "$with_tiff"; then
                AC_MSG_ERROR(["${with_tiff}" is not directory])
            fi
            ADDED_CFLAGS="-I${with_tiff}/include"
            ADDED_LIBS="-L${with_tiff}/lib -ltiff"
        else
            if test x${prefix} != x -a x${prefix} != xNONE; then
                ADDED_CFLAGS="-I${prefix}/include"
                ADDED_LIBS="-L${prefix}/lib -ltiff"
            else
                ADDED_CFLAGS="-I/usr/local/include"
                ADDED_LIBS="-L/usr/local/lib -ltiff"
            fi
        fi
        CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
        LDFLAGS="${LDFLAGS} ${ADDED_LIBS}"
        AC_CHECK_HEADER([tiffio.h],
                        [AC_CHECK_LIB([tiff],
                                      [TIFFOpen],
                                      [have_tiff=yes
                                       LIBTIFF_CFLAGS=$ADDED_CFLAGS
                                       LIBTIFF_LIBS=$ADDED_LIBS],
                                      [have_tiff=no])],
                        [have_tiff=no])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$have_tiff != xyes -a ! -d "$with_tiff"; then
            if test x${PKG_CONFIG} != x; then
                PKG_CHECK_MODULES(LIBTIFF,
                                  [libtiff-4],
                                  [dnl Metadata may describe a different CRT or
                                   dnl compiler (e.g. MSYS libraries with cl).
                                   CFLAGS="$CFLAGS $LIBTIFF_CFLAGS"
                                   LIBS_BACKUP=$LIBS
                                   LIBS="$LIBTIFF_LIBS $LIBS"
                                   AC_LINK_IFELSE([AC_LANG_PROGRAM(
                                       [[#include <tiffio.h>]],
                                       [[TIFF *t = TIFFOpen("", "r");
                                         if (t) TIFFClose(t);]])],
                                       [have_tiff=yes
                                        LIBTIFF_PKG_NAME=libtiff-4],
                                       [have_tiff=no
                                        LIBTIFF_CFLAGS=
                                        LIBTIFF_LIBS=])
                                   CFLAGS=$CFLAGS_BACKUP
                                   LIBS=$LIBS_BACKUP],
                                  [have_tiff=no])
            fi
        fi
    fi
    if test x$have_tiff = xyes; then
        AC_DEFINE(HAVE_LIBTIFF, 1, [whether libtiff is available])
        loaders="${loaders} tiff"
        dnl Emscripten ports are link flags, not installed pkg-config modules.
        if test x$host_os != xemscripten; then
            if test x$LIBTIFF_PKG_NAME != x; then
                REQUIRES_PRIVATE="$REQUIRES_PRIVATE $LIBTIFF_PKG_NAME"
            else
                REQUIRES_PRIVATE="$REQUIRES_PRIVATE libtiff-4"
            fi
        fi
        LIBS_PRIVATE="$LIBS_PRIVATE $LIBTIFF_LIBS"
        AC_MSG_NOTICE([libtiff cflags is ${LIBTIFF_CFLAGS}])
        AC_MSG_NOTICE([libtiff libs is ${LIBTIFF_LIBS}])
    else
        if test x$with_tiff != xauto; then
            AC_MSG_ERROR([unable to find libtiff])
        fi
        AC_MSG_NOTICE([libtiff is not available])
    fi
fi
AC_SUBST(LIBTIFF_CFLAGS)
AC_SUBST(LIBTIFF_LIBS)

if test x$with_lcms2 != xno; then
    if test x$build = x$host -o x$using_cl = xyes; then
        AC_MSG_NOTICE([checking for lcms2])
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        if test x$with_lcms2 != xyes -a x$with_lcms2 != xauto; then
            if test ! -d "$with_lcms2"; then
                AC_MSG_ERROR(["${with_lcms2}" is not directory])
            fi
            ADDED_CFLAGS="-I${with_lcms2}/include"
            ADDED_LIBS="-L${with_lcms2}/lib -llcms2"
        else
            if test x${prefix} != x -a x${prefix} != xNONE; then
                ADDED_CFLAGS="-I${prefix}/include"
                ADDED_LIBS="-L${prefix}/lib -llcms2"
            else
                ADDED_CFLAGS="-I/usr/local/include"
                ADDED_LIBS="-L/usr/local/lib -llcms2"
            fi
        fi
        CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
        LDFLAGS="${LDFLAGS} ${ADDED_LIBS}"
        AC_CHECK_HEADER([lcms2.h],
                        [AC_CHECK_LIB([lcms2],
                                      [cmsCreate_sRGBProfile],
                                      [have_lcms2=yes
                                       LCMS2_CFLAGS=$ADDED_CFLAGS
                                       LCMS2_LIBS=$ADDED_LIBS],
                                      [have_lcms2=no])],
                        [have_lcms2=no])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$have_lcms2 != xyes -a ! -d "$with_lcms2"; then
            if test x${PKG_CONFIG} != x; then
                PKG_CHECK_MODULES([LCMS2],
                                  [lcms2],
                                  [have_lcms2=yes],
                                  [have_lcms2=no])
            fi
        fi
    fi
    if test x$have_lcms2 = xyes; then
        AC_DEFINE([HAVE_LCMS2], [1], [whether lcms2 is available])
        REQUIRES_PRIVATE="$REQUIRES_PRIVATE lcms2"
        LIBS_PRIVATE="$LIBS_PRIVATE $LCMS2_LIBS"
        AC_MSG_NOTICE([lcms2 cflags is ${LCMS2_CFLAGS}])
        AC_MSG_NOTICE([lcms2 libs is ${LCMS2_LIBS}])
    else
        if test x$with_lcms2 != xauto; then
            AC_MSG_ERROR([unable to find lcms2])
        fi
        AC_MSG_NOTICE([lcms2 is not available])
    fi
fi
AC_SUBST(LCMS2_CFLAGS)
AC_SUBST(LCMS2_LIBS)

if test x$with_webp != xno; then
    if test x$host_os = xemscripten -a x$with_webp != xno; then
        dnl Validate Emscripten codec flag support before enabling webp.
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        CFLAGS="$CFLAGS -sUSE_LIBWEBP=1"
        LDFLAGS="$LDFLAGS -sUSE_LIBWEBP=1"
        AC_MSG_CHECKING([whether emscripten accepts -sUSE_LIBWEBP=1])
        AC_LINK_IFELSE([AC_LANG_PROGRAM([], [])],
                       [sixel_emscripten_use_libwebp=yes],
                       [sixel_emscripten_use_libwebp=no])
        AC_MSG_RESULT([$sixel_emscripten_use_libwebp])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$sixel_emscripten_use_libwebp = xyes; then
            have_webp=yes
            LIBWEBP_CFLAGS="-sUSE_LIBWEBP=1"
            LIBWEBP_LIBS="-sUSE_LIBWEBP=1"
            LIBWEBP_PKG_NAME=libwebp
        elif test x$with_webp = xyes; then
            AC_MSG_ERROR([-sUSE_LIBWEBP=1 is not supported by this emscripten])
        fi
    fi
    if test x$build = x$host -o x$using_cl = xyes; then
        AC_MSG_NOTICE([checking for webp])
        CFLAGS_BACKUP=$CFLAGS
        LDFLAGS_BACKUP=$LDFLAGS
        if test x$with_webp != xyes -a x$with_webp != xauto; then
            if test ! -d "$with_webp"; then
                AC_MSG_ERROR(["${with_webp}" is not directory])
            fi
            ADDED_CFLAGS="-I${with_webp}/include"
            ADDED_LIBS="-L${with_webp}/lib -lwebp -lwebpdemux"
        else
            if test x${prefix} != x -a x${prefix} != xNONE; then
                ADDED_CFLAGS="-I${prefix}/include"
                ADDED_LIBS="-L${prefix}/lib -lwebp -lwebpdemux"
            else
                ADDED_CFLAGS="-I/usr/local/include"
                ADDED_LIBS="-L/usr/local/lib -lwebp -lwebpdemux"
            fi
        fi
        CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
        LDFLAGS="${LDFLAGS} ${ADDED_LIBS}"
        AC_CHECK_HEADER([webp/decode.h],
                        [AC_CHECK_HEADER([webp/demux.h],
                                         [AC_CHECK_LIB([webp],
                                                       [WebPGetInfo],
                                                       [AC_CHECK_LIB([webpdemux],
                                                                     [WebPAnimDecoderGetInfo],
                                                                     [have_webp=yes
                                                                      LIBWEBP_CFLAGS=$ADDED_CFLAGS
                                                                      LIBWEBP_LIBS=$ADDED_LIBS],
                                                                     [have_webp=no])],
                                                       [have_webp=no])],
                                         [have_webp=no])],
                        [have_webp=no])
        CFLAGS=$CFLAGS_BACKUP
        LDFLAGS=$LDFLAGS_BACKUP
        if test x$have_webp != xyes -a ! -d "$with_webp"; then
            if test x${PKG_CONFIG} != x; then
                PKG_CHECK_MODULES(LIBWEBP,
                                  [libwebp libwebpdemux],
                                  [have_webp=yes
                                   LIBWEBP_PKG_NAME="libwebp libwebpdemux"],
                                  [have_webp=no])
            fi
        fi
    fi
    if test x$have_webp = xyes; then
        AC_DEFINE(HAVE_WEBP, 1, [whether libwebp is available])
        loaders="${loaders} webp"
        dnl Emscripten ports are link flags, not installed pkg-config modules.
        if test x$host_os != xemscripten; then
            if test "x$LIBWEBP_PKG_NAME" != x; then
                REQUIRES_PRIVATE="$REQUIRES_PRIVATE $LIBWEBP_PKG_NAME"
            else
                REQUIRES_PRIVATE="$REQUIRES_PRIVATE libwebp libwebpdemux"
            fi
        fi
        LIBS_PRIVATE="$LIBS_PRIVATE $LIBWEBP_LIBS"
        AC_MSG_NOTICE([libwebp cflags is ${LIBWEBP_CFLAGS}])
        AC_MSG_NOTICE([libwebp libs is ${LIBWEBP_LIBS}])
    else
        if test x$with_webp != xauto; then
            AC_MSG_ERROR([unable to find libwebp])
        fi
        AC_MSG_NOTICE([libwebp is not available])
    fi
fi
AC_SUBST(LIBWEBP_CFLAGS)
AC_SUBST(LIBWEBP_LIBS)


if test x$with_librsvg != xno; then
    AC_MSG_NOTICE([checking for librsvg + cairo])
    if test x${PKG_CONFIG} != x; then
        PKG_CHECK_MODULES([LIBRSVG],
                          [librsvg-2.0 >= 2.46 cairo],
                          [have_librsvg=yes],
                          [have_librsvg=no])
    else
        have_librsvg=no
    fi

    if test x$have_librsvg = xyes; then
        AC_DEFINE([HAVE_LIBRSVG], [1],
                  [whether librsvg and cairo are available])
        loaders="${loaders} librsvg"
        REQUIRES_PRIVATE="$REQUIRES_PRIVATE librsvg-2.0 cairo"
        LIBS_PRIVATE="$LIBS_PRIVATE $LIBRSVG_LIBS"
        AC_MSG_NOTICE([librsvg cflags is ${LIBRSVG_CFLAGS}])
        AC_MSG_NOTICE([librsvg libs is ${LIBRSVG_LIBS}])
    else
        if test x$with_librsvg != xauto; then
            AC_MSG_ERROR([unable to find librsvg and cairo])
        fi
        AC_MSG_NOTICE([librsvg is not available])
    fi
fi
AC_SUBST(LIBRSVG_CFLAGS)
AC_SUBST(LIBRSVG_LIBS)

if test x$with_winpthread != xno && test "x$using_cl" != "xyes"; then
    if test x$build = x$host; then
        AC_MSG_NOTICE([checking for winpthread])
        AC_SEARCH_LIBS([nanosleep],
                       [winpthread],
                       [AC_DEFINE([HAVE_NANOSLEEP],
                                  [1],
                                  [Define if nanosleep exists])
                        AC_DEFINE([HAVE_CLOCK],
                                  [1],
                                  [Define if clock exists])
                        AC_DEFINE([WITH_WINPTHREAD],
                                  [1],
                                  [Define if libwinpthread is available])
                        have_winpthread=yes
                       ],
                       [have_winpthread=yes])
        AS_IF([test "x$have_winpthread" = "xyes"],
              [AC_MSG_NOTICE([libpng cflags is ${LIBPNG_CFLAGS}])
               AC_MSG_NOTICE([libpng libs is ${LIBPNG_LIBS}])],
              [AC_MSG_NOTICE([libpng libs is not available])])
    fi
fi

if test x$with_wic != xno; then
    case "$host_os" in
    mingw* | cygwin* | msys* | msvc*)
        AC_MSG_NOTICE([checking for Windows Imaging Component (WIC)])
        sixel_wic_save_CFLAGS="$CFLAGS"
        sixel_wic_save_LIBS="$LIBS"
        if test x$with_wic != xyes -a x$with_wic != xauto; then
            if test ! -d "$with_wic"; then
                AC_MSG_ERROR(["${with_wic}" is not directory])
            fi
            if test "x${using_cl}" = xyes; then
                if test "x${using_clangcl}" = xyes; then
                    ADDED_CFLAGS="-I${with_wic}/include"
                    ADDED_LIBS="-L${with_wic}/lib -lole32 -lwindowscodecs"
                else
                    ADDED_CFLAGS="-I${with_wic}\\include"
                    ADDED_LIBS="-LIBPATH:${with_wic}/lib windowscodecs.lib \
ole32.lib shlwapi.lib uuid.lib"
                fi
            else
                ADDED_CFLAGS="-I${with_wic}/include"
                ADDED_LIBS="-L${with_wic}/lib -lole32 -lwindowscodecs"
            fi
        else
            if test x${prefix} != x -a x${prefix} != xNONE; then
                if test "x${using_cl}" = xyes; then
                    if test "x${using_clangcl}" = xyes; then
                        ADDED_CFLAGS="-I${prefix}/include"
                        ADDED_LIBS="-L${prefix}/lib -lole32 -lwindowscodecs"
                    else
                        ADDED_CFLAGS=
                        ADDED_LIBS="windowscodecs.lib ole32.lib shlwapi.lib \
uuid.lib"
                    fi
                else
                    ADDED_CFLAGS="-I${prefix}/include"
                    ADDED_LIBS="-L${prefix}/lib -lole32 -lwindowscodecs"
                fi
            else
                if test "x${using_cl}" = xyes; then
                    if test "x${using_clangcl}" = xyes; then
                        ADDED_CFLAGS="-I/usr/local/include"
                        ADDED_LIBS="-L/usr/local/lib -lole32 -lwindowscodecs"
                    else
                        ADDED_CFLAGS=
                        ADDED_LIBS="windowscodecs.lib ole32.lib shlwapi.lib \
uuid.lib"
                    fi
                else
                    ADDED_CFLAGS="-I/usr/local/include"
                    ADDED_LIBS="-L/usr/local/lib -lole32 -lwindowscodecs"
                fi
            fi
        fi
        CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
        LIBS="${LIBS} ${ADDED_LIBS}"
        have_wic=yes
        if test "x${using_cl}" = xyes -a "x${using_clangcl}" != xyes; then
            AC_LINK_IFELSE(
                [AC_LANG_PROGRAM([[#include <windows.h>
 #include <wincodec.h>
                ]], [[
                  IWICImagingFactory *factory;

                  factory = NULL;
                  if (FAILED(CoInitialize(NULL))) {
                      return 1;
                  }
                  if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory,
                                              NULL,
                                              CLSCTX_INPROC_SERVER,
                                              &IID_IWICImagingFactory,
                                              (LPVOID *)&factory))) {
                      CoUninitialize();
                      return 1;
                  }
                  if (factory != NULL) {
                      IWICImagingFactory_Release(factory);
                  }
                  CoUninitialize();
                  return 0;
                ]])],
                [],
                [have_wic=no])
        else
            AC_CHECK_HEADERS_PARALLEL([windows.h wincodec.h],
                             [AC_CHECK_LIB([ole32],
                                           [main],
                                           [],
                                           [have_wic=no])
                              AC_CHECK_LIB([windowscodecs],
                                           [main],
                                           [],
                                           [have_wic=no])],
                             [have_wic=no])
        fi
        AS_IF([test "x$have_wic" = "xyes"],
              [AC_DEFINE([HAVE_WIC],
                         [1],
                         [whether Windows Imaging Component (WIC) is available])
               loaders="${loaders} wic"
               LIBS_PRIVATE="$LIBS_PRIVATE $WIC_LIBS"
               WIC_CFLAGS=$ADDED_CFLAGS
               WIC_LIBS=$ADDED_LIBS
               AC_MSG_NOTICE([WIC cflags is ${WIC_CFLAGS}])
               AC_MSG_NOTICE([WIC libs is ${WIC_LIBS}])],
              [AC_MSG_NOTICE([WIC is not available])])
        # Restore only in the branch that saved these values. Other hosts
        # must retain their math libraries and compiler feature settings.
        CFLAGS=$sixel_wic_save_CFLAGS
        LIBS=$sixel_wic_save_LIBS
        ;;
    *)
        have_wic=no
        ;;
    esac
fi
AC_SUBST(WIC_CFLAGS)
AC_SUBST(WIC_LIBS)

AC_SUBST(REQUIRES_PRIVATE)
AC_SUBST(LIBS_PRIVATE)

if test "x${enable_simd}" = xno; then
    message_simd=no
else
    case "${host_os}" in
    emscripten*)
        if test x$ac_cv_header_emmintrin_h = xyes; then
            AC_MSG_CHECKING([whether the compiler supports -msimd128 and
                             <emmintrin.h>])
            saved_CFLAGS="$CFLAGS"
            simd_flag="-msimd128"
            CFLAGS="$CFLAGS $simd_flag"
            AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[
                                #include <emmintrin.h>
                              ]], [[
                                __m128i a = _mm_setzero_si128();
                                (void)a;
                                return 0;
                              ]])],
                              [have_sse2=yes],
                              [have_sse2=no])
            CFLAGS="$saved_CFLAGS"
            AC_MSG_RESULT([$have_sse2])
            if test "x$have_sse2" = xyes; then
                AM_CFLAGS="$AM_CFLAGS $simd_flag"
            fi
        fi
        ;;
    *)
    # The triplet names the build machine when CFLAGS select another ABI,
    # such as -m32 on an x86-64 host. Probe the compiler's real target so
    # a 32-bit x86 build receives the SSE2 flag its intrinsics require.
    sixel_simd_cpu=${host_cpu}
    case "${host_cpu}" in
    x86_64|amd64)
        AC_MSG_CHECKING([whether the compiler targets x86-64])
        AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[
#if !defined(__x86_64__) && !defined(_M_X64)
# error the compiler targets 32-bit x86
#endif
                          ]], [[]])],
                          [sixel_x86_64_target=yes],
                          [sixel_x86_64_target=no])
        AC_MSG_RESULT([$sixel_x86_64_target])
        if test "x$sixel_x86_64_target" != xyes; then
            sixel_simd_cpu=i686
        fi
        ;;
    esac
    case "${sixel_simd_cpu}" in
    x86_64|amd64)
        have_sse2=yes
        ;;

    i*86)
        # Some x86 compilers reject emmintrin.h unless SSE2 is enabled.
        AC_MSG_CHECKING([whether the compiler supports SSE2 flags and
                         <emmintrin.h>])
        saved_CFLAGS="$CFLAGS"
        if test "x$using_cl" = xyes; then
            simd_flag="-arch:SSE2"
        else
            simd_flag="-msse2"
        fi
        CFLAGS="$CFLAGS $simd_flag"
        AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[
                            #include <emmintrin.h>
                          ]], [[
                            __m128i a = _mm_setzero_si128();
                            (void)a;
                            return 0;
                          ]])],
                          [have_sse2=yes],
                          [have_sse2=no])
        CFLAGS="$saved_CFLAGS"
        AC_MSG_RESULT([$have_sse2])
        if test "x$have_sse2" = xyes; then
            AM_CFLAGS="$AM_CFLAGS $simd_flag"
            AC_DEFINE([HAVE_EMMINTRIN_H], [1],
                      [Define to 1 if you have the <emmintrin.h> header file.])
        fi
        ;;

    aarch64|arm64)
        if test x$ac_cv_header_arm_neon_h = xyes; then
            AC_MSG_CHECKING([whether the compiler supports <arm_neon.h> NEON types])
            AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[
                                #include <arm_neon.h>
                              ]], [[
                                int32x4_t v = vdupq_n_s32(0);
                                (void) v;
                                return 0;
                              ]])],
                              [have_neon=yes],
                              [have_neon=no])
            AC_MSG_RESULT([$have_neon])
        fi
        if test "x$have_neon" = xyes; then
            AC_MSG_CHECKING([whether the compiler supports AArch64 NEON intrinsics])
            AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[
                                #include <arm_neon.h>
                              ]], [[
                                float64x2_t d = vdupq_n_f64(1.0);
                                uint64x2_t m = vcltq_f64(d, d);
                                int32_t low = vminvq_s32(vdupq_n_s32(0));
                                uint32_t sum = vaddvq_u32(vdupq_n_u32(1));
                                (void)m;
                                return (int)(low + (int32_t)sum);
                              ]])],
                              [have_neon_a64=yes],
                              [have_neon_a64=no])
            AC_MSG_RESULT([$have_neon_a64])
        fi
        ;;

    arm*|aarch32)
        if test x$ac_cv_header_arm_neon_h = xyes; then
            AC_MSG_CHECKING([whether the compiler supports -mfpu=neon and <arm_neon.h>])
            saved_CFLAGS="$CFLAGS"
            CFLAGS="$CFLAGS -mfpu=neon"
            AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[
                                #include <arm_neon.h>
                              ]], [[
                                int32x4_t v = vdupq_n_s32(0);
                                (void) v;
                                return 0;
                              ]])],
                              [have_neon=yes],
                              [have_neon=no])
            CFLAGS="$saved_CFLAGS"
            AC_MSG_RESULT([$have_neon])
            if test "x$have_neon" = xyes; then
                AM_CFLAGS="$AM_CFLAGS -mfpu=neon"
            fi
        fi
        ;;

    *)
        ;;

    esac
    ;;
    esac
fi

if test "x$have_sse2" = xyes; then
    AC_DEFINE([HAVE_SSE2], [1], [Define if SSE2 is available])
    message_simd=sse2
    AS_IF([test "x$sixel_cv_avx2_kernels" = xattribute ||
           test "x$sixel_cv_avx2_kernels" = xplain], [
        # Match Automake's ordering for target and floating-point options.
        sixel_saved_cflags="$CFLAGS"
        sixel_saved_cppflags="$CPPFLAGS"
        CFLAGS="$AM_CFLAGS $CPPFLAGS $CFLAGS"
        CPPFLAGS=
        AC_MSG_CHECKING([whether scalar double expressions use binary64])
        AC_COMPILE_IFELSE([AC_LANG_SOURCE([[
#include <float.h>
#if !defined(FLT_EVAL_METHOD) || \
    (FLT_EVAL_METHOD != 0 && FLT_EVAL_METHOD != 1) || \
    FLT_RADIX != 2 || DBL_MANT_DIG != 53 || defined(__FAST_MATH__)
#error Scalar expressions may not follow binary64 arithmetic
#endif
int main(void) { return 0; }
]])], [sixel_double_eval_no_excess=yes], [sixel_double_eval_no_excess=no])
        AC_MSG_RESULT([$sixel_double_eval_no_excess])
        AS_IF([test "x$sixel_double_eval_no_excess" = xyes], [
            AC_DEFINE([HAVE_DOUBLE_EVAL_NO_EXCESS], [1],
                      [Define if scalar double expressions use binary64])
        ])
        CFLAGS="$sixel_saved_cflags"
        CPPFLAGS="$sixel_saved_cppflags"
    ])
fi
if test "x$have_neon" = xyes; then
    AC_DEFINE([HAVE_NEON], [1], [Define if NEON is available])
    message_simd=neon
fi
if test "x$have_neon_a64" = xyes; then
    AC_DEFINE([HAVE_NEON_A64], [1],
              [Define if AArch64 NEON intrinsics are available])
    AC_CACHE_CHECK([for DotProd intrinsics in the compiler target],
        [sixel_cv_neon_dotprod], [
        AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[
#include <arm_neon.h>
#ifndef __ARM_FEATURE_DOTPROD
#error DotProd is not a baseline instruction
#endif
        ]], [[
            uint8x16_t v = vdupq_n_u8(1);
            return (int)vgetq_lane_u32(vdotq_u32(vdupq_n_u32(0), v, v), 0);
        ]])], [sixel_cv_neon_dotprod=yes], [sixel_cv_neon_dotprod=no])
    ])
    have_neon_dotprod=$sixel_cv_neon_dotprod
    case "${host_os}" in
    darwin*)
        if test "x$sixel_cv_neon_dotprod" != xyes; then
            AC_CACHE_CHECK([for Darwin DotProd runtime dispatch],
                [sixel_cv_neon_dotprod_darwin_dispatch], [
                AC_LINK_IFELSE([AC_LANG_PROGRAM([[
#include <arm_neon.h>
#include <sys/sysctl.h>
__attribute__((target("dotprod")))
static uint32x4_t sixel_probe_dotprod(uint8x16_t v)
{
    return vdotq_u32(vdupq_n_u32(0), v, v);
}
                ]], [[
                    int feature = 0;
                    size_t size = sizeof(feature);
                    if (sysctlbyname("hw.optional.arm.FEAT_DotProd",
                                     &feature, &size, 0, 0) != 0)
                        return 0;
                    return (int)vgetq_lane_u32(
                        sixel_probe_dotprod(vdupq_n_u8((uint8_t)feature)), 0);
                ]])], [sixel_cv_neon_dotprod_darwin_dispatch=yes],
                      [sixel_cv_neon_dotprod_darwin_dispatch=no])
            ])
            if test "x$sixel_cv_neon_dotprod_darwin_dispatch" = xyes; then
                AC_DEFINE([HAVE_NEON_DOTPROD_DARWIN_DISPATCH], [1],
                          [Define if Darwin DotProd runtime dispatch works])
                have_neon_dotprod=yes
            fi
        fi
        ;;
    esac
    if test "x$have_neon_dotprod" = xyes; then
        AC_DEFINE([HAVE_NEON_DOTPROD], [1],
                  [Define if AArch64 NEON DotProd intrinsics are available])
    fi
    AC_CACHE_CHECK([for I8MM intrinsics in the compiler target],
        [sixel_cv_neon_i8mm], [
        AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[
#include <arm_neon.h>
#ifndef __ARM_FEATURE_MATMUL_INT8
#error I8MM is not a baseline instruction
#endif
        ]], [[
            uint8x16_t v = vdupq_n_u8(1);
            return (int)vgetq_lane_u32(vmmlaq_u32(vdupq_n_u32(0), v, v), 0);
        ]])], [sixel_cv_neon_i8mm=yes], [sixel_cv_neon_i8mm=no])
    ])
    have_neon_i8mm=$sixel_cv_neon_i8mm
    case "${host_os}" in
    darwin*)
        if test "x$sixel_cv_neon_i8mm" != xyes; then
            AC_CACHE_CHECK([for Darwin I8MM runtime dispatch],
                [sixel_cv_neon_i8mm_darwin_dispatch], [
                AC_LINK_IFELSE([AC_LANG_PROGRAM([[
#include <arm_neon.h>
#include <sys/sysctl.h>
__attribute__((target("i8mm")))
static uint32x4_t sixel_probe_i8mm(uint8x16_t v)
{
    return vmmlaq_u32(vdupq_n_u32(0), v, v);
}
                ]], [[
                    int feature = 0;
                    size_t size = sizeof(feature);
                    if (sysctlbyname("hw.optional.arm.FEAT_I8MM",
                                     &feature, &size, 0, 0) != 0)
                        return 0;
                    return (int)vgetq_lane_u32(
                        sixel_probe_i8mm(vdupq_n_u8((uint8_t)feature)), 0);
                ]])], [sixel_cv_neon_i8mm_darwin_dispatch=yes],
                      [sixel_cv_neon_i8mm_darwin_dispatch=no])
            ])
            if test "x$sixel_cv_neon_i8mm_darwin_dispatch" = xyes; then
                AC_DEFINE([HAVE_NEON_I8MM_DARWIN_DISPATCH], [1],
                          [Define if Darwin I8MM runtime dispatch works])
                have_neon_i8mm=yes
            fi
        fi
        ;;
    esac
    if test "x$have_neon_i8mm" = xyes; then
        AC_DEFINE([HAVE_NEON_I8MM], [1],
                  [Define if AArch64 NEON I8MM intrinsics are available])
    fi
fi

AC_MSG_CHECKING([for getpid declared in unistd.h])
AC_LINK_IFELSE([AC_LANG_PROGRAM([[
#include <sys/types.h>
#include <unistd.h>
]], [[
    pid_t (*current_pid)(void) = getpid;
    return current_pid() == (pid_t)-1;
]])], [
    AC_MSG_RESULT([yes])
    AC_DEFINE([HAVE_GETPID], [1], [Define if unistd.h declares getpid])
], [AC_MSG_RESULT([no])])

if test "x$enable_xsave_probe" = xno; then
    message_xsave_probe=disabled
elif test "x$have_xgetbv_intrin" = xyes; then
    message_xsave_probe=yes
else
    message_xsave_probe=no
fi

if test "x$enable_simd" = xyes; then
    if test "x$have_sse2" != xyes && test "x$have_neon" != xyes; then
        AC_MSG_ERROR([SIMD header is not found])
    fi
fi

have_wiccodec=no
if test "x${enable_wiccodec}" = xno; then
    message_wiccodec=no
else
    case "${host_os}" in
      mingw* | msvc*)
        message_wiccodec=yes
        have_wiccodec=yes
        if test x${have_wic} = xyes; then
            if test "x${using_cl}" = xyes; then
                WICCODEC_CFLAGS="$WIC_CFLAGS"
                WICCODEC_LIBS="$WIC_LIBS -ladvapi32 -luser32 -loleaut32 \
                    -lgdi32"
            else
                WICCODEC_CFLAGS="$WIC_CFLAGS"
                # MinGW's uuid archive contains static GUID definitions, not
                # DLL imports. Bypass libtool's import-library check so it
                # does not silently replace the codec DLL with a static module.
                WICCODEC_LIBS="$WIC_LIBS -loleaut32 -lgdi32 -Wl,-luuid"
            fi
            AC_CHECK_HEADER([wincodecsdk.h],
                            [],
                            [message_wiccodec=no
                             have_wiccodec=no])
        else
            AC_MSG_NOTICE([checking for Windows Imaging Component (WIC)])
            CFLAGS_BACKUP="$CFLAGS"
            LIBS_BACKUP="$LIBS"
            if test x${prefix} != x -a x${prefix} != xNONE; then
                if test "x${using_cl}" = xyes; then
                    ADDED_CFLAGS=
                    ADDED_LIBS="-lole32 -lwindowscodecs -ladvapi32 -luser32 \
                        -loleaut32 -lgdi32"
                else
                    ADDED_CFLAGS="-I${prefix}/include"
                    ADDED_LIBS="-L${prefix}/lib -lole32 -lwindowscodecs \
                        -loleaut32 -lgdi32 -Wl,-luuid"
                fi
            else
                if test "x${using_cl}" = xyes; then
                    ADDED_CFLAGS=
                    ADDED_LIBS="-lole32 -lwindowscodecs -ladvapi32 -luser32 \
                        -loleaut32 -lgdi32"
                else
                    ADDED_CFLAGS="-I/usr/local/include"
                    ADDED_LIBS="-L/usr/local/lib -lole32 -lwindowscodecs \
                        -loleaut32 -lgdi32 -Wl,-luuid"
                fi
            fi
            CFLAGS="${CFLAGS} ${ADDED_CFLAGS}"
            LIBS="${LIBS} ${ADDED_LIBS}"
            AC_CHECK_HEADERS_PARALLEL([windows.h wincodec.h wincodecsdk.h],
                             [AC_CHECK_LIB([ole32],
                                           [main],
                                           [],
                                           [message_wiccodec=no
                                            have_wiccodec=no])
                              AC_CHECK_LIB([windowscodecs],
                                           [main],
                                           [],
                                           [message_wiccodec=no
                                            have_wiccodec=no])],
                             [message_wiccodec=no
                              have_wiccodec=no])
            WICCODEC_CFLAGS="$ADDED_CFLAGS"
            WICCODEC_LIBS="$ADDED_LIBS"
            CFLAGS=$CFLAGS_BACKUP
            LIBS=$LIBS_BACKUP
        fi
        if test "x${have_wiccodec}" = xyes; then
            AC_DEFINE([HAVE_WICCODEC], [1],  [define 1 if wic codec support is enabled])
        fi
        ;;
      *)
        if test "x${enable_wiccodec}" = xyes; then
            AC_MSG_ERROR([--enable-wiccodec is available only for native Windows targets])
        fi
        message_wiccodec=no
        have_wiccodec=no
        ;;
    esac
fi
if test "x${enable_wiccodec}" = xyes -a "x${have_wiccodec}" != xyes; then
    AC_MSG_ERROR([required WIC headers or libraries are not available])
fi
# MSI authoring uses only Windows components. Unix cross builds produce the
# DLL; run wic/installer.ps1 on Windows to finish the distribution package.
have_wic_msi=no
WICCODEC_LDFLAGS=
if test "x$have_wiccodec" = xyes; then
    case "$build_os" in
      mingw*|msys*|cygwin*|msvc*)
        AC_PATH_PROG([WIC_POWERSHELL], [powershell.exe])
        if test -z "$WIC_POWERSHELL"; then
            AC_MSG_ERROR([Windows PowerShell (powershell.exe) is required to generate the WIC MSI])
        fi
        "$WIC_POWERSHELL" -NoProfile -NonInteractive -Command \
            'try { $null = New-Object -ComObject WindowsInstaller.Installer; $null = Get-Command makecab.exe -ErrorAction Stop; exit 0 } catch { exit 1 }' ||
            AC_MSG_ERROR([Windows Installer automation and makecab.exe must be available])
        have_wic_msi=yes
        ;;
      *)
        AC_MSG_NOTICE([WIC cross build: DLL only; run wic/installer.ps1 on Windows to generate the MSI])
        ;;
    esac
    if test "x$enable_shared" = xno; then
        AC_MSG_ERROR([WIC codec requires shared library support])
    fi
    # The codec is loaded by Explorer, outside the build toolchain's PATH.
    if test "x$using_cl" = xyes; then
        WICCODEC_CFLAGS="$WICCODEC_CFLAGS /MT"
    elif test "x$GCC" = xyes; then
        WICCODEC_LDFLAGS="-static-libgcc -Wl,-Bstatic"
    fi
fi
AC_SUBST(WICCODEC_CFLAGS)
AC_SUBST(WICCODEC_LIBS)
AC_SUBST(WICCODEC_LDFLAGS)
AM_CONDITIONAL([HAVE_WIC_MSI], [test x$have_wic_msi = xyes])

if test x$enable_register_dll = xyes; then
    if test "x${have_wiccodec}" != xyes; then
        AC_MSG_ERROR([--enable-register-dll requires WIC codec support])
    fi
    AC_MSG_WARN([--enable-register-dll is obsolete; the WIC installer always handles registration])
fi

have_python=no
if test x$enable_python != xno; then
    AM_PATH_PYTHON([3.0], [have_python=yes], [have_python=no])
    if test x$enable_python = xyes -a x$have_python = xno; then
        AC_MSG_ERROR([python is not available])
    fi
fi
if test x$enable_python != xno; then
    AC_MSG_CHECKING([for Python build module])
    if $PYTHON -c "import build" >/dev/null 2>&1; then
        AC_MSG_RESULT([yes])
    else
        AC_MSG_RESULT([no])
        AC_MSG_ERROR([python build module was not found])
    fi
    AC_MSG_CHECKING([for Python venv and ensurepip modules])
    if $PYTHON -c "import importlib.util,sys; missing=any(importlib.util.find_spec(m) is None for m in ('venv','ensurepip')); sys.exit(1 if missing else 0)" >/dev/null 2>&1; then
        AC_MSG_RESULT([yes])
    else
        AC_MSG_RESULT([no])
        AC_MSG_ERROR([python venv/ensurepip modules were not found])
    fi
fi

ENABLE_PYTHON=0
if test x$enable_python != xno; then
    ENABLE_PYTHON=1
fi

AC_SUBST([ENABLE_PYTHON])

if test x$have_python = xyes; then
    message_python="$have_python: libsixel_wheel"
else
    message_python=$have_python
fi

message_ruby=no
RUBY=
RUBY_SITE_LIBDIR=
have_ruby=no
ENABLE_RUBY=0
AS_IF([test "x$enable_ruby" != xno], [
  dnl Find Ruby explicitly first for robust behavior across environments
  AC_PATH_PROG([RUBY], [ruby], [])
  AS_IF([test "x$RUBY" != x], [have_ruby=yes], [have_ruby=no])

  dnl If AX_RUBY_EXT is available and Ruby is found, populate extra flags
  m4_ifdef([AX_RUBY_EXT], [
    AS_IF([test "x$have_ruby" = xyes], [AX_RUBY_EXT])
  ])

    AS_IF([test "x$have_ruby" = xno], [
    AS_IF([test "x$enable_ruby" = xyes], [
      AC_MSG_ERROR([ruby was not found, but --enable-ruby was specified])
    ])
  ], [
    AC_MSG_NOTICE([ruby found: $RUBY])
    AC_MSG_CHECKING([for Ruby Fiddle library])
    if $RUBY -e 'begin; require "fiddle"; exit 0; rescue LoadError; exit 1; end' >/dev/null 2>&1; then
      AC_MSG_RESULT([yes])
    else
      AC_MSG_RESULT([no])
      AS_IF([test "x$enable_ruby" = xyes], [
        AC_MSG_ERROR([ruby standard Fiddle library was not found])
      ], [
        have_ruby=no
      ])
    fi
    AS_IF([test "x$have_ruby" = xyes], [
    dnl Derive Ruby site library directory. Prefer RbConfig query for robustness.
    RUBY_SITE_LIBDIR=`$RUBY -rrbconfig -e 'c = ::RbConfig.const_defined?(:CONFIG) ? ::RbConfig::CONFIG : {}; print( c.fetch(%q{sitelibdir}, nil) || c.fetch(%q{vendorlibdir}, nil) || c.fetch(%q{rubylibdir}, nil) || %q{} )'`
    AC_SUBST([RUBY_SITE_LIBDIR])
    AS_IF([test "x$RUBY_SITE_LIBDIR" != x], [
      message_ruby="yes: ${RUBY_SITE_LIBDIR}"
    ], [
      AS_IF([test "x$enable_ruby" = xyes], [AC_MSG_ERROR([failed to detect Ruby sitelibdir])])
    ])
    ])
    ])
])
AS_IF([test "x$enable_ruby" != xno -a "x$have_ruby" = xyes], [
  ENABLE_RUBY=1
])

message_php=no
PHP=
have_php=no
ENABLE_PHP=0
AS_IF([test "x$enable_php" != xno], [
  AC_PATH_PROG([PHP], [php], [])
  AS_IF([test "x$PHP" != x], [have_php=yes], [have_php=no])
  AS_IF([test "x$have_php" = xno], [
    AS_IF([test "x$enable_php" = xyes], [
      AC_MSG_ERROR([php was not found, but --enable-php was specified])
    ])
  ], [
    AC_MSG_CHECKING([for PHP FFI extension])
    if $PHP -m 2>/dev/null | grep -Eq '^FFI$'; then
      AC_MSG_RESULT([yes])
    else
      AC_MSG_RESULT([no])
      AS_IF([test "x$enable_php" = xyes], [
        AC_MSG_ERROR([PHP FFI extension is required (enable ext-ffi)])
      ], [
        have_php=no
      ])
    fi
  ])
])
AS_IF([test "x$enable_php" != xno -a "x$have_php" = xyes], [
  ENABLE_PHP=1
  message_php="yes: libsixel-php"
])

message_perl=no
PERL=
have_perl=no
ENABLE_PERL=0
AS_IF([test "x$enable_perl" != xno], [
  AC_PATH_PROG([PERL], [perl], [])
  AS_IF([test "x$PERL" != x], [have_perl=yes], [have_perl=no])
  AS_IF([test "x$have_perl" = xno], [
    AS_IF([test "x$enable_perl" = xyes], [
      AC_MSG_ERROR([perl was not found, but --enable-perl was specified])
    ])
  ], [
    AC_MSG_CHECKING([for Perl FFI::Platypus modules])
    perl_ffi_check_output=
    perl_ffi_check_status=1
    perl_ffi_check_output=`$PERL -MFFI::Platypus -MFFI::Platypus::Buffer -MFFI::Platypus::Closure \
        -e 'exit 0' 2>&1`
    perl_ffi_check_status=$?
    if test "x$perl_ffi_check_status" = x0; then
      AC_MSG_RESULT([yes])
      message_perl="yes: perl binding tests"
    else
      AC_MSG_RESULT([no])
      AC_MSG_NOTICE([Perl module probe failed: $PERL])
      AS_IF([test "x$perl_ffi_check_output" != x], [
        AC_MSG_NOTICE([Perl probe output: $perl_ffi_check_output])
      ])
      AS_IF([test "x$enable_perl" = xyes], [
        AC_MSG_ERROR([Perl modules FFI::Platypus, FFI::Platypus::Buffer, and FFI::Platypus::Closure are required])
      ], [
        have_perl=no
      ])
    fi
  ])
])
AS_IF([test "x$enable_perl" != xno -a "x$have_perl" = xyes], [
  ENABLE_PERL=1
])

AC_SUBST([ENABLE_RUBY])
AC_SUBST([ENABLE_PHP])
AC_SUBST([ENABLE_PERL])
AC_SUBST([PERL])
AM_CONDITIONAL([HAVE_RUBY], [test "x$enable_ruby" != xno -a "x$have_ruby" = xyes -a "x$RUBY_SITE_LIBDIR" != x])
AM_CONDITIONAL([HAVE_PHP], [test "x$enable_php" != xno -a "x$have_php" = xyes])

AC_ARG_VAR([BASH], [Path to the Bash shell for converter tests])
AC_PATH_PROG([BASH], [bash], [no])
AS_IF([test "x$BASH" = x -o "x$BASH" = xno], [
  AC_MSG_WARN([bash not found; converter tests will be skipped])
])
AM_CONDITIONAL([HAVE_BASH], [test "x$BASH" != x -a "x$BASH" != xno])

AC_ARG_VAR([SIXEL_TEST_GZIP],
           [gzip command used to expand packaged test fixtures])
AC_PATH_PROGS([SIXEL_TEST_GZIP], [gzip gzip.exe], [])
# Inventory literal tools used by maintained recipes and scripts, including
# optional maintenance/platform helpers. Their feature owners retain the
# existing required/optional policy; discovery alone must not make every
# platform require tools such as codesign or regsvr32. Keep these probe-only
# results out of generated Makefiles. CKSUM below is a required dependency
# whose selected executable is also passed to its build/test consumers.
AC_PATH_PROGS([SIXEL_SCRIPT_ASTYLE], [astyle astyle.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_ASTYLE])
AC_PATH_PROGS([SIXEL_SCRIPT_BASE64], [base64 base64.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_BASE64])
AC_PATH_PROGS([SIXEL_SCRIPT_BASENAME], [basename basename.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_BASENAME])
AC_PATH_PROGS([SIXEL_SCRIPT_BSDTAR], [bsdtar bsdtar.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_BSDTAR])
AC_PATH_PROGS([SIXEL_SCRIPT_CAT], [cat cat.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CAT])
AC_PATH_PROGS([SIXEL_SCRIPT_CHAFA], [chafa chafa.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CHAFA])
AC_PATH_PROGS([SIXEL_SCRIPT_CHMOD], [chmod chmod.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CHMOD])
AC_PATH_PROGS([SIXEL_SCRIPT_CMD_EXE], [cmd.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CMD_EXE])
AC_PATH_PROGS([SIXEL_SCRIPT_CMP], [cmp cmp.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CMP])
AC_PATH_PROGS([SIXEL_SCRIPT_CODESIGN], [codesign codesign.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CODESIGN])
AC_PATH_PROGS([SIXEL_SCRIPT_COMM], [comm comm.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_COMM])
AC_PATH_PROGS([SIXEL_SCRIPT_COSMOAR], [cosmoar cosmoar.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_COSMOAR])
AC_PATH_PROGS([SIXEL_SCRIPT_CURL], [curl curl.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CURL])
AC_PATH_PROGS([SIXEL_SCRIPT_CUT], [cut cut.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CUT])
AC_PATH_PROGS([SIXEL_SCRIPT_CYGPATH], [cygpath cygpath.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CYGPATH])
AC_PATH_PROGS([SIXEL_SCRIPT_DATE], [date date.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_DATE])
AC_PATH_PROGS([SIXEL_SCRIPT_DD], [dd dd.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_DD])
AC_PATH_PROGS([SIXEL_SCRIPT_DIFF], [diff diff.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_DIFF])
AC_PATH_PROGS([SIXEL_SCRIPT_DIRNAME], [dirname dirname.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_DIRNAME])
AC_PATH_PROGS([SIXEL_SCRIPT_DPKG], [dpkg dpkg.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_DPKG])
AC_PATH_PROGS([SIXEL_SCRIPT_EMCONFIGURE], [emconfigure emconfigure.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_EMCONFIGURE])
AC_PATH_PROGS([SIXEL_SCRIPT_FIND], [find find.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_FIND])
AC_PATH_PROGS([SIXEL_SCRIPT_GETCONF], [getconf getconf.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_GETCONF])
AC_PATH_PROGS([SIXEL_SCRIPT_GH], [gh gh.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_GH])
AC_PATH_PROGS([SIXEL_SCRIPT_GIT], [git git.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_GIT])
AC_PATH_PROGS([SIXEL_SCRIPT_GPERF], [gperf gperf.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_GPERF])
AC_PATH_PROGS([SIXEL_SCRIPT_GREP], [grep grep.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_GREP])
AC_PATH_PROGS([SIXEL_SCRIPT_HEAD], [head head.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_HEAD])
AC_PATH_PROGS([SIXEL_SCRIPT_ID], [id id.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_ID])
AC_PATH_PROGS([SIXEL_SCRIPT_INSTALL_NAME_TOOL], [install_name_tool install_name_tool.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_INSTALL_NAME_TOOL])
AC_PATH_PROGS([SIXEL_SCRIPT_JQ], [jq jq.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_JQ])
AC_PATH_PROGS([SIXEL_SCRIPT_LLVM_SYMBOLIZER_21], [llvm-symbolizer-21 llvm-symbolizer-21.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_LLVM_SYMBOLIZER_21])
AC_PATH_PROGS([SIXEL_SCRIPT_LS], [ls ls.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_LS])
AC_PATH_PROGS([SIXEL_SCRIPT_MAGICK], [magick magick.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_MAGICK])
AC_PATH_PROGS([SIXEL_SCRIPT_MESON], [meson meson.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_MESON])
AC_PATH_PROGS([SIXEL_SCRIPT_MKDIR], [mkdir mkdir.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_MKDIR])
AC_PATH_PROGS([SIXEL_SCRIPT_MKFIFO], [mkfifo mkfifo.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_MKFIFO])
AC_PATH_PROGS([SIXEL_SCRIPT_MKTEMP], [mktemp mktemp.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_MKTEMP])
AC_PATH_PROGS([SIXEL_SCRIPT_MV], [mv mv.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_MV])
AC_PATH_PROGS([SIXEL_SCRIPT_NPROC], [nproc nproc.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_NPROC])
AC_PATH_PROGS([SIXEL_SCRIPT_OD], [od od.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_OD])
AC_PATH_PROGS([SIXEL_SCRIPT_PRINTENV], [printenv printenv.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_PRINTENV])
AC_PATH_PROGS([SIXEL_SCRIPT_READELF], [readelf readelf.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_READELF])
AC_PATH_PROGS([SIXEL_SCRIPT_REGSVR32], [regsvr32 regsvr32.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_REGSVR32])
AC_PATH_PROGS([SIXEL_SCRIPT_RG], [rg rg.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_RG])
AC_PATH_PROGS([SIXEL_SCRIPT_RM], [rm rm.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_RM])
AC_PATH_PROGS([SIXEL_SCRIPT_RMDIR], [rmdir rmdir.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_RMDIR])
AC_PATH_PROGS([SIXEL_SCRIPT_SED], [sed sed.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_SED])
AC_PATH_PROGS([SIXEL_SCRIPT_SETSID], [setsid setsid.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_SETSID])
AC_PATH_PROGS([SIXEL_SCRIPT_SHA256SUM], [sha256sum sha256sum.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_SHA256SUM])
AC_PATH_PROGS([SIXEL_SCRIPT_SHASUM], [shasum shasum.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_SHASUM])
AC_PATH_PROGS([SIXEL_SCRIPT_SLEEP], [sleep sleep.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_SLEEP])
AC_PATH_PROGS([SIXEL_SCRIPT_SORT], [sort sort.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_SORT])
AC_PATH_PROGS([SIXEL_SCRIPT_STAT], [stat stat.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_STAT])
AC_PATH_PROGS([SIXEL_SCRIPT_SUDO], [sudo sudo.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_SUDO])
AC_PATH_PROGS([SIXEL_SCRIPT_SW_VERS], [sw_vers sw_vers.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_SW_VERS])
AC_PATH_PROGS([SIXEL_SCRIPT_SYSCTL], [sysctl sysctl.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_SYSCTL])
AC_PATH_PROGS([SIXEL_SCRIPT_TAIL], [tail tail.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_TAIL])
AC_PATH_PROGS([SIXEL_SCRIPT_TAR], [tar tar.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_TAR])
AC_PATH_PROGS([SIXEL_SCRIPT_TEE], [tee tee.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_TEE])
AC_PATH_PROGS([SIXEL_SCRIPT_TIME], [time time.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_TIME])
AC_PATH_PROGS([SIXEL_SCRIPT_TOUCH], [touch touch.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_TOUCH])
AC_PATH_PROGS([SIXEL_SCRIPT_TR], [tr tr.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_TR])
AC_PATH_PROGS([SIXEL_SCRIPT_UNAME], [uname uname.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_UNAME])
AC_PATH_PROGS([SIXEL_SCRIPT_UNIQ], [uniq uniq.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_UNIQ])
AC_PATH_PROGS([SIXEL_SCRIPT_UNZIP], [unzip unzip.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_UNZIP])
AC_PATH_PROGS([SIXEL_SCRIPT_WASMTIME], [wasmtime wasmtime.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_WASMTIME])
AC_PATH_PROGS([SIXEL_SCRIPT_WC], [wc wc.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_WC])
AC_PATH_PROGS([SIXEL_SCRIPT_WHICH], [which which.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_WHICH])
AC_PATH_PROGS([SIXEL_SCRIPT_XARGS], [xargs xargs.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_XARGS])
AC_PATH_PROGS([SIXEL_SCRIPT_XXD], [xxd xxd.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_XXD])
AC_PATH_PROGS([SIXEL_SCRIPT_ZIP], [zip zip.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_ZIP])

AC_PATH_PROGS([SIXEL_SCRIPT_APT_GET], [apt-get apt-get.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_APT_GET])
AC_PATH_PROGS([SIXEL_SCRIPT_AR], [ar ar.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_AR])
AC_PATH_PROGS([SIXEL_SCRIPT_CPANM], [cpanm cpanm.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_CPANM])
AC_PATH_PROGS([SIXEL_SCRIPT_COSMOCC], [cosmocc cosmocc.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_COSMOCC])
AC_PATH_PROGS([SIXEL_SCRIPT_DOCKER], [docker docker.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_DOCKER])
AC_PATH_PROGS([SIXEL_SCRIPT_GTIMEOUT], [gtimeout gtimeout.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_GTIMEOUT])
AC_PATH_PROGS([SIXEL_SCRIPT_LESS], [less less.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_LESS])
AC_PATH_PROGS([SIXEL_SCRIPT_NODE], [node node.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_NODE])
AC_PATH_PROGS([SIXEL_SCRIPT_OPENJADE], [openjade openjade.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_OPENJADE])
AC_PATH_PROGS([SIXEL_SCRIPT_PDFJADETEX], [pdfjadetex pdfjadetex.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_PDFJADETEX])
AC_PATH_PROGS([SIXEL_SCRIPT_PHPDBG], [phpdbg phpdbg.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_PHPDBG])
AC_PATH_PROGS([SIXEL_SCRIPT_REALPATH], [realpath realpath.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_REALPATH])
AC_PATH_PROGS([SIXEL_SCRIPT_TIMEOUT], [timeout timeout.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_TIMEOUT])
AC_PATH_PROGS([SIXEL_SCRIPT_ZSH], [zsh zsh.exe], [])
AM_SUBST_NOTMAKE([SIXEL_SCRIPT_ZSH])

AC_ARG_VAR([CKSUM], [POSIX checksum utility used by build and test helpers])
AC_PATH_PROGS([CKSUM], [cksum cksum.exe], [])
AS_IF([test -z "$CKSUM"],
      [AC_MSG_ERROR([cksum is required by build and test helpers])])

dnl Detect static analysis tools in configure phase so staticcheck can
dnl provide consistent skip messages when tools are unavailable.
AC_PATH_PROG([ACTIONLINT], [actionlint], [])
AC_PATH_PROG([SHELLCHECK], [shellcheck], [])
AC_PATH_PROG([CODESPELL], [codespell], [])
AC_PATH_PROGS([PYTHON_STATICCHECK], [python3 python], [])
AC_ARG_ENABLE([staticcheck-image-audits],
    [AS_HELP_STRING([--enable-staticcheck-image-audits],
        [enable optional Python image-fixture and numeric-oracle audits (default: no)])],
    [], [enable_staticcheck_image_audits=no])
AS_CASE([$enable_staticcheck_image_audits],
    [yes], [ENABLE_STATICCHECK_IMAGE_AUDITS=1],
    [no], [ENABLE_STATICCHECK_IMAGE_AUDITS=0],
    [AC_MSG_ERROR([--enable-staticcheck-image-audits accepts yes or no])])
AS_IF([test "$ENABLE_STATICCHECK_IMAGE_AUDITS" = 1], [
    AS_IF([test -z "$PYTHON_STATICCHECK"],
        [AC_MSG_ERROR([staticcheck image audits require Python 3.9 or newer])])
    AS_IF(["$PYTHON_STATICCHECK" -c 'import sys; sys.exit(sys.version_info < (3, 9))'],
        [], [AC_MSG_ERROR([staticcheck image audits require Python 3.9 or newer])])
])
AC_SUBST([ENABLE_STATICCHECK_IMAGE_AUDITS])
HAVE_TREE_SITTER_C=0
AS_IF([test "x$PYTHON_STATICCHECK" != x], [
  AS_IF(["$PYTHON_STATICCHECK" "$srcdir/tests/_static/python/staticcheck_c_ast.py" --probe >/dev/null 2>&1],
        [HAVE_TREE_SITTER_C=1],
        [HAVE_TREE_SITTER_C=0])
])
AC_SUBST([ACTIONLINT])
AC_SUBST([SHELLCHECK])
AC_SUBST([CODESPELL])
AC_SUBST([PYTHON_STATICCHECK])
AC_SUBST([HAVE_TREE_SITTER_C])

dnl Choose a POSIX shell that drops the optional empty runtime prefix.
AC_ARG_VAR([SIXEL_TEST_SHELL],
           [Shell path used to run TAP test scripts (default: detect a usable dash, sh, or bash)])
AS_IF([test "x$SIXEL_TEST_SHELL" = x], [
  AC_PATH_PROG([LS_DASH_PATH], [dash], [no])
  AC_PATH_PROG([LS_SH_PATH], [sh], [no])
  AC_MSG_CHECKING([for a shell that drops an unset TAP runtime prefix])
  for sixel_test_shell in "$LS_DASH_PATH" "$LS_SH_PATH" "$BASH" /bin/sh; do
    AS_IF([test "x$sixel_test_shell" != xno && test -n "$sixel_test_shell" &&
           "$sixel_test_shell" -c 'unset sixel_test_empty
             set -- ${sixel_test_empty-}
             test "$[]#" -eq 0' >/dev/null 2>&1], [
      SIXEL_TEST_SHELL=$sixel_test_shell
      break
    ])
  done
  AC_MSG_RESULT([${SIXEL_TEST_SHELL:-none}])
  AS_IF([test -z "$SIXEL_TEST_SHELL"], [
    AS_IF([test "x$enable_tests" = xyes], [
      AC_MSG_ERROR([a POSIX-compatible shell is required to run TAP tests])
    ])
    SIXEL_TEST_SHELL=/bin/sh
  ])
], [
  AC_MSG_NOTICE([SIXEL_TEST_SHELL preset to ${SIXEL_TEST_SHELL}])
])
AC_SUBST([SIXEL_TEST_SHELL])

#AC_DEFUN([LS_UPDATE_TIMESTAMP], [
#          touch -c aclocal.m4 Makefile.in configure config.h.in \
#                   converters/Makefile.in include/Makefile.in \
#                   python/Makefile.in src/Makefile.in tools/Makefile.in \
#                   assessment/Makefile.in wic/Makefile.in \
#                   tests/Makefile.in quicklook-extension/Makefile.in
#          ])
#LS_UPDATE_TIMESTAMP

AS_IF([test "x$enable_lto" != "xno"], [
  dnl Apply LTO profile flags after capability checks complete so probes
  dnl remain independent from toolchain-specific LTO requirements.
  CFLAGS="$CFLAGS $sixel_lto_cflags"
  LDFLAGS="$LDFLAGS $sixel_lto_ldflags"
])

AS_IF([test "x$enable_sanitizer" != "xno"], [
  dnl Link sanitizer runtime only after configure probes complete.
  LDFLAGS="$LDFLAGS $sixel_sanitizer_ldflags"
])

AS_IF([test "x$enable_pgo" != "xno"], [
  dnl Apply PGO profile flags after configure probes complete so checks keep
  dnl using neutral compiler options and report capability mismatches clearly.
  CFLAGS="$CFLAGS $sixel_pgo_cflags"
  LDFLAGS="$LDFLAGS $sixel_pgo_ldflags"
])

AS_IF([test "x$enable_analyzer" = "xyes"], [
  dnl Keep analyzer flags off feature probes and apply only to build commands.
  CFLAGS="$CFLAGS $sixel_analyzer_cflags"
])

AM_CONDITIONAL([HAVE_CURL], [test x$have_curl = xyes])
AM_CONDITIONAL([HAVE_FETCH], [test x$have_fetch = xyes])
AM_CONDITIONAL([HAVE_WINHTTP], [test x$have_winhttp = xyes])
AM_CONDITIONAL([HAVE_JPEG], [test x$have_jpeg = xyes])
AM_CONDITIONAL([HAVE_PNG], [test x$have_png = xyes])
AM_CONDITIONAL([HAVE_COREGRAPHICS], [test x$have_coregraphics = xyes])
AM_CONDITIONAL([HAVE_WIC], [test x$have_wic = xyes])
AM_CONDITIONAL([HAVE_WICCODEC], [test x$have_wiccodec = xyes])
AM_CONDITIONAL([HAVE_PYTHON], [test x$have_python = xyes])

SIXEL_COMPARE_BUILD
AC_CONFIG_FILES([Makefile
                 libsixel.pc
                 package.json.in
                 include/sixel.h
                 src/Makefile
                 include/Makefile
                 converters/Makefile
                 converters/img2sixel-node-launcher:converters/img2sixel-node-launcher.in
                 converters/sixel2png-node-launcher:converters/sixel2png-node-launcher.in
                 assessment/Makefile
                 tools/Makefile
                 tools/libsixel-config
                 build-aux/lso-tap-driver.sh:build-aux/lso-tap-driver.sh.in
                 build-aux/resolve-test-tool-paths.sh:build-aux/resolve-test-tool-paths.sh.in
                 examples/Makefile
                 examples/drawing/Makefile
                 examples/opengl/Makefile
                 examples/python/Makefile
                 examples/ruby/Makefile
                 examples/windows/Makefile
                 images/Makefile
                 fuzz/Makefile
                 tests/Makefile
                 tests/data/inputs/thumbnailer/cases/0040/thumbnailers/valid-absolute.thumbnailer:tests/data/inputs/thumbnailer/cases/0040/thumbnailers/valid-absolute.thumbnailer.in
                 tests/data/inputs/thumbnailer/cases/0040/thumbnailers/missing-absolute.thumbnailer:tests/data/inputs/thumbnailer/cases/0040/thumbnailers/missing-absolute.thumbnailer.in
                 python/Makefile
                 ruby/Makefile
                 php/Makefile
                 ruby/lib/libsixel/version_runtime.rb
                 gdk-pixbuf-loader/Makefile
                 quicklook-extension/Makefile
                 wic/Makefile
                ])

# Always generate the amalgamation Makefile so "make dist" can stage the
# directory even when the feature is disabled at configure time.
AC_CONFIG_FILES([amalgamation/Makefile])

# Generate binding constants from the configured public header.  The source
# copies are fallback inputs for source-package builders, so keep them in sync
# with the configured version and ABI values instead of leaving @...@ tokens.
AC_CONFIG_COMMANDS([rubyconstants], [
  if test "x$enable_ruby" != xno && test "x$RUBY" != x; then
    echo "Generating $srcdir/ruby/lib/libsixel/constants.rb from include/sixel.h"
    "$RUBY" "$srcdir/tools/gen_ruby_constants.rb" \
      include/sixel.h "$srcdir/ruby/lib/libsixel/constants.rb" || exit 1
  fi
], [enable_ruby=$enable_ruby
RUBY=$RUBY])

AC_CONFIG_COMMANDS([perlconstants], [
  if test "x$enable_perl" != xno && test "x$PERL" != x; then
    echo "Generating $srcdir/perl/lib/Image/LibSIXEL/Constants.pm from include/sixel.h"
    "$PERL" "$srcdir/tools/gen_perl_constants.pl" \
      include/sixel.h "$srcdir/perl/lib/Image/LibSIXEL/Constants.pm" || exit 1
  fi
], [enable_perl=$enable_perl
PERL=$PERL])

# GNV make 3.78.1 can hang while reading long Automake comments and
# expanded tags prerequisites. The tags targets are developer conveniences,
# so keep them inert on OpenVMS instead of blocking normal builds.
AC_CONFIG_COMMANDS([openvms-makefiles], [
  if test "x$sixel_openvms_mode" = xyes; then
    echo "Sanitizing OpenVMS Makefiles for GNV make"
    for mf in \
      Makefile \
      src/Makefile \
      include/Makefile \
      converters/Makefile \
      assessment/Makefile \
      tools/Makefile \
      examples/Makefile \
      examples/drawing/Makefile \
      examples/opengl/Makefile \
      examples/python/Makefile \
      examples/ruby/Makefile \
      examples/windows/Makefile \
      images/Makefile \
      fuzz/Makefile \
      tests/Makefile \
      python/Makefile \
      ruby/Makefile \
      php/Makefile \
      gdk-pixbuf-loader/Makefile \
      quicklook-extension/Makefile \
      wic/Makefile \
      amalgamation/Makefile
    do
      test -f "$mf" || continue
      mf_tmp=${mf}.openvms-tmp
      dnl awk's whole-record variable has to be written $[0] here.  Inside a
      dnl macro argument m4 reads a bare $0 as the enclosing macro's name, and
      dnl autoconf re-expands the body it stores for config.status, so the
      dnl substituted name gets rescanned over and over: leaving it unquoted
      dnl took autoreconf from seconds to over twenty minutes.
      awk '
        /^#	/ { next }
        skip_tagged {
          if ($[0] !~ /\\$/) {
            skip_tagged = 0
          }
          next
        }
        /^am__tagged_files =/ {
          print "am__tagged_files ="
          if ($[0] ~ /\\$/) {
            skip_tagged = 1
          }
          next
        }
        { print }
      ' "$mf" > "$mf_tmp" && mv "$mf_tmp" "$mf" || exit 1
      case $mf in
        src/Makefile)
          cat >> "$mf" <<'SIXEL_OPENVMS_SRC_OBJECTS'

# GNV make 3.78.1 can lose Automake's multiline assignment when
# libsixel_la_OBJECTS is defined through helper variables.  Re-state the
# final object list on one physical line so OpenVMS links the real library.
# The amalgamated build must keep libsixel_la-dither.lo because sixel.c is
# compiled with SIXEL_AMALGAMATION_SPLIT_DITHER to avoid compiler ICEs.
ifdef AMALGAMATION_SIXEL
libsixel_la_OBJECTS = libsixel_la-dither.lo $(top_builddir)/amalgamation/libsixel_la-sixel.lo
else
libsixel_la_OBJECTS = $(am_libsixel_la_OBJECTS) $(nodist_libsixel_la_OBJECTS)
endif
libsixel_la_CPPFLAGS = -I$(top_builddir)/include/ -I$(top_srcdir)/include -I$(top_srcdir) $(AM_CPPFLAGS) $(THREAD_CPPFLAGS) $(AMALGAMATION_CPPFLAGS)

# Add the prerequisites after the one-line value is visible.  The existing
# Automake rule keeps its libtool recipe, and GNU make merges this dependency.
libsixel.la: $(libsixel_la_OBJECTS)
libsixel.la: $(FLOAT_LOOKUP_LIB)
SIXEL_OPENVMS_SRC_OBJECTS
          ;;
        tests/Makefile)
          cat >> "$mf" <<'SIXEL_OPENVMS_TEST_OBJECTS'

# GNV make 3.78.1 can lose Automake's multiline assignment before check-am
# invokes the nested "make test_runner".  Re-state the object list on one
# physical line and add prerequisites after that value is visible, otherwise
# the native linker sees only libsixel.la and reports NOMODS.
# Keep all three Automake inventories, including separate distributed tests.
test_runner_OBJECTS = $(am_test_runner_OBJECTS) $(dist_test_runner_OBJECTS) $(nodist_test_runner_OBJECTS)

test_runner$(EXEEXT): $(test_runner_OBJECTS) \
        $(test_runner_DEPENDENCIES) \
        $(EXTRA_test_runner_DEPENDENCIES)

# Keep separately compiled lookup objects on a short prerequisite line.
# GNV make can lose these dependencies after the thousands of runner
# objects. A later goal cannot build them before the native link needs them.
test_runner$(EXEEXT): $(libfloatlookuptests_la_OBJECTS)
SIXEL_OPENVMS_TEST_OBJECTS
          ;;
      esac
    done
  fi
], [sixel_openvms_mode=$sixel_openvms_mode])

# Generate Quick Look Info.plist files only when the extension is enabled
AS_IF([test x$have_quicklook_extension = xyes], [
  AC_CONFIG_COMMANDS_PRE([
    test -d quicklook-extension/generated-resources || mkdir -p quicklook-extension/generated-resources
  ])
  AC_CONFIG_FILES([
    quicklook-extension/generated-resources/Host-Info.plist:quicklook-extension/Resources/Host-Info.plist.in
    quicklook-extension/generated-resources/Preview-Info.plist:quicklook-extension/Resources/Preview-Info.plist.in
    quicklook-extension/generated-resources/Thumbnail-Info.plist:quicklook-extension/Resources/Thumbnail-Info.plist.in
    quicklook-extension/generated-resources/Bridge-Info.plist:quicklook-extension/Resources/Bridge-Info.plist.in
  ])
])

AC_OUTPUT_PARALLEL

if test x$have_wiccodec = xyes; then
    message_register_dll="installer"
else
    message_register_dll=no
fi

AS_IF([test -n "$bashcompletiondir"],
      [message_bashcompletiondir=$bashcompletiondir],
      [message_bashcompletiondir=disabled])
AS_IF([test -n "$zshcompletiondir"],
      [message_zshcompletiondir=$zshcompletiondir],
      [message_zshcompletiondir=disabled])
message_threads=$have_threads

echo ""
echo ""
echo "libsixel was configured as follows"
echo ""
echo "       Loader component        : $loaders"
echo "       Network access          : $net"
echo "       libwinpthread           : $have_winpthread"
echo "       lcms2                   : $have_lcms2"
echo "       internal threads        : $message_threads"
echo "       pkg-config dir          : $pkgconfigdir"
echo "       Bash completion dir     : $message_bashcompletiondir"
echo "       Zsh completion dir      : $message_zshcompletiondir"
echo "       QuickLook extension     : $message_quicklook_extension"
echo "       Metal palette apply     : $have_metal"
echo "       Vulkan palette apply    : $have_vulkan (prebuilt SPIR-V: $have_vulkan_prebuilt_spirv, runtime shaderc: $have_shaderc)"
echo "       WIC codec               : $message_wiccodec"
echo "       Register WIC DLL        : $message_register_dll"
echo "       gdk-pixbuf SIXEL loader : $message_gdk_pixbuf_loader"
echo "       Thumbnailer command     : $message_thumbnailer"
echo "       python package          : $message_python"
echo "       ruby bindings           : $message_ruby"
echo "       php bindings            : $message_php"
echo "       perl bindings           : $message_perl"
echo "       simd                    : $message_simd"
echo "       xsave probe             : $message_xsave_probe"
echo "       analyzer                : $sixel_analyzer_status"
echo "       pgo                     : $sixel_pgo_status"
echo "       coverage                : $enable_coverage"
echo "       debugging               : $enable_debug"
echo "       fuzz targets            : $sixel_fuzz_summary"
echo "       tests                   : $enable_tests"
echo ""
echo ""
dnl :vim set et:
