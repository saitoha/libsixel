# Editing the embedded Node initializer must relink the executable.
EXTRA_progressive_study_DEPENDENCIES = $(SIXEL_EMSCRIPTEN_STDIO)
EXTRA_jpegref_DEPENDENCIES = $(SIXEL_EMSCRIPTEN_STDIO)

if COND_GCOV
MAYBE_COVERAGE = --coverage
endif
if CFLAGS_HAVE_COVERAGE
MAYBE_COVERAGE = --coverage
endif

bin_SCRIPTS = libsixel-config

if WANT_THUMBNAILER
bin_SCRIPTS += sixel-thumbnailer
endif

noinst_PROGRAMS = lso-timer progressive-study
# Build with the build-machine compiler, not the cross-target compiler.
if BUILD_TEST_COMPARE
noinst_DATA = compare/cmp$(SIXEL_COMPARE_EXEEXT)
endif
CLEANFILES = compare/cmp compare/cmp.exe compare.obj \
    compare/cmp.pdb compare/cmp.ilk compare/cmp.exe.manifest
compare/cmp$(SIXEL_COMPARE_EXEEXT): $(srcdir)/compare.c Makefile
	$(AM_V_at)$(MKDIR_P) compare
	$(AM_V_CC)$(CC_FOR_BUILD) $(CFLAGS_FOR_BUILD) -o $@ $(srcdir)/compare.c

EXTRA_PROGRAMS =
if BUILD_LSO_TIMEOUT
noinst_PROGRAMS += lso-timeout
endif

EXTRA_DIST = libsixel-config.in \
             compare.c compare/meson.build \
             gen_completion_embed.py \
             check_test_times.py \
             tap-timeout-retry.py \
             reproduce_progressive_study.py \
             check_tap_executable.py \
             verify_color_oracles.py \
             generate_color_fixtures.py \
             generate_jpeg_process_tests.py \
             generate_cg_indexed_fixtures.py \
             generate_jpeg_cmyk_tests.py \
             generate_builtin_jpeg_icc_tests.py \
             generate_jpeg_precision_tests.py \
             generate_cli_color_fixtures.py \
             generate_png_chrm_fixtures.py \
             generate_png_arithmetic_tests.py \
             generate_tiff_fixtures.py \
             generate_tiff_icc_tests.py \
             generate_tiff_lab16_tests.py \
             generate_tiff_lab_linear_tests.py \
             generate_tiff_device_tests.py \
    generate_tiff_lab_layout_tests.py \
    generate_tiff_logluv_tests.py \
    generate_tiff_float_tests.py \
    generate_tiff_managed_fixtures.py \
    generate_tiff_byte_fixtures.py \
    generate_tiff_alpha_fixtures.py \
    generate_tiff_legacy_fixtures.py \
    generate_tiff_ycbcr_tests.py \
    generate_tiff_separate16_fixtures.py \
    generate_tiff_layout_fixtures.py \
    tiff_managed_reference.py \
             generate_lcms_input_tests.py \
             generate_colorsync_lab_tests.py \
             generate_colorsync_gray_tests.py \
             generate_colorsync_channel_tests.py \
             generate_profile_format_tests.py \
             generate_builtin_device_tests.py \
             generate_lcms_alias_tests.py \
             verify_jpeg_color_source.c \
             verify_jpeg_cmyk_source.c \
             build-docs \
             docs/doc-types.tsv \
             docs/length-limits.tsv \
             docs/mkdocs_hooks.py \
             docs/requirements.txt \
             quicklook-extension.bash \
             sixel-thumbnailer \
             update-mime-database.sh \
             update-gdk-pixbuf-cache.sh \
             libsixel-thumbnailer.thumbnailer \
	             sixel.xml \
	             gen_completion_embed.awk \
	             gen_6cells_h.awk \
	             gen_factory_classid_gperf.awk \
	             gen_serviceid_gperf.awk \
	             gen-amalgamation.sh \
	             timer.c \
             lso-timeout.c \
             lso-child-time.h \
             child-time/meson.build \
             jpegref.c \
             ls-action-summarize \
             ls-summarize \
             check_crop_resize_measurements.py \
             check_resampling_measurements.py \
             check_dither_policy_measurements.py \
             check_dither_spectrum_measurements.py \
             check_makefile_generated_pairs.sh \
             check_lookup_policy_measurements.py \
             check_merge_policy_measurements.py \
             check_merge_policy_reachability.py \
             check_pixelformat_precision_measurements.py \
             check_precision_measurements.py \
             check_quantize_model_measurements.py \
             check_snap_policy_measurements.py \
             check_threading_measurements.py \
             check_working_colorspace_measurements.py \
             generate_crop_resize_policy_path.py \
             generate_resampling_exact_fixtures.py \
             plot_cover_policy_figures.py \
             plot_crop_resize_measurements.py \
             plot_resampling_measurements.py \
             plot_resampling_theory.py \
             plot_dither_policy_measurements.py \
             plot_dither_spectrum_measurements.py \
             plot_lookup_policy_acceleration.py \
             plot_quality_curve.py \
             plot_lookup_policy_quality.sh \
             plot_lookup_policy_speed.py \
             plot_merge_policy_measurements.py \
             plot_merge_policy_reachability.py \
             plot_pixelformat_precision_measurements.py \
             plot_precision_measurements.py \
             plot_quantize_model_measurements.py \
             plot_snap_policy_measurements.py \
             plot_threading_measurements.py \
             plot_working_colorspace_measurements.py \
             measure-gpu-kmeans.sh \
             reproduce_lookup_policy_acceleration.sh \
             reproduce_cover_policy_figures.sh \
             reproduce_crop_resize_measurements.sh \
             reproduce_resampling_measurements.sh \
             reproduce_dither_policy_measurements.sh \
             reproduce_dither_spectrum_measurements.sh \
             reproduce_lookup_policy_measurements.sh \
             reproduce_merge_policy_measurements.sh \
             reproduce_merge_policy_reachability.sh \
             reproduce_pixelformat_precision_measurements.sh \
             reproduce_precision_measurements.sh \
             reproduce_quantize_model_measurements.sh \
             reproduce_snap_policy_measurements.sh \
             reproduce_threading_measurements.sh \
             reproduce_working_colorspace_measurements.sh \
             snap_policy_suite.json \
             timeline.py

if HAVE_JPEG
EXTRA_PROGRAMS += jpegref
jpegref_SOURCES = $(srcdir)/jpegref.c
jpegref_CPPFLAGS = $(AM_CPPFLAGS) $(LIBJPEG_CFLAGS)
jpegref_CFLAGS = $(CFLAGS) $(AM_CFLAGS) $(MAYBE_COVERAGE)
jpegref_LDFLAGS = $(MAYBE_COVERAGE)
jpegref_LDADD = $(LIBJPEG_LIBS)
endif

progressive_study_SOURCES = progressive-study.c
progressive_study_CPPFLAGS = $(AM_CPPFLAGS) -I$(top_builddir)/include \
    -I$(top_srcdir)/include -I$(top_srcdir)
progressive_study_CFLAGS = $(AM_CFLAGS) $(MAYBE_COVERAGE)
progressive_study_LDFLAGS = $(MAYBE_COVERAGE)
progressive_study_LDADD = $(top_builddir)/src/libsixel.la -lm \
    $(LIBCURL_LIBS) $(WINHTTP_LIBS) $(LIBPNG_LIBS) $(LIBTIFF_LIBS) \
    $(LIBJPEG_LIBS) $(LCMS2_LIBS) $(LIBWEBP_LIBS) $(GDK_PIXBUF_LIBS) \
    $(GD_LIBS) $(WIC_LIBS) $(COREGRAPHICS_LIBS) $(QUICKLOOK_LIBS) \
    $(METAL_LIBS) $(CLIPBOARD_LIBS) @THREAD_LIBS@
if OPENVMS_GNV
progressive_study_LINK = $(SHELL) $(top_srcdir)/openvms/gnv-link-program.sh -o $@
else
progressive_study_LINK = $(LIBTOOL) $(AM_V_lt) --tag=CC $(AM_LIBTOOLFLAGS) \
    $(LIBTOOLFLAGS) --mode=link $(CCLD) $(progressive_study_CFLAGS) \
    $(CFLAGS) $(progressive_study_LDFLAGS) $(LDFLAGS) -o $@
endif

lso_timer_SOURCES = timer.c
lso_timer_LDADD = $(CLOCK_GETTIME_LIBS)
lso_timer_CFLAGS = $(AM_CFLAGS)
# Automake emits the link rule unconditionally, so a _LINK defined only
# in one branch leaves the variable empty everywhere else and make then
# tries to run the first object file as a command.  Spell out the
# default for the other branch.
if OPENVMS_GNV
lso_timer_LINK = $(SHELL) $(top_srcdir)/openvms/gnv-link-program.sh -o $@
else
lso_timer_LINK = $(LIBTOOL) $(AM_V_lt) --tag=CC $(AM_LIBTOOLFLAGS) \
	$(LIBTOOLFLAGS) --mode=link $(CCLD) $(lso_timer_CFLAGS) \
	$(CFLAGS) $(lso_timer_LDFLAGS) $(LDFLAGS) -o $@
endif
if BUILD_LSO_TIMEOUT
lso_timeout_SOURCES = lso-timeout.c lso-child-time.h
lso_timeout_LDADD = $(CLOCK_GETTIME_LIBS)
lso_timeout_CFLAGS = $(AM_CFLAGS)
if OPENVMS_GNV
lso_timeout_LINK = $(SHELL) $(top_srcdir)/openvms/gnv-link-program.sh -o $@
else
lso_timeout_LINK = $(LIBTOOL) $(AM_V_lt) --tag=CC $(AM_LIBTOOLFLAGS) \
	$(LIBTOOLFLAGS) --mode=link $(CCLD) $(lso_timeout_CFLAGS) \
	$(CFLAGS) $(lso_timeout_LDFLAGS) $(LDFLAGS) -o $@
endif
endif

# Keep this recipe tab-indented; GNU make requires tabs for commands.
install-data-hook:
	@WANT_THUMBNAILER_TRUE@    @for dest in "$(DESTDIR)$(datadir)/thumbnailers"; do \
	@WANT_THUMBNAILER_TRUE@      $(MKDIR_P) "$$dest" && \
	@WANT_THUMBNAILER_TRUE@      $(INSTALL_DATA) "$(srcdir)/libsixel-thumbnailer.thumbnailer" "$$dest/"; \
	@WANT_THUMBNAILER_TRUE@    done
	@WANT_THUMBNAILER_TRUE@    @for dest in "$(DESTDIR)$(datadir)/mime/packages"; do \
	@WANT_THUMBNAILER_TRUE@      $(MKDIR_P) "$$dest" && \
	@WANT_THUMBNAILER_TRUE@      $(INSTALL_DATA) "$(srcdir)/sixel.xml" "$$dest/"; \
	@WANT_THUMBNAILER_TRUE@    done
	@WANT_THUMBNAILER_TRUE@    @if test -n "$(UPDATE_MIME_DATABASE)"; then \
	@WANT_THUMBNAILER_TRUE@      $(SHELL) "$(top_srcdir)/tools/update-mime-database.sh" "$(UPDATE_MIME_DATABASE)" "$(datadir)" install; \
	@WANT_THUMBNAILER_TRUE@    fi
	@WANT_THUMBNAILER_FALSE@    @:

# Keep this recipe tab-indented; GNU make requires tabs for commands.
uninstall-hook:
	@WANT_THUMBNAILER_TRUE@    @for dest in "$(DESTDIR)$(datadir)/thumbnailers"; do \
	@WANT_THUMBNAILER_TRUE@      rm -f "$$dest/libsixel-thumbnailer.thumbnailer"; \
	@WANT_THUMBNAILER_TRUE@    done
	@WANT_THUMBNAILER_TRUE@    @for dest in "$(DESTDIR)$(datadir)/mime/packages"; do \
	@WANT_THUMBNAILER_TRUE@      rm -f "$$dest/sixel.xml"; \
	@WANT_THUMBNAILER_TRUE@    done
	@WANT_THUMBNAILER_TRUE@    @if test -n "$(UPDATE_MIME_DATABASE)"; then \
	@WANT_THUMBNAILER_TRUE@      $(SHELL) "$(top_srcdir)/tools/update-mime-database.sh" "$(UPDATE_MIME_DATABASE)" "$(datadir)" uninstall; \
	@WANT_THUMBNAILER_TRUE@    fi
	@WANT_THUMBNAILER_FALSE@    @:

include $(top_srcdir)/build-aux/dependency-bootstrap.am
