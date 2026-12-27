# MINIX sh can stall a large pipeline when Meson captures both output streams.
sh = find_program(build_machine.system() == 'minix' ? 'bash' : 'sh')
# Validate the exact test tool through the shell that will invoke it. In a
# native Windows job, another PATH lookup can select a Perl pkg-config shim
# whose interpreter differs from the one used during setup.
test_pkg_config = find_program('pkg-config', 'pkgconf', native: true, required: false)
test_pkg_config_path = ''
if test_pkg_config.found()
  test_pkg_config_probe = run_command(sh, '-c', '"$1" --version',
    'test-pkg-config', test_pkg_config.full_path(), check: false)
  if test_pkg_config_probe.returncode() == 0
    test_pkg_config_path = test_pkg_config.full_path()
  endif
endif
cp_cmd = find_program('cp', required: true)
cksum_prog = find_program('cksum', 'cksum.exe', required: true)
actionlint_prog = find_program('actionlint', required: false)
shellcheck_prog = find_program('shellcheck', required: false)
codespell_prog = find_program('codespell', required: false)
gzip_prog = find_program('gzip', 'gzip.exe', required: false)
python_for_tests = find_program('python3', required: false)
if not get_option('python').disabled() and not python_for_tests.found()
  error('python option is enabled but python3 executable was not found')
endif

ruby_for_tests_path = ''
if have_ruby
  ruby_for_tests_path = ruby.full_path()
endif

perl_for_tests_path = ''
if have_perl
  perl_for_tests_path = perl.full_path()
endif
perl_tests_enabled = have_perl
php_for_tests_path = ''
if have_php
  php_for_tests_path = php.full_path()
endif

# Keep Meson test-time Python resolution aligned with the interpreter selected
# in the project root. Using a different binary here can make wheel builds pass
# while Python TAP tests are skipped because the fallback interpreter lacks
# venv/ensurepip support.
python_for_tests_path = ''
if py_opt.enabled() and py.found()
  python_for_tests_path = py.full_path()
elif python_for_tests.found()
  python_for_tests_path = python_for_tests.full_path()
endif

# Image audits are opt-in; ordinary static checks need no host Python.
staticcheck_image_env = environment()
staticcheck_image_env.set('SIXEL_STATICCHECK_IMAGE_AUDITS',
  get_option('staticcheck_image_audits') ? '1' : '0')
if get_option('staticcheck_image_audits')
  if python_for_tests_path == ''
    error('staticcheck_image_audits requires Python 3.9 or newer')
  endif
  image_python_probe = run_command(python_for_tests_path, '-c',
    'import sys; sys.exit(sys.version_info < (3, 9))', check: false)
  if image_python_probe.returncode() != 0
    error('staticcheck_image_audits requires Python 3.9 or newer')
  endif
endif

tree_sitter_c_staticcheck = '0'
if python_for_tests_path != ''
  tree_sitter_c_probe = run_command(
    python_for_tests_path,
    meson.project_source_root() / 'tests/_static/python/staticcheck_c_ast.py',
    '--probe',
    check: false)
  if tree_sitter_c_probe.returncode() == 0
    tree_sitter_c_staticcheck = '1'
  endif
endif

artifact_root = meson.current_build_dir() / '_artifacts'
cross_compiling = 'no'
if meson.is_cross_build()
  cross_compiling = 'yes'
endif

sanitize_opt = get_option('b_sanitize')
sixel_tsan_build = 'no'
sixel_msan_build = 'no'
if sanitize_opt.contains('thread')
  sixel_tsan_build = 'yes'
endif
if sanitize_opt.contains('memory')
  sixel_msan_build = 'yes'
endif

bin_ext = ''
if host_machine.system() == 'windows' or host_machine.system() == 'cygwin'
  bin_ext = '.exe'
endif

base_env_settings = [
  ['SIXEL_TEST_PKG_CONFIG', test_pkg_config_path],
  ['CKSUM', cksum_prog.full_path()],
  ['ARTIFACT_ROOT', artifact_root],
  ['TOP_SRCDIR', meson.project_source_root()],
  ['TOP_BUILDDIR', meson.project_build_root()],
  ['QUICKLOOK_HOST_SYSTEM', host_machine.system()],
  ['HAVE_QUICKLOOK_EXTENSION', have_quicklook_extension ? '1' : '0'],
  ['QUICKLOOK_PACKAGE_VERSION', quicklook_package_version],
  ['QUICKLOOK_PLIST_DIR', meson.project_build_root() / 'quicklook-extension'],
  ['MESON_SOURCE_ROOT', meson.project_source_root()],
  ['MESON_BUILD_ROOT', meson.project_build_root()],
  ['CROSS_COMPILING', cross_compiling],
  ['RUNTIME_ENV_BUILD_OS', host_machine.system()],
  ['RUNTIME_ENV_IS_OPENVMS',
    (host_machine.system().contains('openvms') or
     host_machine.system().contains('vms')) ? '1' : '0'],
  ['SIXEL_TSAN_BUILD', sixel_tsan_build],
  ['SIXEL_MSAN_BUILD', sixel_msan_build],
  # Expose the configured C compiler ID to TAP scripts so platform quirks
  # can be gated without conflating all Windows toolchains.
  ['SIXEL_TEST_C_COMPILER_ID', cc.get_id()],
  ['ENABLE_PYTHON', (get_option('python').disabled() ? '0' : '1')],
  ['SIXEL_CONFIGURED_PYTHON', python_for_tests_path],
  ['ENABLE_RUBY', (have_ruby ? '1' : '0')],
  ['SIXEL_CONFIGURED_RUBY', ruby_for_tests_path],
  ['ENABLE_PERL', (perl_tests_enabled ? '1' : '0')],
  ['SIXEL_CONFIGURED_PERL', perl_for_tests_path],
  ['ENABLE_PHP', (have_php ? '1' : '0')],
  ['SIXEL_CONFIGURED_PHP', php_for_tests_path],
  ['SIXEL_TEST_GZIP', (gzip_prog.found() ? gzip_prog.full_path() : '')],
  # Mirror autotools check-TESTS metadata so TAP helper scripts can share
  # one execution path across build systems.
  # Keep the build-tree shared library path available for bindings and
  # configure wrappers. Executable tool paths are resolved in
  # meson-python-tap-wrapper.sh so installcheck can override them.
  ['LIBSIXEL_LIBDIR', meson.project_build_root() / 'src'],
]

test_additional_path = run_command(
  sh,
  '-c',
  'if test -n "${SIXEL_TEST_ADDITIOANL_PATH-}"; then ' +
  'printf "%s" "$SIXEL_TEST_ADDITIOANL_PATH"; else ' +
  'printf "%s" "${SIXEL_TEST_ADDITIONAL_PATH-}"; fi',
  check: true,
).stdout()
if test_additional_path != ''
  base_env_settings += [['SIXEL_TEST_ADDITIOANL_PATH', test_additional_path]]
endif

thumbnailer_case_dir = join_paths(
  meson.current_build_dir(),
  'data/inputs/thumbnailer/cases/0040/thumbnailers',
)
thumbnailer_case_src = join_paths(
  meson.current_source_dir(),
  'data/inputs/thumbnailer/cases/0040/thumbnailers',
)
run_command(
  sh,
  '-c',
  'set -eu; out_dir="$1"; cp_cmd="$2"; src_dir="$3"; ' +
  'mkdir -p "$out_dir"; ' +
  'sed "s|@CP_CMD@|${cp_cmd}|g" ' +
  '"$src_dir/valid-absolute.thumbnailer.in" ' +
  '>"$out_dir/valid-absolute.thumbnailer"; ' +
  'cat "$src_dir/missing-absolute.thumbnailer.in" ' +
  '>"$out_dir/missing-absolute.thumbnailer"',
  'meson-thumbnailer-gen',
  thumbnailer_case_dir,
  cp_cmd.full_path(),
  thumbnailer_case_src,
  check: true,
)

# Meson sets runtime library lookup via rpath/runpath, so test wrappers must
# not override PATH/LD_LIBRARY_PATH/DYLD_LIBRARY_PATH in this execution path.
base_env_settings += [['SIXEL_SHLIBPATH_OVERRIDES_RUNPATH', 'no']]

# Keep feature toggle exports in sync with autotools check-TESTS.
config_macro_env_settings = []
config_macro_pairs = run_command(
  sh,
  meson.project_source_root() / 'build-aux/resolve-config-h-exports.sh',
  meson.project_build_root() / 'config.h',
  'pairs',
  check: true,
).stdout().strip()
if config_macro_pairs != ''
  foreach macro_line : config_macro_pairs.split('\n')
    macro_pair = macro_line.split('\t')
    if macro_pair.length() == 2
      config_macro_env_settings += [[macro_pair[0], macro_pair[1]]]
    endif
  endforeach
endif
base_env_settings += config_macro_env_settings

base_env_settings += [['SIXEL_TEST_MACOS_PRODUCT_VERSION',
                       run_command(
                         sh,
                         '-c',
                         'sw_vers -productVersion 2>/dev/null || printf ""',
                         check: true,
                       ).stdout().strip()]]
base_env_settings += [['SIXEL_TEST_HOST_ARCH', host_machine.cpu_family()]]

if host_machine.system() == 'windows' or host_machine.system() == 'cygwin'
  # Most TAP shell wrappers reference built tools via ${SIXEL_BIN_EXT}.
  # Meson does not export this automatically, so Windows jobs otherwise look
  # up extension-less paths and mark many tests as skipped.
  base_env_settings += [['SIXEL_BIN_EXT', '.exe']]
endif

env = environment()
# The TAP directive tests use AWK to render the driver from its template.
test_awk = find_program('/usr/xpg4/bin/awk', 'nawk', 'awk', native: true)
env.set('AWK', test_awk.full_path())
env.set('SED', find_program('sed', native: true).full_path())
env.set('SIXEL_TEST_CONFIG_SHELL', sh.full_path())
env.prepend('PATH', meson.project_source_root() / 'build-aux/compare')
if have_test_compare
  env.prepend('PATH', meson.project_build_root() / 'tools/compare')
  env.set('SIXEL_TEST_COMPARE', test_compare.full_path())
else
  env.set('SIXEL_TEST_COMPARE', meson.project_source_root() / 'build-aux/compare/cmp')
endif
foreach setting : base_env_settings
  env.set(setting[0], setting[1])
endforeach

test('meson-generator-parity', python3,
  args: [files('_static/python/check_meson_generators.py'),
         meson.project_source_root(), test_awk.full_path()])

# palette/heckbert: include the score and bounds AVX2 scalar-equivalence
# cases.
# Collect test runner sources under tests/ dynamically so additions/removals
# do not require manual Meson updates.
# The installed-WIC probe is a standalone Windows executable owned by wic/.
test_runner_tests_sources_text = run_command(
  import('python').find_installation(),
  meson.current_source_dir() / '_static/python/source_files.py',
  meson.current_source_dir(), '--name', '*.c', '--name', '*.h',
  '--exclude-name', '*.inc.c',
  '--exclude-name', 'filtered_5bit_common.c',
  '--exclude-name', 'filtered_6bit_common.c',
  '--exclude-path', '*/extension/wic-installed/*.c',
  '--exclude-path', '*/decoder/aspect/*.c',
  '--exclude-name', '0014_lookup_float_batch_exact.c',
  '--exclude-name', '0015_lookup_float_simd_distance.c',
  '--exclude-name', '0010_delaunay_float_exact.c',
  '--exclude-name', '0011_delaunay_float_distance.c',
  '--exclude-name', '0012_delaunay_float_bulk.c',
  check: true,
).stdout().strip()
test_runner_tests_sources = []
if test_runner_tests_sources_text != ''
  test_runner_tests_sources = files(test_runner_tests_sources_text.split('\n'))
endif

# Raster-aspect cases share the opt-in test runner.
decoder_aspect_sources = files(
  'decoder/aspect/0001_integer_rows.c',
  'decoder/aspect/0002_unit_rows.c',
  'decoder/aspect/0003_absent_raster.c',
  'decoder/aspect/0004_fractional_ratio.c',
  'decoder/aspect/0005_partial_row_group.c',
  'decoder/aspect/0006_macro_geometry.c',
  'decoder/aspect/0007_successive_head_aspect.c',
  'decoder/aspect/0008_first_late_aspect.c',
  'decoder/aspect/0009_zero_pan.c',
  'decoder/aspect/0010_zero_pad.c',
  'decoder/aspect/0011_missing_pad.c',
  'decoder/aspect/0012_trusted_clipping.c',
  'decoder/aspect/0013_untrusted_growth.c',
  'decoder/aspect/0014_ormode_rows.c',
  'decoder/aspect/0015_grid_geometry.c',
  'decoder/aspect/0016_blank_then_aspect.c',
  'decoder/aspect/0017_band_rows.c',
  'decoder/aspect/0018_absurd_ratio.c',
  'decoder/aspect/0019_scaled_height_limit.c',
  'decoder/aspect/0020_sequence_packet_aspect.c',
  'decoder/aspect/0021_animation_packet_aspect.c',
  'decoder/aspect/0022_high_color_rgba.c',
  'decoder/aspect/0023_fused_undither_rows.c',
  'decoder/aspect/0024_round_five_halves.c',
  'decoder/aspect/0025_horizontal_ratio.c',
  'decoder/aspect/0026_round_five_quarters.c',
  'decoder/aspect/0027_round_seven_halves.c',
  'decoder/aspect/0028_unit_then_double_bands.c',
  'decoder/aspect/0029_double_then_unit_bands.c',
  'decoder/aspect/0030_mid_band_change.c',
  'decoder/aspect/0031_repeated_same_scale.c',
  'decoder/aspect/0032_changing_thread_budgets.c',
  'decoder/aspect/0033_changing_undither.c',
  'decoder/aspect/0034_changing_sequence.c',
  'decoder/aspect/0035_changing_animation.c',
  'decoder/aspect/0036_changing_trusted_clip.c',
  'decoder/aspect/0037_changing_untrusted_growth.c',
  'decoder/aspect/0038_changing_ormode.c',
  'decoder/aspect/0039_mid_band_overlap.c',
  'decoder/aspect/0040_changing_palette.c',
  'decoder/aspect/0041_changing_wide_ormode.c',
  'decoder/aspect/0042_lazy_boundaries.c',
  'decoder/aspect/0043_restart_parallel_rgba.c',
  'decoder/aspect/0044_restart_fused_fast4.c',
  'decoder/aspect/0045_restart_allocation_failure.c',
  'decoder/aspect/0046_rewind_change_rewind.c',
)

test_runner_sources = test_runner_tests_sources + decoder_aspect_sources + files(
  '../gdk-pixbuf-loader/sixel-pixbuf-loader.c',
  '../converters/aborttrace.c',
  '../converters/cli.c',
  '../converters/terminal-color.c',
  '../converters/terminal-color-tty.c',
  '../assessment/assessment.c',
  '../assessment/color.c',
  '../assessment/scielab.c',
  '../assessment/persistence.c',
  '../converters/path.c',
)

test_runner_inc = [
  project_inc,
  include_directories('..'),
]

test_runner_deps = [libsixel_dep] + gdk_pixbuf_loader_deps + abort_trace_deps

# Unity reads system headers before later sources can select XSI declarations.
# Set the namespace on every test compilation, preserving DragonFly defaults.
test_feature_c_args = libsixel_posix_defs + test_printf_args
if host_system != 'dragonfly'
  test_feature_c_args += cc.get_supported_arguments('-D_XOPEN_SOURCE=700')
endif

float_lookup_tests = static_library('sixel_float_lookup_tests',
  ['_support/processing/lookup/filtered/filtered_5bit_common.c',
   '_support/processing/lookup/filtered/filtered_6bit_common.c',
   'lookup/dispatch/0014_lookup_float_batch_exact.c',
   'lookup/dispatch/0015_lookup_float_simd_distance.c',
   'lookup/delaunay/0010_delaunay_float_exact.c',
   'lookup/delaunay/0011_delaunay_float_distance.c',
   'lookup/delaunay/0012_delaunay_float_bulk.c', sixcells_h],
  include_directories: test_runner_inc,
  dependencies: test_runner_deps,
  c_args: test_feature_c_args + float_lookup_c_args + test_deprecated_c_args,
  # Each case includes an implementation with its own SIMD/precision macros.
  # Private function aliases do not isolate static helpers or type names.
  override_options: ['unity=off'],
  build_by_default: false,
  install: false)

# Older Meson LLD backends do not use response files for executable links.
# Archive the case inventory so only a bounded library list reaches LLD.
test_runner_cases = static_library('test_runner_cases', test_runner_sources,
  include_directories: test_runner_inc,
  dependencies: test_runner_deps,
  c_args: test_feature_c_args + test_deprecated_c_args + ['-DGDK_PIXBUF_ENABLE_BACKEND',
                                 '-DSIXEL_TEST_TTY_CLOCK',
                                 '-DSIXEL_PIXBUF_LOADER_TESTING',
                                 '-DSIXEL_ENABLE_GDK_PIXBUF_LOADER_TESTS'],
  build_by_default: false,
  install: false)

test_runner_exe = executable('test_runner',
  link_depends: emscripten_link_depends,
  link_args: program_link_args,
  # Match the converter build-tree search path for absolute TAP invocations.
  build_rpath: meson.project_build_root() / 'src',
  link_whole: test_runner_cases,
  objects: float_lookup_tests.extract_all_objects(recursive: true),
  include_directories: test_runner_inc,
  dependencies: test_runner_deps,
  # Keep feature-test macros aligned with converter/library targets so
  # unity-included aborttrace.c sees sigaction declarations on Cygwin.
  c_args: test_feature_c_args + test_deprecated_c_args + ['-DGDK_PIXBUF_ENABLE_BACKEND',
                                 '-DSIXEL_TEST_TTY_CLOCK',
                                 '-DSIXEL_PIXBUF_LOADER_TESTING',
                                 '-DSIXEL_ENABLE_GDK_PIXBUF_LOADER_TESTS'],
  # Tests build it through their dependencies, never as part of all.
  build_by_default: false,
  install: false)

test_deps = [test_runner_exe, lsqa_bin] + img2sixel_deps + sixel2png_deps
if have_test_compare
  test_deps += [test_compare]
endif
if have_quicklook_extension
  test_deps += [quicklook_bundles, register_tool, quicklook_package]
endif
if not get_option('python').disabled()
  test_deps += [python_wheel_target]
endif
if not get_option('ruby').disabled()
  test_deps += [ruby_gem_target]
endif
if not get_option('php').disabled()
  test_deps += [php_package_target]
endif

is_windows = host_machine.system() == 'windows' or host_machine.system() == 'cygwin'
if is_windows
  # Ensure Windows-style runners (including MSYS2) locate the freshly built
  # DLLs and CI-provided dependency DLLs when executing the converter TAP
  # suite. Without these PATH entries the tests fail before TAP assertions
  # can run because libsixel-1.dll, msys-sixel-1.dll, or a vcpkg dependency
  # DLL is not discoverable beside the converter executables.
  dll_paths = [meson.project_build_root() / 'src',
               meson.project_build_root() / 'converters']
  if test_additional_path != ''
    dll_paths += [test_additional_path]
  endif
  foreach dll_path : dll_paths
    env.prepend('PATH', dll_path)
  endforeach
endif

tests_text = run_command(
  sh,
  meson.project_source_root() / 'build-aux/read-check-test-list.sh',
  'tests',
  meson.current_source_dir(),
  'include',
  'space',
  get_option('test_shard'),
  check: true,
).stdout().strip()
tests = []
if tests_text != ''
  tests = tests_text.split()
endif

xfail_tests = [
  'palette/kmeans/0117_aabb_gpu_force_dispatch.t',
  'loader-psd/blending/0010_loader_builtin_psd_psdtools_advanced_blending_hardcase_lsqa.t',
  'loader-psd/effects/0010_loader_builtin_psd_psdtools_effects_shape_fx2_hardcase_lsqa.t',
  'loader-psd/stroke/0001_loader_builtin_psd_psdtools_effects_stroke_composite_hardcase_lsqa.t',
]

# Match autotools TAP timeout to keep CI behavior consistent (seconds per file).
# Ensure Meson builds the TAP helper binary before running shell-based tests.
test_timeout_retry = get_option('test_timeout_retry')
if test_timeout_retry
  if host_machine.system() != 'darwin' or meson.is_cross_build()
    error('test_timeout_retry requires a native macOS build')
  endif
  if not python_for_tests.found()
    error('test_timeout_retry requires python3')
  endif
  test_timeout_retry_script = files('../tools/tap-timeout-retry.py')
endif

python_tap_wrapper_file = configure_file(
  input: 'meson-python-tap-wrapper.sh',
  output: 'meson-python-tap-wrapper.sh',
  copy: true,
)

tap_exitcode_wrapper_file = configure_file(
  input: 'meson-tap-exitcode-wrapper.sh',
  output: 'meson-tap-exitcode-wrapper.sh',
  copy: true,
)

# Store common exports once in the test setups. Repeating the full environment
# in every test makes Meson copy and serialize millions of identical entries.
# A subproject cannot select a default setup for its parent, so retain complete
# per-test environments in that case.
share_test_env = not meson.is_subproject()
setup_env = environment()
if share_test_env
  setup_env = env
endif

foreach t : tests
  # Native infrastructure checks below have their own arguments and build
  # dependencies. Do not register them again through the binding wrapper.
  if t.startswith('build/install/') or t.startswith('tools/child-time/')
    continue
  endif
  parts = t.split('/')
  test_base = parts[parts.length() - 1]
  test_category = ''
  if parts.length() > 1
    foreach idx : range(0, parts.length() - 1)
      if test_category == ''
        test_category = parts[idx]
      else
        test_category = test_category + '/' + parts[idx]
      endif
    endforeach
  endif
  if test_category == ''
    test_category = '.'
  endif
  test_artifact_leaf = test_base
  if test_artifact_leaf.substring(43) != ''
    test_artifact_leaf = '@0@...@1@'.format(
      test_artifact_leaf.substring(0, 20),
      test_artifact_leaf.substring(-20),
    )
  endif
  test_artifact_dir = artifact_root / test_category / test_artifact_leaf
  test_env = environment()
  if not share_test_env
    # Assignment copies the environment, keeping artifact paths independent.
    test_env = env
  endif
  # Compiler wrappers suppress MSYS argument conversion for slash options.
  # Runtime children need it for absolute shell paths, including cmp.exe.
  # Keep this per-test: Meson may still rebuild with the compiler environment.
  test_env.set('MSYS2_ARG_CONV_EXCL', '')
  test_env.set('ARTIFACT_LOCAL_DIR', test_artifact_dir)
  test_cmd = [meson.current_source_dir() / t]
  test_should_fail = xfail_tests.contains(t)
  test_args = [python_tap_wrapper_file] + test_cmd
  test_protocol = 'tap'
  test_timeout = 90
  if test_should_fail
    # TAP tests report failures via "not ok" while keeping exit status 0.
    # Convert TAP result lines to exit status so should_fail behaves like
    # Automake XFAIL/XPASS for these expected-failure cases.
    test_args = [tap_exitcode_wrapper_file] + test_args
    test_protocol = 'exitcode'
  endif
  test_executable = sh
  if test_timeout_retry
    # The retry supervisor owns each deadline and reports the total child time.
    # Leave the outer harness enough time for both attempts and their cleanup.
    test_args = test_timeout_retry_script + [t, test_timeout.to_string(),
                                            sh.full_path()] + test_args
    test_executable = python_for_tests
    test_env.set('LSO_CHILD_TIME', '1')
    test_timeout = 2 * test_timeout + 30
  elif have_child_time_executor
    # Wrap the entire command; zero retains Meson timeout/multiplier control.
    # Meson before 1.6 accepts a path, not an ExternalProgram, in test args.
    test_env.set('LSO_CHILD_TIME', '1')
    test_args = ['--record-child-time', t, '0', '--',
                 sh.full_path()] + test_args
    test_executable = child_time_executor
  else
    test_env.set('LSO_CHILD_TIME', child_time_fallback)
  endif
  case_deps = test_deps
  if t.startswith('platform/webgpu/') and is_variable('webgpu_test_cli')
    case_deps = [webgpu_test_cli]
    test_env.set('SIXEL_WEBGPU_TEST_CLI', webgpu_test_cli.full_path())
  endif
  test(t, test_executable,
    args: test_args,
    depends: case_deps,
    protocol: test_protocol,
    env: test_env,
    should_fail: test_should_fail,
    timeout: test_timeout,
    suite: t.startswith('extension/quicklook-installed/') ?
      ['tap', 'quicklook-installed'] : ['tap'])
endforeach

if tests.contains('build/install/0001_pkgconfig_headers.py') and python_for_tests.found() and not meson.is_cross_build() and cc.get_id() != 'msvc' and cc.get_id() != 'clang-cl'
  test('build/install/0001_pkgconfig_headers.py', python_for_tests,
    args: [files('build/install/0001_pkgconfig_headers.py'), 'meson',
           meson.project_build_root(), find_program('meson').full_path(),
           meson.project_source_root(), '--cc', ' '.join(cc.cmd_array())],
    depends: [libsixel, sixcells_h],
    env: {'SIXEL_TEST_PKG_CONFIG': test_pkg_config_path,
          'SIXEL_TEST_CONFIG_SHELL': sh.full_path()},
    protocol: 'tap', timeout: 60, suite: ['tap', 'install'],
    is_parallel: false)
endif

if have_child_time_executor
  # The legacy backpressure probe uses the Python standard library.
  if tests.contains('tools/child-time/0001_marker_backpressure.py') and python_for_tests.found()
    test('tools/child-time/0001_marker_backpressure.py', python_for_tests,
      args: [files('tools/child-time/0001_marker_backpressure.py'),
             child_time_executor.full_path()],
      depends: child_time_executor,
      protocol: 'tap', timeout: 15, suite: ['tap', 'child-time'])
  endif
  if tests.contains('tools/child-time/0002_binding_run_identity.t')
    test('tools/child-time/0002_binding_run_identity.t', sh,
      args: [files('tools/child-time/0002_binding_run_identity.t')],
      env: {'SIXEL_TEST_CHILD_TIME': child_time_executor.full_path()},
      depends: child_time_executor,
      # Three probes may each run twice with a five-second deadline.
      protocol: 'tap', timeout: 40, suite: ['tap', 'child-time'])
  endif
endif

add_test_setup('ci',
  env: setup_env,
  is_default: share_test_env,
  timeout_multiplier: 1)

# installcheck runs the same TAP suite. The top-level run target supplies
# exact installed command paths and the corresponding runtime search paths.
installcheck_env = setup_env
installcheck_env.set('SIXEL_INSTALLCHECK', '1')
installcheck_env.set('SIXEL_RUNTIME', '')
installcheck_env.set('IMG2SIXEL_PATH', 'img2sixel' + bin_ext)
installcheck_env.set('SIXEL2PNG_PATH', 'sixel2png' + bin_ext)
installcheck_env.set('LSQA_PATH', 'lsqa' + bin_ext)
installcheck_env.set('TEST_RUNNER_PATH', 'test_runner' + bin_ext)
# Keep the effective common library path: the former per-test environment
# already overrode this setup's LIBSIXEL_LIBDIR with the build-tree directory.
# The installcheck run target supplies the installed runtime search paths.
add_test_setup('installcheck',
  env: installcheck_env,
  timeout_multiplier: 1)

run_target('test-python',
  command: [sh, '-c', '''
set -eu

python_bin="$1"
source_root="$2"
build_root="$3"

if test -z "$python_bin"; then
  echo "test-python: skipped because Python test interpreter is unavailable"
  exit 0
fi

python_venv_exports="$($source_root/build-aux/resolve-python-test-venv.sh 1 "$python_bin" "$build_root/python/dist" "$build_root/tests/.python-test-venv")"
eval "$python_venv_exports"
if test -z "${SIXEL_TEST_PYTHON:-}"; then
  echo "test-python: skipped because Python test virtualenv is unavailable"
  exit 0
fi

"$SIXEL_TEST_PYTHON" -m pip install --disable-pip-version-check --quiet pytest coverage
mkdir -p "$build_root/tests/_artifacts/python/pytest"
ARTIFACT_LOCAL_DIR="$build_root/tests/_artifacts/python/pytest" TOP_SRCDIR="$source_root" TOP_BUILDDIR="$build_root" LIBSIXEL_LIBDIR="$build_root/src" "$SIXEL_TEST_PYTHON" -m coverage run --source=libsixel_wheel -m pytest -q -o python_files='[0-9][0-9][0-9][0-9]_*.py' "$source_root/tests/bindings/python"
"$SIXEL_TEST_PYTHON" -m coverage lcov -o "$build_root/python-coverage.info"
python_cov_tmp="$build_root/python-coverage.info.tmp"
sed -E 's#^SF:.*site-packages/libsixel_wheel/#SF:python/libsixel/#' "$build_root/python-coverage.info" > "$python_cov_tmp"
mv "$python_cov_tmp" "$build_root/python-coverage.info"
echo "python coverage exported to $build_root/python-coverage.info"
''',
            'sh',
            python_for_tests_path,
            meson.project_source_root(),
            meson.project_build_root()],
  depends: test_deps)

run_target('test-ruby',
  command: [sh, '-c', '''
set -eu

ruby_bin="$1"
source_root="$2"
build_root="$3"

if test -z "$ruby_bin"; then
  echo "test-ruby: skipped because Ruby test interpreter is unavailable"
  exit 0
fi

ruby_venv_exports="$($source_root/build-aux/resolve-ruby-test-venv.sh 1 "$ruby_bin" "$build_root/ruby/dist" "$build_root/tests/.ruby-test-venv")"
eval "$ruby_venv_exports"
if test -z "${SIXEL_TEST_RUBY:-}"; then
  echo "test-ruby: skipped because Ruby test interpreter is unavailable"
  exit 0
fi

if test -n "${SIXEL_TEST_RUBY_GEM_HOME:-}"; then
  GEM_HOME="$SIXEL_TEST_RUBY_GEM_HOME" export GEM_HOME
  GEM_PATH="$SIXEL_TEST_RUBY_GEM_HOME" export GEM_PATH
fi
if test -n "${SIXEL_TEST_RUBYLIB:-}"; then
  if test -n "${RUBYLIB:-}"; then
    RUBYLIB="$SIXEL_TEST_RUBYLIB:$RUBYLIB" export RUBYLIB
  else
    RUBYLIB="$SIXEL_TEST_RUBYLIB" export RUBYLIB
  fi
fi

artifact_root="$build_root/tests/_artifacts/ruby/tap"
coverage_root="$build_root/tests/_artifacts/ruby/coverage"
coverage_runner="$source_root/tests/bindings/ruby/_coverage_runner.rb"
coverage_converter="$source_root/tests/bindings/ruby/_coverage_to_lcov.rb"
lcov_path="$build_root/ruby-coverage.info"
mkdir -p "$artifact_root"
rm -rf "$coverage_root"
mkdir -p "$coverage_root"
status=0
test_seq=0

for test_path in "$source_root/tests/bindings/ruby/"[0-9][0-9][0-9][0-9]_*.rb; do
  test_name="${test_path##*/}"
  test_name="${test_name%.rb}"
  test_seq=$((test_seq + 1))
  test_id="${test_name%%_*}"
  case "$test_id" in
    [0-9][0-9][0-9][0-9]) ;;
    *) test_id=t ;;
  esac
  artifact_dir="$artifact_root/$test_id-$test_seq"
  log_path="$artifact_root/$test_id-$test_seq.log"
  coverage_path="$coverage_root/$test_id-$test_seq.marshal"
  mkdir -p "$artifact_dir"
  echo "==> $test_name.rb"
  if ARTIFACT_LOCAL_DIR="$artifact_dir" TOP_SRCDIR="$source_root" TOP_BUILDDIR="$build_root" LIBSIXEL_LIBDIR="$build_root/src" "$SIXEL_TEST_RUBY" --disable-gems "$coverage_runner" "$test_path" "$coverage_path" >"$log_path" 2>&1; then
    tap_not_ok=0
    while IFS= read -r tap_line || test -n "$tap_line"; do
      case "$tap_line" in
        "not ok"|"not ok "*)
          tap_not_ok=1
          break
          ;;
      esac
    done < "$log_path"
    if test "$tap_not_ok" -ne 0; then
      echo "not ok - $test_name.rb (TAP not ok found)"
      sed -n '1,120p' "$log_path"
      status=1
    fi
  else
    echo "not ok - $test_name.rb (ruby exit code != 0)"
    sed -n '1,120p' "$log_path"
    status=1
  fi
done

"$SIXEL_TEST_RUBY" --disable-gems "$coverage_converter" "$coverage_root" "$lcov_path" "$source_root" || status=1
echo "ruby coverage exported to $lcov_path"

if test "$status" -ne 0; then
  exit "$status"
fi

echo "ruby TAP logs exported to $artifact_root"
''',
            'sh',
            ruby_for_tests_path,
            meson.project_source_root(),
            meson.project_build_root()],
  depends: test_deps)

run_target('test-perl',
  command: [sh, '-c', '''
set -eu

perl_bin="$1"
source_root="$2"
build_root="$3"

if test -z "$perl_bin"; then
  echo "test-perl: skipped because Perl test interpreter is unavailable"
  exit 0
fi

perl_venv_exports="$($source_root/build-aux/resolve-perl-test-venv.sh 1 "$perl_bin" "$source_root/perl" "$build_root/src" "$build_root/tests/.perl-test-venv")"
eval "$perl_venv_exports"
if test -z "${SIXEL_TEST_PERL:-}"; then
  echo "test-perl: skipped because Perl test interpreter is unavailable"
  exit 0
fi
if test -z "${SIXEL_TEST_PERL_CPANM:-}"; then
  echo "test-perl: skipped because cpanm is unavailable for Perl test venv"
  exit 0
fi
if test -n "${SIXEL_TEST_PERL5LIB:-}"; then
  if test -n "${PERL5LIB:-}"; then
    PERL5LIB="$SIXEL_TEST_PERL5LIB:$PERL5LIB" export PERL5LIB
  else
    PERL5LIB="$SIXEL_TEST_PERL5LIB" export PERL5LIB
  fi
fi
if test -n "${SIXEL_TEST_PERL_LOCAL_LIB_ROOT:-}"; then
  PERL_LOCAL_LIB_ROOT="$SIXEL_TEST_PERL_LOCAL_LIB_ROOT" export PERL_LOCAL_LIB_ROOT
fi
if test -n "${SIXEL_TEST_PERL_MB_OPT:-}"; then
  PERL_MB_OPT="$SIXEL_TEST_PERL_MB_OPT" export PERL_MB_OPT
fi
if test -n "${SIXEL_TEST_PERL_MM_OPT:-}"; then
  PERL_MM_OPT="$SIXEL_TEST_PERL_MM_OPT" export PERL_MM_OPT
fi
if test -n "${SIXEL_TEST_PERL_LOCAL_LIB_ROOT:-}"; then
  PERL_CPANM_HOME="$SIXEL_TEST_PERL_LOCAL_LIB_ROOT/.cpanm" export PERL_CPANM_HOME
  mkdir -p "$PERL_CPANM_HOME"
fi

"$SIXEL_TEST_PERL" "$SIXEL_TEST_PERL_CPANM" --quiet --notest --skip-satisfied --local-lib-contained "$SIXEL_TEST_PERL_LOCAL_LIB_ROOT" Devel::Cover
cover_bin="$SIXEL_TEST_PERL_LOCAL_LIB_ROOT/bin/cover"
if test ! -x "$cover_bin"; then
  echo "test-perl: expected cover executable was not found at $cover_bin" >&2
  exit 1
fi

artifact_root="$build_root/tests/_artifacts/perl/tap"
coverage_root="$build_root/tests/_artifacts/perl/coverage"
coverage_converter="$source_root/tests/bindings/perl/_coverage_to_lcov.pl"
lcov_path="$build_root/perl-coverage.info"
mkdir -p "$artifact_root"
rm -rf "$coverage_root"
mkdir -p "$coverage_root"
status=0
test_seq=0

for test_path in "$source_root/tests/bindings/perl/"[0-9][0-9][0-9][0-9]_*.pl; do
  test_name=$(basename "$test_path" .pl)
  test_seq=$((test_seq + 1))
  test_id="${test_name%%_*}"
  case "$test_id" in
    [0-9][0-9][0-9][0-9]) ;;
    *) test_id=t ;;
  esac
  artifact_dir="$artifact_root/$test_id-$test_seq"
  log_path="$artifact_root/$test_id-$test_seq.log"
  mkdir -p "$artifact_dir"
  echo "==> $test_name.pl"
  if ARTIFACT_LOCAL_DIR="$artifact_dir" TOP_SRCDIR="$source_root" TOP_BUILDDIR="$build_root" LIBSIXEL_LIBDIR="$build_root/src" "$SIXEL_TEST_PERL" -MDevel::Cover=-db,$coverage_root,-silent,1 "$test_path" >"$log_path" 2>&1; then
    if grep -Eq '^not ok([[:space:]]|$)' "$log_path"; then
      echo "not ok - $test_name.pl (TAP not ok found)"
      sed -n '1,120p' "$log_path"
      status=1
    fi
  else
    echo "not ok - $test_name.pl (perl exit code != 0)"
    sed -n '1,120p' "$log_path"
    status=1
  fi
done

"$cover_bin" "$coverage_root" -silent 1 > /dev/null 2>&1 || status=1
"$SIXEL_TEST_PERL" "$coverage_converter" "$coverage_root" "$lcov_path" "$source_root" "$SIXEL_TEST_PERL_LOCAL_LIB_ROOT" || status=1
echo "perl coverage exported to $lcov_path"

if test "$status" -ne 0; then
  exit "$status"
fi

echo "perl TAP logs exported to $artifact_root"
''',
            'sh',
            perl_for_tests_path,
            meson.project_source_root(),
            meson.project_build_root()],
  depends: test_deps)

run_target('test-php',
  command: [sh, '-c', '''
set -eu

php_bin="$1"
source_root="$2"
build_root="$3"

if test -z "$php_bin"; then
  echo "test-php: skipped because PHP test interpreter is unavailable"
  exit 0
fi

php_venv_exports="$($source_root/build-aux/resolve-php-test-venv.sh 1 "$php_bin" "$build_root/php/dist" "$build_root/tests/.php-test-venv")"
eval "$php_venv_exports"
if test -z "${SIXEL_TEST_PHP:-}"; then
  echo "test-php: failed because venv PHP interpreter is unavailable (system fallback is disabled)" >&2
  exit 1
fi
if test -z "${SIXEL_TEST_PHPDBG:-}"; then
  echo "test-php: failed because phpdbg is unavailable in the PHP test venv" >&2
  exit 1
fi
if test -z "${SIXEL_TEST_PHP_BINDING_ROOT:-}" || test -z "${SIXEL_TEST_PHP_LIBPATH:-}"; then
  echo "test-php: failed because packaged PHP binding payload is unavailable in the venv" >&2
  exit 1
fi

status=0
artifact_root="$build_root/tests/_artifacts/php/tap"
coverage_root="$build_root/tests/_artifacts/php/coverage"
coverage_runner="$source_root/tests/bindings/php/_coverage_runner.php"
coverage_converter="$source_root/tests/bindings/php/_coverage_to_lcov.php"
lcov_path="$build_root/php-coverage.info"
mkdir -p "$artifact_root"
rm -rf "$coverage_root"
mkdir -p "$coverage_root"
test_seq=0

for test_path in "$source_root/tests/bindings/php/"[0-9][0-9][0-9][0-9]_*.php; do
  test_name=$(basename "$test_path" .php)
  test_seq=$((test_seq + 1))
  test_id="${test_name%%_*}"
  case "$test_id" in
    [0-9][0-9][0-9][0-9]) ;;
    *) test_id=t ;;
  esac
  artifact_dir="$artifact_root/$test_id-$test_seq"
  log_path="$artifact_root/$test_id-$test_seq.log"
  coverage_path="$coverage_root/$test_id-$test_seq.json"
  mkdir -p "$artifact_dir"
  echo "==> $test_name.php"
  if ARTIFACT_LOCAL_DIR="$artifact_dir" TOP_SRCDIR="$source_root" TOP_BUILDDIR="$build_root" LIBSIXEL_LIBDIR="$SIXEL_TEST_PHP_LIBDIR" LIBSIXEL_LIBPATH="$SIXEL_TEST_PHP_LIBPATH" SIXEL_TEST_PHP_BINDING_ROOT="$SIXEL_TEST_PHP_BINDING_ROOT" "$SIXEL_TEST_PHPDBG" -d ffi.enable=true -qrr "$coverage_runner" "$test_path" "$coverage_path" >"$log_path" 2>&1; then
    if grep -Eq '^not ok([[:space:]]|$)' "$log_path"; then
      echo "not ok - $test_name.php (TAP not ok found)"
      sed -n '1,120p' "$log_path"
      status=1
    fi
  else
    echo "not ok - $test_name.php (phpdbg exit code != 0)"
    sed -n '1,120p' "$log_path"
    status=1
  fi
done

"$SIXEL_TEST_PHP" "$coverage_converter" "$coverage_root" "$lcov_path" "$source_root" || status=1
echo "php coverage exported to $lcov_path"

if test "$status" -ne 0; then
  exit "$status"
fi

echo "php TAP logs exported to $artifact_root"
''',
            'sh',
            php_for_tests_path,
            meson.project_source_root(),
            meson.project_build_root()],
  depends: test_deps)

staticcheck_cases = [
  [
    'staticcheck-staticcheck-suite-sync',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-staticcheck-suite-sync.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-tap-dispatch',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-tap-dispatch.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-suite-workers',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-suite-workers.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-suboption-image-coverage',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-suboption-image-coverage.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-source-reference-controls',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-source-reference-controls.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-c-header-modeline-controls',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-c-header-modeline-controls.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-c-source-batch-controls',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-c-source-batch-controls.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-actionlint',
    [meson.current_source_dir() / '_static/sh/staticcheck-actionlint.sh',
      meson.project_source_root(),
      actionlint_prog.found() ? actionlint_prog.full_path() : ''],
  ],
  [
    'staticcheck-shellcheck-cache-controls',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-shellcheck-cache-controls.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-shellcheck',
    [meson.current_source_dir() / '_static/sh/staticcheck-shellcheck.sh',
      meson.current_source_dir() / '_static/sh/shellcheck.sh',
      meson.project_source_root(),
      shellcheck_prog.found() ? shellcheck_prog.full_path() : ''],
  ],
  [
    'staticcheck-codespell',
    [meson.current_source_dir() / '_static/sh/staticcheck-codespell.sh',
      meson.project_source_root(),
      codespell_prog.found() ? codespell_prog.full_path() : ''],
  ],
  [
    'staticcheck-no-test-python',
    [meson.current_source_dir() / '_static/sh/staticcheck-no-test-python.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-python-compileall',
    [meson.current_source_dir() / '_static/sh/staticcheck-python-compileall.sh',
      meson.project_source_root(),
      python_for_tests_path],
  ],
  [
    'staticcheck-loader-cms-boundary',
    [meson.current_source_dir() / '_static/sh/staticcheck-loader-cms-boundary.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-private-includes',
    [meson.current_source_dir() / '_static/sh/staticcheck-private-includes.sh',
      meson.project_source_root(),
      python_for_tests_path],
  ],
  [
    'staticcheck-header-backend-layout',
    [meson.current_source_dir() / '_static/sh/staticcheck-header-backend-layout.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-src-no-direct-getenv',
    [meson.current_source_dir() / '_static/sh/staticcheck-src-no-direct-getenv.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-test-no-direct-getenv',
    [meson.current_source_dir() / '_static/sh/staticcheck-test-no-direct-getenv.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-c-ast',
    [meson.current_source_dir() / '_static/sh/staticcheck-c-ast.sh',
      meson.project_source_root(),
      python_for_tests_path,
      tree_sitter_c_staticcheck],
  ],
  [
    'staticcheck-c-size-max-header',
    [meson.current_source_dir() / '_static/sh/staticcheck-c-size-max-header.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-c-identifier-significant-length',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-c-identifier-significant-length.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-makefile-recipes',
    [meson.current_source_dir() / '_static/sh/staticcheck-makefile-recipes.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-makefile-generated-pairs',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-makefile-generated-pairs.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-src-makefile-dist-sources-sync',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-src-makefile-dist-sources-sync.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-wic-option-sources',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-wic-option-sources.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-meson-palette-sources',
    [meson.current_source_dir() / '_static/sh/staticcheck-meson-palette-sources.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-metal-source-literal-length',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-metal-source-literal-length.sh',
      meson.project_source_root()],
  ],
  [
    'buildcheck-webgpu-source-literal-length',
    [meson.current_source_dir()
      / '_static/sh/buildcheck-webgpu-source-literal-length.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-vulkan-source-literal-length',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-vulkan-source-literal-length.sh',
      meson.project_source_root(), python3.full_path(),
      meson.project_source_root() / 'tools/embed-shader.py'],
  ],
  [
    'staticcheck-amalgamation-static-symbols',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-amalgamation-static-symbols.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-suboption-registry',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-suboption-registry.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-gperf-generated-undefs',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-gperf-generated-undefs.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-public-compat',
    [meson.current_source_dir() / '_static/sh/staticcheck-public-compat.sh',
      meson.project_source_root(),
      meson.project_build_root()],
  ],
  [
    'staticcheck-6cells-idl-sync',
    [meson.current_source_dir() / '_static/sh/staticcheck-6cells-idl-sync.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-6cells-contract-attrs',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-6cells-contract-attrs.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-frame-post187-export-guard',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-frame-post187-export-guard.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-frame-instantiation-boundary',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-frame-instantiation-boundary.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-filter-vtbl-boundary',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-filter-vtbl-boundary.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-output-instantiation-boundary',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-output-instantiation-boundary.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-chunk-component-boundary',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-chunk-component-boundary.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-palette-component-boundary',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-palette-component-boundary.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-chunk-factory-vtbl-guard',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-chunk-factory-vtbl-guard.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-chunk-source-path-format-guard',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-chunk-source-path-format-guard.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-frombmp-chunk-view-bind',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-frombmp-chunk-view-bind.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-deprecated-diagnostic-guard',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-deprecated-diagnostic-guard.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-timeline-logging-boundary',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-timeline-logging-boundary.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-kmedoids-suboption-env-sync',
    [meson.current_source_dir() / '_static/sh/staticcheck-kmedoids-suboption-env-sync.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-kcenter-suboption-env-sync',
    [meson.current_source_dir() / '_static/sh/staticcheck-kcenter-suboption-env-sync.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-completion-medoids-tokens',
    [meson.current_source_dir() / '_static/sh/staticcheck-completion-medoids-tokens.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-kmeans-suboption-env-sync',
    [meson.current_source_dir() / '_static/sh/staticcheck-kmeans-suboption-env-sync.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-dither-policy-create-analyzer-guard-sync',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-dither-policy-create-analyzer-guard-sync.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-dither-positional-macro-guarded-locals',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-dither-positional-macro-guarded-locals.sh',
      meson.project_source_root()],
  ],
  [
    'buildcheck-dither-policy-warning-compile',
    [meson.current_source_dir()
      / '_static/sh/buildcheck-dither-policy-warning-compile.sh',
      meson.project_source_root(),
      meson.project_build_root()],
  ],
  [
    'staticcheck-binding-loader-setopt-sync',
    [meson.current_source_dir() / '_static/sh/staticcheck-binding-loader-setopt-sync.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-build-doc-configure-help',
    [meson.current_source_dir() / '_static/sh/staticcheck-build-doc-configure-help.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-build-doc-meson-options',
    [meson.current_source_dir() / '_static/sh/staticcheck-build-doc-meson-options.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-help-quantize-source-contract',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-help-quantize-source-contract.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-help-sixel2png-source-contract',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-help-sixel2png-source-contract.sh',
      meson.project_source_root()],
  ],
  [
    'buildcheck-docs-sixel2png-help-vs-man',
    [meson.current_source_dir()
      / '_static/sh/buildcheck-docs-sixel2png-help-vs-man.sh',
      meson.project_source_root(),
      meson.project_build_root()],
  ],
  [
    'staticcheck-docs-bash-vs-zsh-completion',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-docs-bash-vs-zsh-completion.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-docs-envvars-help-table',
    [meson.current_source_dir() / '_static/sh/staticcheck-docs-envvars-help-table.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-docs-github-math',
    [meson.current_source_dir() / '_static/sh/staticcheck-docs-github-math.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-doc-types-inventory',
    [meson.current_source_dir() / '_static/sh/staticcheck-doc-types-inventory.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-accel-ledger',
    [meson.current_source_dir() / '_static/sh/staticcheck-accel-ledger.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-accel-ledger-controls',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-accel-ledger-controls.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-avx-vector-params',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-avx-vector-params.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-docs-dist-sync',
    [meson.current_source_dir() / '_static/sh/staticcheck-docs-dist-sync.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-docs-length-limits',
    [meson.current_source_dir() / '_static/sh/staticcheck-docs-length-limits.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-doc-test-links',
    [meson.current_source_dir() / '_static/sh/staticcheck-doc-test-links.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-test-plan-links',
    [meson.current_source_dir() / '_static/sh/staticcheck-test-plan-links.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-ci-doc-public-surface',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-ci-doc-public-surface.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-c-header-modeline',
    [meson.current_source_dir() / '_static/sh/staticcheck-c-header-modeline.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-aborttrace-wine-skip',
    [meson.current_source_dir()
      / '_static/sh/staticcheck-aborttrace-wine-skip.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-test-plan-single',
    [meson.current_source_dir() / '_static/sh/staticcheck-test-plan-single.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-test-executable',
    [meson.current_source_dir() / '_static/sh/staticcheck-test-executable.sh',
      meson.project_source_root(), python_for_tests_path],
  ],
  [
    'staticcheck-artifact-local-dir-mkdir',
    [meson.current_source_dir() / '_static/sh/staticcheck-artifact-local-dir-mkdir.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-test-runner-dllexport',
    [meson.current_source_dir() / '_static/sh/staticcheck-test-runner-dllexport.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-test-no-grep-awk',
    [meson.current_source_dir() / '_static/sh/staticcheck-test-no-grep-awk.sh',
      meson.project_source_root()],
  ],
  [
    'staticcheck-test-pattern-match',
    [meson.current_source_dir() / '_static/sh/staticcheck-test-pattern-match.sh',
      meson.project_source_root(), python_for_tests_path],
  ],
  [
    'staticcheck-test-no-for-until',
    [meson.current_source_dir() / '_static/sh/staticcheck-test-no-for-until.sh',
      meson.project_source_root()],
  ],
]

foreach static_case : staticcheck_cases
  run_target(static_case[0], command: [sh] + static_case[1])
endforeach

# These audits inspect stored expectations without invoking the built library.
foreach oracle_case : [
  ['staticcheck-png-color-oracles', 'png'],
  ['staticcheck-tiff-uint16-oracles', 'uint16'],
]
  if get_option('staticcheck_image_audits')
    run_target(oracle_case[0], command: [
      python_for_tests_path,
      meson.project_source_root() / 'tools/verify_color_oracles.py',
      '--source-root', meson.project_source_root(),
      '--kind', oracle_case[1],
    ])
  else
    run_target(oracle_case[0], command: [
      sh, '-c', 'echo "SKIP $1: image audits are disabled"',
      'staticcheck-oracle', oracle_case[0],
    ])
  endif
endforeach

run_target('staticcheck-png-cms-matrix',
  command: [sh, meson.current_source_dir() / '_static/sh/staticcheck-png-cms-matrix.sh',
    meson.project_source_root(), python_for_tests_path],
  env: staticcheck_image_env)

# Header generation is sufficient for either stage in a fresh build tree.
foreach stage : ['staticcheck', 'buildcheck']
  run_target(stage,
    depends: sixcells_h,
    env: staticcheck_image_env,
    command: [
      sh,
      meson.current_source_dir() / '_static/sh/staticcheck-suite.sh', stage,
      meson.project_source_root(),
      meson.project_build_root(),
      actionlint_prog.found() ? actionlint_prog.full_path() : '',
      meson.current_source_dir() / '_static/sh/shellcheck.sh',
      shellcheck_prog.found() ? shellcheck_prog.full_path() : '',
      codespell_prog.found() ? codespell_prog.full_path() : '',
      python_for_tests_path,
      tree_sitter_c_staticcheck,
    ])
endforeach
