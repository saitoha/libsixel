
srcdir = @srcdir@
top_srcdir = @top_srcdir@
VPATH = @srcdir@
prefix = @prefix@
exec_prefix = @exec_prefix@
top_builddir = @top_builddir@
builddir = @builddir@

SIXEL_SHEBANG_FILE = @SIXEL_SHEBANG_FILE@
SIXEL_SHEBANG_HELPER = $(top_srcdir)/build-aux/sixel-apply-shebang.sh

# Metal text is translated into build-tree C literals, not runtime files.
SIXEL_METAL_INPUTS = \
    $(srcdir)/dither-policy-lso2-metal-8bit.metal \
    $(srcdir)/dither-policy-fs-metal-8bit.metal \
    $(srcdir)/dither-policy-atkinson-metal-8bit.metal \
    $(srcdir)/dither-policy-jajuni-metal-8bit.metal \
    $(srcdir)/dither-policy-stucki-metal-8bit.metal \
    $(srcdir)/dither-policy-burkes-metal-8bit.metal \
    $(srcdir)/dither-policy-sierra1-metal-8bit.metal \
    $(srcdir)/dither-policy-sierra2-metal-8bit.metal \
    $(srcdir)/dither-policy-sierra3-metal-8bit.metal \
    $(srcdir)/retained-plane-gpu.metal \
    $(srcdir)/filter-sample-gpu.metal \
    $(srcdir)/filter-sample-metal-float32.metal \
    $(srcdir)/palette-heckbert-metal-float32.metal \
    $(srcdir)/palette-kmeans-metal-float32.metal \
    $(srcdir)/palette-apply-metal-float32-grid.metal \
    $(srcdir)/palette-apply-metal-float32-cache.metal \
    $(srcdir)/lookup-policy-6bit-metal-8bit-resident.metal \
    $(srcdir)/filter-colors-metal-float32.metal \
    $(srcdir)/decoder-gpu.metal \
    $(srcdir)/encoder-body-gpu.metal \
    $(srcdir)/lookup-policy-ordered-metal-8bit.metal \
    $(srcdir)/lookup-policy-none-metal-8bit-fractional.metal \
    $(srcdir)/lookup-policy-eytzinger-metal-8bit-fractional.metal \
    $(srcdir)/lookup-policy-gridlut-metal-8bit-fractional.metal \
    $(srcdir)/lookup-policy-blockcull-metal-8bit-fractional.metal \
    $(srcdir)/lookup-policy-5bit-metal-8bit-fractional.metal \
    $(srcdir)/lookup-policy-6bit-metal-8bit-fractional.metal \
    $(srcdir)/lookup-policy-fhedt-metal-8bit-fractional.metal \
    $(srcdir)/lookup-policy-delaunay-metal-8bit-fractional.metal \
    $(srcdir)/lookup-policy-vptree-metal-8bit.metal \
    $(srcdir)/lookup-policy-rbc-metal-8bit.metal \
    $(srcdir)/lookup-policy-mahalanobis-metal-8bit.metal \
    $(srcdir)/lookup-policy-certlut-metal-8bit-apply.metal \
    $(srcdir)/lookup-policy-certlut-metal-8bit.metal \
    $(srcdir)/palette-heckbert-gpu.metal \
    $(srcdir)/palette-ward.metal \
    $(srcdir)/palette-ward-resident.metal \
    $(srcdir)/palette-kmeans-metal-8bit-resident.metal \
    $(srcdir)/gpu-palette-metal-8bit-legacy-types.metal \
    $(srcdir)/gpu-palette-metal-8bit-legacy-query.metal \
    $(srcdir)/lookup-policy-gridlut-metal-8bit.metal \
    $(srcdir)/lookup-policy-delaunay-metal-8bit.metal \
    $(srcdir)/lookup-policy-eytzinger-metal-8bit.metal \
    $(srcdir)/lookup-policy-fhedt-metal-8bit-query.metal \
    $(srcdir)/lookup-policy-5bit-metal-8bit-query.metal \
    $(srcdir)/lookup-policy-6bit-metal-8bit-query.metal \
    $(srcdir)/gpu-palette-metal-8bit-legacy-pixel.metal \
    $(srcdir)/dither-policy-none-metal-float32.metal \
    $(srcdir)/lookup-policy-5bit-metal-float32.metal \
    $(srcdir)/lookup-policy-6bit-metal-float32.metal \
    $(srcdir)/lookup-policy-certlut-metal-float32.metal \
    $(srcdir)/lookup-policy-eytzinger-metal-float32.metal \
    $(srcdir)/lookup-policy-vptree-metal-float32.metal \
    $(srcdir)/lookup-policy-rbc-metal-float32.metal \
    $(srcdir)/lookup-policy-mahalanobis-metal-float32.metal \
    $(srcdir)/lookup-policy-delaunay-metal-float32.metal \
    $(srcdir)/lookup-policy-fhedt-metal-float32.metal \
    $(srcdir)/lookup-policy-delaunay-metal-float32-dither.metal \
    $(srcdir)/lookup-policy-gridlut-metal-float32.metal \
    $(srcdir)/lookup-policy-ordered-metal-float32.metal \
    $(srcdir)/lookup-policy-blockcull-metal-float32.metal \
    $(srcdir)/lookup-policy-blockcull-metal-float32-query.metal \
    $(srcdir)/dither-policy-a-dither-metal-float32.metal \
    $(srcdir)/dither-policy-x-dither-metal-float32.metal \
    $(srcdir)/dither-policy-bluenoise-metal-float32.metal \
    $(srcdir)/dither-policy-fs-metal-float32.metal \
    $(srcdir)/dither-policy-atkinson-metal-float32.metal \
    $(srcdir)/dither-policy-jajuni-metal-float32.metal \
    $(srcdir)/dither-policy-stucki-metal-float32.metal \
    $(srcdir)/dither-policy-burkes-metal-float32.metal \
    $(srcdir)/dither-policy-sierra1-metal-float32.metal \
    $(srcdir)/dither-policy-sierra2-metal-float32.metal \
    $(srcdir)/dither-policy-sierra3-metal-float32.metal \
    $(srcdir)/dither-policy-lso2-metal-float32.metal \
    $(srcdir)/lookup-policy-none-metal-8bit-apply.metal \
    $(srcdir)/lookup-policy-5bit-metal-8bit-apply.metal \
    $(srcdir)/lookup-policy-6bit-metal-8bit-apply.metal \
    $(srcdir)/lookup-policy-fhedt-metal-8bit-apply.metal \
    $(srcdir)/lookup-policy-eytzinger-metal-8bit-apply.metal \
    $(srcdir)/lookup-policy-gridlut-metal-8bit-apply.metal \
    $(srcdir)/lookup-policy-delaunay-metal-8bit-apply.metal \
    $(srcdir)/lookup-policy-blockcull-metal-8bit-apply.metal \
    $(srcdir)/lookup-policy-blockcull-metal-8bit-scan.metal \
    $(srcdir)/gpu-dequant-fast4.metal \
    $(srcdir)/gpu-ycbcr.metal \
    $(srcdir)/lookup-policy-none-metal-8bit-gemm.metal \
    $(srcdir)/lookup-policy-blockcull-metal-8bit.metal \
    $(srcdir)/lookup-policy-fhedt-metal-8bit.metal \
    $(srcdir)/lookup-policy-5bit-metal-8bit.metal \
    $(srcdir)/lookup-policy-6bit-metal-8bit.metal \
    $(srcdir)/dither-policy-none-metal-8bit-prefix.metal \
    $(srcdir)/dither-policy-none-metal-8bit-body.metal \
    $(srcdir)/dither-policy-none-metal-8bit-query.metal \
    $(srcdir)/dither-policy-a-dither-gpu-prefix.metal \
    $(srcdir)/dither-policy-a-dither-gpu.metal \
    $(srcdir)/dither-policy-a-dither-gpu-query.metal \
    $(srcdir)/dither-policy-x-dither-gpu-prefix.metal \
    $(srcdir)/dither-policy-x-dither-gpu.metal \
    $(srcdir)/dither-policy-x-dither-gpu-query.metal \
    $(srcdir)/dither-policy-bluenoise-gpu-prefix.metal \
    $(srcdir)/dither-policy-bluenoise-gpu.metal \
    $(srcdir)/dither-policy-bluenoise-gpu-query.metal
SIXEL_METAL_FRAGMENTS = $(patsubst $(srcdir)/%.metal,generated-metal/%-shader.inc.h,$(SIXEL_METAL_INPUTS))
# The "vulkan.lookup-rgb8.v1" programs. Every GLSL chunk is embedded as
# text: the runtime composes consumer prefix, lookup policy and consumer
# body, and that exact text identifies the program. With glslc the whole
# (consumer x policy) matrix and every policy builder is also compiled to
# SPIR-V; libshaderc compiles any other composition at runtime.
SIXEL_VULKAN_BUILDER_PREFIX = $(srcdir)/gpu-lookup-builder-prefix.glsl
SIXEL_VULKAN_POLICIES = $(srcdir)/lookup-policy-none-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-fhedt-gpu.glsl \
    $(srcdir)/lookup-policy-5bit-gpu.glsl \
    $(srcdir)/lookup-policy-6bit-gpu.glsl \
    $(srcdir)/lookup-policy-eytzinger-gpu.glsl \
    $(srcdir)/lookup-policy-ordered-gpu.glsl \
    $(srcdir)/lookup-policy-vptree-gpu.glsl \
    $(srcdir)/lookup-policy-rbc-gpu.glsl \
    $(srcdir)/lookup-policy-mahalanobis-gpu.glsl \
    $(srcdir)/lookup-policy-certlut-gpu.glsl \
    $(srcdir)/lookup-policy-gridlut-gpu.glsl \
    $(srcdir)/lookup-policy-blockcull-gpu.glsl \
    $(srcdir)/lookup-policy-delaunay-gpu.glsl
SIXEL_VULKAN_CONSUMER_PAIRS = $(srcdir)/dither-policy-none-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-none-vulkan-8bit-body.glsl \
    $(srcdir)/dither-policy-a-dither-gpu-prefix.glsl:$(srcdir)/dither-policy-a-dither-gpu.glsl \
    $(srcdir)/dither-policy-x-dither-gpu-prefix.glsl:$(srcdir)/dither-policy-x-dither-gpu.glsl \
    $(srcdir)/dither-policy-bluenoise-gpu-prefix.glsl:$(srcdir)/dither-policy-bluenoise-gpu.glsl \
    $(srcdir)/dither-policy-lso2-gpu-prefix.glsl:$(srcdir)/dither-policy-lso2-gpu.glsl \
    $(srcdir)/dither-policy-fs-gpu-prefix.glsl:$(srcdir)/dither-policy-fs-gpu.glsl \
    $(srcdir)/dither-policy-atkinson-gpu-prefix.glsl:$(srcdir)/dither-policy-atkinson-gpu.glsl \
    $(srcdir)/dither-policy-jajuni-gpu-prefix.glsl:$(srcdir)/dither-policy-jajuni-gpu.glsl \
    $(srcdir)/dither-policy-stucki-gpu-prefix.glsl:$(srcdir)/dither-policy-stucki-gpu.glsl \
    $(srcdir)/dither-policy-burkes-gpu-prefix.glsl:$(srcdir)/dither-policy-burkes-gpu.glsl \
    $(srcdir)/dither-policy-sierra1-gpu-prefix.glsl:$(srcdir)/dither-policy-sierra1-gpu.glsl \
    $(srcdir)/dither-policy-sierra2-gpu-prefix.glsl:$(srcdir)/dither-policy-sierra2-gpu.glsl \
    $(srcdir)/dither-policy-sierra3-gpu-prefix.glsl:$(srcdir)/dither-policy-sierra3-gpu.glsl
SIXEL_VULKAN_STAGES = $(srcdir)/decoder-gpu.glsl \
    $(srcdir)/gpu-dequant-fast4.glsl \
    $(srcdir)/gpu-ycbcr.glsl \
    $(srcdir)/filter-sample-gpu.glsl \
    $(srcdir)/palette-kmeans-gpu.glsl \
    $(srcdir)/palette-ward.glsl \
    $(srcdir)/palette-kmeans-resident.glsl \
    $(srcdir)/palette-ward-resident.glsl \
    $(srcdir)/palette-heckbert-gpu.glsl \
    $(srcdir)/retained-plane-gpu.glsl \
    $(srcdir)/encoder-body-gpu.glsl \
    $(srcdir)/encoder-body-emit-gpu.glsl \
    $(srcdir)/encoder-body-copy-gpu.glsl \
    $(srcdir)/progressive-gpu-scan.glsl \
    $(srcdir)/progressive-gpu-lookup.glsl
SIXEL_VULKAN_INPUTS = $(SIXEL_VULKAN_STAGES) \
    $(srcdir)/gpu-lookup-builder-prefix.glsl \
    $(srcdir)/dither-policy-none-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-none-vulkan-8bit-body.glsl \
    $(srcdir)/dither-policy-a-dither-gpu-prefix.glsl \
    $(srcdir)/dither-policy-a-dither-gpu.glsl \
    $(srcdir)/dither-policy-x-dither-gpu-prefix.glsl \
    $(srcdir)/dither-policy-x-dither-gpu.glsl \
    $(srcdir)/dither-policy-bluenoise-gpu-prefix.glsl \
    $(srcdir)/dither-policy-bluenoise-gpu.glsl \
    $(srcdir)/dither-policy-lso2-gpu-prefix.glsl \
    $(srcdir)/dither-policy-lso2-gpu.glsl \
    $(srcdir)/dither-policy-fs-gpu-prefix.glsl \
    $(srcdir)/dither-policy-fs-gpu.glsl \
    $(srcdir)/dither-policy-atkinson-gpu-prefix.glsl \
    $(srcdir)/dither-policy-atkinson-gpu.glsl \
    $(srcdir)/dither-policy-jajuni-gpu-prefix.glsl \
    $(srcdir)/dither-policy-jajuni-gpu.glsl \
    $(srcdir)/dither-policy-stucki-gpu-prefix.glsl \
    $(srcdir)/dither-policy-stucki-gpu.glsl \
    $(srcdir)/dither-policy-burkes-gpu-prefix.glsl \
    $(srcdir)/dither-policy-burkes-gpu.glsl \
    $(srcdir)/dither-policy-sierra1-gpu-prefix.glsl \
    $(srcdir)/dither-policy-sierra1-gpu.glsl \
    $(srcdir)/dither-policy-sierra2-gpu-prefix.glsl \
    $(srcdir)/dither-policy-sierra2-gpu.glsl \
    $(srcdir)/dither-policy-sierra3-gpu-prefix.glsl \
    $(srcdir)/dither-policy-sierra3-gpu.glsl \
    $(srcdir)/lookup-policy-none-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-fhedt-gpu.glsl \
    $(srcdir)/lookup-policy-5bit-gpu.glsl \
    $(srcdir)/lookup-policy-6bit-gpu.glsl \
    $(srcdir)/lookup-policy-eytzinger-gpu.glsl \
    $(srcdir)/lookup-policy-ordered-gpu.glsl \
    $(srcdir)/lookup-policy-vptree-gpu.glsl \
    $(srcdir)/lookup-policy-rbc-gpu.glsl \
    $(srcdir)/lookup-policy-mahalanobis-gpu.glsl \
    $(srcdir)/lookup-policy-certlut-gpu.glsl \
    $(srcdir)/lookup-policy-gridlut-gpu.glsl \
    $(srcdir)/lookup-policy-blockcull-gpu.glsl \
    $(srcdir)/lookup-policy-delaunay-gpu.glsl
SIXEL_VULKAN_FRAGMENTS =
if HAVE_VULKAN
SIXEL_VULKAN_FRAGMENTS += \
    $(patsubst $(srcdir)/%.glsl,generated-vulkan/%-shader.inc.h,$(SIXEL_VULKAN_INPUTS))
if HAVE_VULKAN_PREBUILT_SPIRV
SIXEL_VULKAN_FRAGMENTS += generated-vulkan/lookup-programs-spirv.inc.h
endif
endif
BUILT_SOURCES = $(SIXEL_METAL_FRAGMENTS) $(SIXEL_VULKAN_FRAGMENTS)
nodist_libsixel_la_SOURCES = $(SIXEL_METAL_FRAGMENTS) $(SIXEL_VULKAN_FRAGMENTS)

generated-vulkan/%-shader.inc.h: $(srcdir)/%.glsl \
        $(top_srcdir)/tools/embed-metal.sh $(top_srcdir)/tools/embed-metal.awk
	$(AM_V_GEN)AWK="$(AWK)" $(SHELL) $(top_srcdir)/tools/embed-metal.sh "$<" "$@"

generated-vulkan/lookup-programs-spirv.inc.h: $(SIXEL_VULKAN_INPUTS) \
        $(top_srcdir)/tools/gen-vulkan-programs.sh
	$(AM_V_GEN)$(SHELL) $(top_srcdir)/tools/gen-vulkan-programs.sh \
	    "$(GLSLC)" "$@" $(SIXEL_VULKAN_BUILDER_PREFIX) \
	    $(SIXEL_VULKAN_CONSUMER_PAIRS) -- $(SIXEL_VULKAN_POLICIES) \
	    $(SIXEL_VULKAN_STAGES)

# Like the Metal consumers below, the phased build compiles objects
# directly; name the consumers so their embedded shaders exist first. A
# variable keeps automake from treating this as an override of its own
# compile rule.
SIXEL_VULKAN_CONSUMERS = libsixel_la-gpu-runtime-vulkan.lo \
    libsixel_la-gpu-palette-vulkan.lo \
    libsixel_la-decoder-gpu-vulkan.lo \
    libsixel_la-gpu-dequant-vulkan.lo \
    libsixel_la-gpu-ycbcr-vulkan.lo \
    libsixel_la-palette-kmeans-vulkan.lo \
    libsixel_la-palette-ward-vulkan.lo \
    libsixel_la-palette-resident-vulkan.lo \
    libsixel_la-palette-heckbert-gpu-vulkan.lo \
    libsixel_la-filter-sample-vulkan.lo \
    libsixel_la-retained-plane-vulkan.lo \
    libsixel_la-encoder-body-gpu-vulkan.lo \
    libsixel_la-progressive-gpu-vulkan.lo \
    libsixel_la-dither-policy-lso2-gpu-vulkan.lo \
    libsixel_la-dither-policy-none-vulkan-8bit.lo \
    libsixel_la-dither-policy-a-dither-gpu.lo \
    libsixel_la-dither-policy-x-dither-gpu.lo \
    libsixel_la-dither-policy-bluenoise-gpu.lo \
    libsixel_la-dither-policy-fs-gpu-vulkan.lo \
    libsixel_la-dither-policy-atkinson-gpu-vulkan.lo \
    libsixel_la-dither-policy-jajuni-gpu-vulkan.lo \
    libsixel_la-dither-policy-stucki-gpu-vulkan.lo \
    libsixel_la-dither-policy-burkes-gpu-vulkan.lo \
    libsixel_la-dither-policy-sierra1-gpu-vulkan.lo \
    libsixel_la-dither-policy-sierra2-gpu-vulkan.lo \
    libsixel_la-dither-policy-sierra3-gpu-vulkan.lo \
    libsixel_la-lookup-policy-none-vulkan-8bit.lo \
    libsixel_la-lookup-policy-fhedt-gpu.lo \
    libsixel_la-lookup-policy-5bit-gpu.lo \
    libsixel_la-lookup-policy-6bit-gpu.lo \
    libsixel_la-lookup-policy-eytzinger-gpu.lo \
    libsixel_la-lookup-policy-ordered-gpu.lo \
    libsixel_la-lookup-policy-vptree-gpu.lo \
    libsixel_la-lookup-policy-rbc-gpu.lo \
    libsixel_la-lookup-policy-mahalanobis-gpu.lo \
    libsixel_la-lookup-policy-certlut-gpu.lo \
    libsixel_la-lookup-policy-gridlut-gpu.lo \
    libsixel_la-lookup-policy-blockcull-gpu.lo \
    libsixel_la-lookup-policy-delaunay-gpu.lo
$(SIXEL_VULKAN_CONSUMERS): $(SIXEL_VULKAN_FRAGMENTS)

generated-metal/%-shader.inc.h: $(srcdir)/%.metal \
        $(top_srcdir)/tools/embed-metal.sh $(top_srcdir)/tools/embed-metal.awk
	$(AM_V_GEN)AWK="$(AWK)" $(SHELL) $(top_srcdir)/tools/embed-metal.sh "$<" "$@"

# The phased top-level build requests objects directly, bypassing all and
# BUILT_SOURCES. Declare each actual consumer as well as the all prerequisite.
SIXEL_METAL_CONSUMERS = \
    libsixel_la-palette-ward-metal.lo \
    libsixel_la-palette-kmeans-metal.lo \
    libsixel_la-dither-policy-lso2-metal-8bit.lo \
    libsixel_la-dither-policy-none-metal-8bit.lo \
    libsixel_la-dither-policy-a-dither-gpu.lo \
    libsixel_la-dither-policy-x-dither-gpu.lo \
    libsixel_la-dither-policy-bluenoise-gpu.lo \
    libsixel_la-dither-policy-fs-metal-8bit.lo \
    libsixel_la-dither-policy-atkinson-metal-8bit.lo \
    libsixel_la-dither-policy-jajuni-metal-8bit.lo \
    libsixel_la-dither-policy-stucki-metal-8bit.lo \
    libsixel_la-dither-policy-burkes-metal-8bit.lo \
    libsixel_la-dither-policy-sierra1-metal-8bit.lo \
    libsixel_la-dither-policy-sierra2-metal-8bit.lo \
    libsixel_la-dither-policy-sierra3-metal-8bit.lo \
    libsixel_la-retained-plane-metal.lo \
    libsixel_la-filter-sample-metal.lo \
    libsixel_la-filter-sample-metal-float32.lo \
    libsixel_la-palette-heckbert-metal-float32.lo \
    libsixel_la-palette-kmeans-metal-float32.lo \
    libsixel_la-palette-apply-metal-float32.lo \
    libsixel_la-lookup-policy-6bit-metal-8bit-resident.lo \
    libsixel_la-filter-colors-metal-float32.lo \
    libsixel_la-gpu-ycbcr-metal.lo \
    libsixel_la-decoder-gpu-metal.lo \
    libsixel_la-encoder-body-gpu-metal.lo \
    libsixel_la-lookup-policy-ordered-gpu.lo \
    libsixel_la-lookup-policy-none-metal-8bit.lo \
    libsixel_la-lookup-policy-eytzinger-gpu.lo \
    libsixel_la-lookup-policy-gridlut-gpu.lo \
    libsixel_la-lookup-policy-blockcull-gpu.lo \
    libsixel_la-lookup-policy-5bit-gpu.lo \
    libsixel_la-lookup-policy-6bit-gpu.lo \
    libsixel_la-lookup-policy-fhedt-gpu.lo \
    libsixel_la-lookup-policy-delaunay-gpu.lo \
    libsixel_la-lookup-policy-vptree-gpu.lo \
    libsixel_la-lookup-policy-rbc-gpu.lo \
    libsixel_la-lookup-policy-mahalanobis-gpu.lo \
    libsixel_la-lookup-policy-certlut-gpu.lo \
    libsixel_la-gpu-palette-metal.lo \
    libsixel_la-dither-policy-none-metal-float32.lo \
    libsixel_la-lookup-policy-5bit-metal-float32.lo \
    libsixel_la-lookup-policy-6bit-metal-float32.lo \
    libsixel_la-lookup-policy-certlut-metal-float32.lo \
    libsixel_la-lookup-policy-eytzinger-metal-float32.lo \
    libsixel_la-lookup-policy-vptree-metal-float32.lo \
    libsixel_la-lookup-policy-rbc-metal-float32.lo \
    libsixel_la-lookup-policy-mahalanobis-metal-float32.lo \
    libsixel_la-lookup-policy-delaunay-metal-float32.lo \
    libsixel_la-lookup-policy-fhedt-metal-float32.lo \
    libsixel_la-lookup-policy-gridlut-metal-float32.lo \
    libsixel_la-lookup-policy-ordered-metal-float32.lo \
    libsixel_la-lookup-policy-blockcull-metal-float32.lo \
    libsixel_la-dither-policy-a-dither-metal-float32.lo \
    libsixel_la-dither-policy-x-dither-metal-float32.lo \
    libsixel_la-dither-policy-bluenoise-metal-float32.lo \
    libsixel_la-dither-policy-fs-metal-float32.lo \
    libsixel_la-dither-policy-atkinson-metal-float32.lo \
    libsixel_la-dither-policy-jajuni-metal-float32.lo \
    libsixel_la-dither-policy-stucki-metal-float32.lo \
    libsixel_la-dither-policy-burkes-metal-float32.lo \
    libsixel_la-dither-policy-sierra1-metal-float32.lo \
    libsixel_la-dither-policy-sierra2-metal-float32.lo \
    libsixel_la-dither-policy-sierra3-metal-float32.lo \
    libsixel_la-dither-policy-lso2-metal-float32.lo \
    libsixel_la-palette-heckbert-gpu-metal.lo
$(SIXEL_METAL_CONSUMERS): $(SIXEL_METAL_FRAGMENTS)

if WANT_AMALGAMATED_LIB
AMALGAMATION_SIXEL = $(top_builddir)/amalgamation/sixel.c
AMALGAMATION_TARGET = sixel.c
if AMALGAMATION_NEEDS_OBJC
AMALGAMATION_COMPILE = $(LTOBJCCOMPILE)
AMALGAMATION_CPPFLAGS = -x objective-c
else
AMALGAMATION_COMPILE = $(LTCOMPILE)
AMALGAMATION_CPPFLAGS =
endif
# Compile the large dither unit as a separate translation unit for
# libsixel amalgamation to avoid compiler ICEs on very large sources.
AMALGAMATION_CPPFLAGS += \
        -DSIXEL_AMALGAMATION_SPLIT_DITHER=1
BUILT_SOURCES += $(AMALGAMATION_SIXEL)
nodist_libsixel_la_SOURCES += $(AMALGAMATION_SIXEL)
endif

if COND_GCOV
MAYBE_COVERAGE = --coverage
endif
if CFLAGS_HAVE_COVERAGE
MAYBE_COVERAGE = --coverage
endif
if USING_CL
# Force cl/clang-cl driver mode to DLL when libtool links shared libraries.
# This keeps linker entrypoint selection consistent even with extra link
# flags such as coverage instrumentation.
#
# Pass '-LD' via libtool's compiler-driver escape hatch so it is not
# misparsed as '-L<path>' during libtool argument scanning.
MAYBE_MSVC_DLL_DRIVER_FLAG = -XCClinker -LD
endif

CLEANFILES = $(SIXEL_METAL_FRAGMENTS) $(SIXEL_VULKAN_FRAGMENTS) \
    *.gcno *.gcda *.gcov *.log test-output.*
DISTCLEANFILES = \
                $(DEPDIR)/libsixel_la-gpu-palette.Plo \
                $(DEPDIR)/libsixel_la-gpu-palette-metal.Plo

lib_LTLIBRARIES = libsixel.la

if WANT_AMALGAMATED_LIB
libsixel_la_SOURCES =
libsixel_la_SOURCES += \
                $(srcdir)/dither.c \
                $(srcdir)/dither.h \
                $(srcdir)/oklch-lattice256.h

# Keep this recipe tab-indented; GNU make requires tabs for commands.
$(AMALGAMATION_SIXEL): $(SIXEL_METAL_FRAGMENTS) $(top_builddir)/amalgamation/Makefile
	$(AM_V_GEN)$(MAKE) -C $(top_builddir)/converters completion_embed.h
	$(AM_V_GEN)$(MAKE) -C $(top_builddir)/amalgamation $(AMALGAMATION_TARGET)

# Keep this recipe tab-indented; GNU make requires tabs for commands.
libsixel_la-sixel.lo: $(AMALGAMATION_SIXEL)
	$(AMALGAMATION_COMPILE) -c -o $@ $<

else
# Isolate arithmetic flags from every other translation unit. Link these
# objects directly: cosmoar cannot extract dual-architecture convenience
# archives into the separate object directories expected by cosmocc.
EXTRA_LTLIBRARIES = libfloatlookup.la
libfloatlookup_la_SOURCES = $(srcdir)/lookup-vptree-float32.c \
    $(srcdir)/lookup-delaunay-float32.c \
    $(srcdir)/lookup-blockcull-float32.c \
    $(srcdir)/lookup-policy-ordered-float32.c \
    $(srcdir)/lookup-policy-gridlut-cpu-float32.c
libfloatlookup_la_CPPFLAGS = $(libsixel_la_CPPFLAGS)
libfloatlookup_la_CFLAGS = $(libsixel_la_CFLAGS) $(FLOAT_LOOKUP_CFLAGS)
FLOAT_LOOKUP_LIB = $(libfloatlookup_la_OBJECTS)
libsixel_la_SOURCES = \
                $(srcdir)/output.c \
                $(srcdir)/output.h \
                $(srcdir)/output-factory.h \
                $(srcdir)/encode-result.c \
                $(srcdir)/encode-result.h \
                $(srcdir)/retained-plane.c \
                $(srcdir)/retained-plane-gpu.c \
                $(srcdir)/retained-plane-gpu.h \
                $(srcdir)/gpu-runtime-metal.h \
                $(srcdir)/encoder-body-gpu.h \
                $(srcdir)/encoder-body-gpu-metal.h \
                $(srcdir)/gpu-runtime-vulkan.h \
                $(srcdir)/gpu-compute-vulkan.h \
                $(srcdir)/gpu-palette-vulkan.h \
                $(srcdir)/retained-plane-rows.c \
                $(srcdir)/retained-plane-rows.h \
                $(srcdir)/retained-plane-workers.c \
                $(srcdir)/retained-plane-workers.h \
                $(srcdir)/palette-apply.c \
                $(srcdir)/sixel-writer.c \
                $(srcdir)/sixel-writer.h \
                $(srcdir)/encoder-core.c \
                $(srcdir)/encoder-core.h \
                $(srcdir)/encoder-core-private.h \
                $(srcdir)/encoder-core-packet.h \
                $(srcdir)/encoder-count.h \
                $(srcdir)/encoder-band-schedule.h \
                $(srcdir)/encoder-core-indexed.inc.h \
                $(srcdir)/encoder-core-session.inc.h \
                $(srcdir)/encoder-playback-deferred.inc.h \
                $(srcdir)/encoder-playback-independent.inc.h \
                $(srcdir)/playback-ready.h \
                $(srcdir)/timer.c \
                $(srcdir)/timer.h \
                $(srcdir)/sleep.c \
                $(srcdir)/sleep.h \
                $(srcdir)/fromsixel.c \
                $(srcdir)/fromsixel-aspect.c \
                $(srcdir)/encoder-core-encode.c \
                $(srcdir)/encoder-core-highcolor.c \
                $(srcdir)/encoder-core-highcolor.h \
                $(srcdir)/lookup-policy.c \
                $(srcdir)/lookup-policy-none-cpu-8bit.c \
                $(srcdir)/lookup-policy-none-cpu-float32.c \
                $(srcdir)/lookup-policy-mono-darkbg.c \
                $(srcdir)/lookup-policy-mono-lightbg.c \
                $(srcdir)/lookup-policy-certlut.c \
                $(srcdir)/lookup-policy-5bit.c \
                $(srcdir)/lookup-policy-6bit.c \
                $(srcdir)/lookup-policy-eytzinger.c \
                $(srcdir)/lookup-policy-fhedt.c \
                $(srcdir)/lookup-policy-vptree.c \
                $(srcdir)/lookup-policy-delaunay.c \
                $(srcdir)/lookup-policy-gridlut-cpu-8bit.c \
                $(srcdir)/lookup-policy-ordered.c \
                $(srcdir)/lookup-policy-blockcull.c \
                $(srcdir)/lookup-policy-rbc.c \
                $(srcdir)/lookup-policy-mahalanobis.c \
                $(srcdir)/factory.c \
                $(srcdir)/components.c \
                $(srcdir)/lookup-fhedt-8bit.c \
                $(srcdir)/lookup-fhedt-8bit.h \
                $(srcdir)/lookup-fhedt-distances.h \
                $(srcdir)/lookup-fhedt-float32.c \
                $(srcdir)/lookup-fhedt-float32.h \
                $(srcdir)/lookup-vptree-8bit.c \
                $(srcdir)/lookup-delaunay-8bit.c \
                $(srcdir)/lookup-delaunay-graph.c \
                $(srcdir)/lookup-vptree-8bit.h \
                $(srcdir)/lookup-delaunay-8bit.h \
                $(srcdir)/lookup-delaunay-graph.h \
                $(srcdir)/lookup-vptree-float32.h \
                $(srcdir)/lookup-delaunay-float32.h \
                $(srcdir)/lookup-blockcull-float32.h \
                $(srcdir)/lookup-policy.h \
                $(srcdir)/lookup-rgb-cpu-8bit-simd.inc.h \
                $(srcdir)/lookup-policy-none-cpu-8bit.h \
                $(srcdir)/lookup-policy-none-cpu-float32.h \
                $(srcdir)/lookup-policy-mono-darkbg.h \
                $(srcdir)/lookup-policy-mono-lightbg.h \
                $(srcdir)/lookup-policy-certlut.h \
                $(srcdir)/lookup-policy-5bit.h \
                $(srcdir)/lookup-policy-6bit.h \
                $(srcdir)/lookup-policy-eytzinger.h \
                $(srcdir)/lookup-policy-fhedt.h \
                $(srcdir)/lookup-policy-vptree.h \
                $(srcdir)/lookup-policy-delaunay.h \
                $(srcdir)/lookup-policy-gridlut-cpu-8bit.h \
                $(srcdir)/lookup-policy-gridlut-cpu-float32.h \
                $(srcdir)/lookup-policy-ordered.h \
                $(srcdir)/lookup-policy-blockcull.h \
                $(srcdir)/lookup-policy-rbc.h \
                $(srcdir)/lookup-policy-mahalanobis.h \
                $(srcdir)/factory.h \
                $(srcdir)/palette-heckbert.c \
                $(srcdir)/palette-heckbert.h \
                $(srcdir)/palette-common-cover.c \
                $(srcdir)/palette-cover-native.c \
                $(srcdir)/palette-common-cover.h \
                $(srcdir)/palette-common-merge.c \
                $(srcdir)/palette-common-merge.h \
                $(srcdir)/palette-common-snap.c \
                $(srcdir)/palette-snap-grid.c \
                $(srcdir)/palette-common-snap.h \
                $(srcdir)/palette-snap-grid.h \
                $(srcdir)/palette-kmeans.c \
                $(srcdir)/palette-kmeans-assign.c \
                $(srcdir)/palette-kmeans-assign.h \
                $(srcdir)/palette-kmeans-build.c \
                $(srcdir)/palette-kmeans-build.h \
                $(srcdir)/palette-kmeans-gpu.c \
                $(srcdir)/palette-kmeans-gpu.h \
                $(srcdir)/palette-heckbert-gpu.c \
                $(srcdir)/palette-heckbert-gpu.h \
                $(srcdir)/palette-kmeans.h \
                $(srcdir)/palette-bin-histogram.c \
                $(srcdir)/palette-bin-histogram.h \
                $(srcdir)/palette-plan.c \
                $(srcdir)/palette-plan.h \
                $(srcdir)/sample-statistics.c \
                $(srcdir)/sample-statistics.h \
                $(srcdir)/palette-sample.c \
                $(srcdir)/palette-sample.h \
                $(srcdir)/filter-palette-colors.c \
                $(srcdir)/filter-palette-colors.h \
                $(srcdir)/filter-factory-palette-colors.c \
                $(srcdir)/filter-factory-palette-colors.h \
                $(srcdir)/sample-stream.c \
                $(srcdir)/sample-stream.h \
                $(srcdir)/weighted-point-set.c \
                $(srcdir)/weighted-point-set.h \
                $(srcdir)/progressive-palette.c \
                $(srcdir)/progressive-select.c \
                $(srcdir)/progressive-apply.c \
                $(srcdir)/progressive-palette.h \
                $(srcdir)/progressive-select.h \
                $(srcdir)/progressive-apply.h \
                $(srcdir)/progressive.c \
                $(srcdir)/progressive-video.c \
                $(srcdir)/progressive-measure.c \
                $(srcdir)/progressive-measure.h \
                $(srcdir)/progressive-predict.c \
                $(srcdir)/progressive-predict.h \
                $(srcdir)/progressive-ladder.c \
                $(srcdir)/progressive-ladder.h \
                $(srcdir)/presentation.c \
                $(srcdir)/presentation.h \
                $(srcdir)/progressive.h \
                $(srcdir)/palette-kmedoids.c \
                $(srcdir)/palette-kmedoids.h \
                $(srcdir)/palette-kcenter.c \
                $(srcdir)/palette-kcenter.h \
                $(srcdir)/palette.c \
                $(srcdir)/palette-factory.h \
                $(srcdir)/palette.h \
                $(srcdir)/palette-private.h \
                $(srcdir)/dither.c \
                $(srcdir)/dither.h \
                $(srcdir)/oklch-lattice256.h \
                $(srcdir)/dither-policy.c \
                $(srcdir)/dither-policy-contract.c \
                $(srcdir)/dither-policy-private.h \
                $(srcdir)/dither-policy.h \
                $(srcdir)/dither-policy-none-cpu-8bit.c \
                $(srcdir)/dither-policy-none-cpu-float32.c \
                $(srcdir)/dither-policy-fs.c \
                $(srcdir)/dither-policy-atkinson.c \
                $(srcdir)/dither-policy-jajuni.c \
                $(srcdir)/dither-policy-stucki.c \
                $(srcdir)/dither-policy-burkes.c \
                $(srcdir)/dither-policy-sierra1.c \
                $(srcdir)/dither-policy-sierra2.c \
                $(srcdir)/dither-policy-sierra3.c \
                $(srcdir)/dither-policy-a-dither.c \
                $(srcdir)/dither-policy-x-dither.c \
                $(srcdir)/dither-policy-bluenoise.c \
                $(srcdir)/dither-policy-lso2-gpu.c \
                $(srcdir)/dither-policy-fs-gpu.c \
                $(srcdir)/dither-policy-atkinson-gpu.c \
                $(srcdir)/dither-policy-jajuni-gpu.c \
                $(srcdir)/dither-policy-stucki-gpu.c \
                $(srcdir)/dither-policy-burkes-gpu.c \
                $(srcdir)/dither-policy-sierra1-gpu.c \
                $(srcdir)/dither-policy-sierra2-gpu.c \
                $(srcdir)/dither-policy-sierra3-gpu.c \
                $(srcdir)/lso2-gpu-coefficients.h \
                $(srcdir)/dither-policy-lso2.c \
                $(srcdir)/dither-policy-none-cpu-8bit.h \
                $(srcdir)/dither-policy-none-cpu-float32.h \
                $(srcdir)/dither-policy-fs.h \
                $(srcdir)/dither-policy-atkinson.h \
                $(srcdir)/dither-policy-jajuni.h \
                $(srcdir)/dither-policy-stucki.h \
                $(srcdir)/dither-policy-burkes.h \
                $(srcdir)/dither-policy-sierra1.h \
                $(srcdir)/dither-policy-sierra2.h \
                $(srcdir)/dither-policy-sierra3.h \
                $(srcdir)/dither-policy-lso2-gpu.h \
                $(srcdir)/dither-policy-fs-gpu.h \
                $(srcdir)/dither-policy-atkinson-gpu.h \
                $(srcdir)/dither-policy-jajuni-gpu.h \
                $(srcdir)/dither-policy-stucki-gpu.h \
                $(srcdir)/dither-policy-burkes-gpu.h \
                $(srcdir)/dither-policy-sierra1-gpu.h \
                $(srcdir)/dither-policy-sierra2-gpu.h \
                $(srcdir)/dither-policy-sierra3-gpu.h \
    $(srcdir)/dither-policy-lso2.h \
                $(srcdir)/dither-policy-a-dither.h \
                $(srcdir)/dither-policy-x-dither.h \
                $(srcdir)/dither-policy-bluenoise.h \
                $(srcdir)/dither-clamp.c \
                $(srcdir)/dither-carry.c \
                $(srcdir)/dither-clamp.h \
                $(srcdir)/dither-carry.h \
                $(srcdir)/dither-common-pipeline.c \
                $(srcdir)/dither-common-pipeline.h \
                $(srcdir)/gpu-dequant.c \
                $(srcdir)/gpu-dequant.h \
                $(srcdir)/delta-residual.c \
                $(srcdir)/delta-residual.h \
                $(srcdir)/refresh-horizontal8.h \
                $(srcdir)/refresh-spatial.c \
                $(srcdir)/refresh-spatial.h \
                $(srcdir)/dither-policy-gpu.c \
                $(srcdir)/dither-policy-gpu.h \
                $(srcdir)/dither-policy-none-metal-8bit.c \
                $(srcdir)/dither-policy-none-vulkan-8bit.c \
                $(srcdir)/dither-policy-none-webgpu-8bit.c \
                $(srcdir)/dither-policy-none-metal-8bit.h \
                $(srcdir)/dither-policy-none-vulkan-8bit.h \
                $(srcdir)/dither-policy-none-webgpu-8bit.h \
                $(srcdir)/dither-policy-none-metal-float32.h \
                $(srcdir)/lookup-policy-5bit-metal-float32.h \
                $(srcdir)/lookup-policy-6bit-metal-float32.h \
                $(srcdir)/lookup-policy-certlut-metal-float32.h \
                $(srcdir)/lookup-policy-eytzinger-metal-float32.h \
                $(srcdir)/lookup-policy-vptree-metal-float32.h \
                $(srcdir)/lookup-policy-rbc-metal-float32.h \
                $(srcdir)/lookup-policy-mahalanobis-metal-float32.h \
                $(srcdir)/lookup-policy-delaunay-metal-float32.h \
                $(srcdir)/lookup-policy-fhedt-metal-float32.h \
                $(srcdir)/lookup-policy-gridlut-metal-float32.h \
                $(srcdir)/lookup-policy-ordered-metal-float32.h \
                $(srcdir)/lookup-policy-blockcull-metal-float32.h \
                $(srcdir)/dither-policy-a-dither-metal-float32.h \
                $(srcdir)/dither-policy-x-dither-metal-float32.h \
                $(srcdir)/dither-policy-bluenoise-metal-float32.h \
                $(srcdir)/dither-policy-fs-metal-float32.h \
                $(srcdir)/dither-policy-fs-metal-8bit.h \
                $(srcdir)/dither-policy-atkinson-metal-8bit.h \
                $(srcdir)/dither-policy-jajuni-metal-8bit.h \
                $(srcdir)/dither-policy-stucki-metal-8bit.h \
                $(srcdir)/dither-policy-burkes-metal-8bit.h \
                $(srcdir)/dither-policy-sierra1-metal-8bit.h \
                $(srcdir)/dither-policy-sierra2-metal-8bit.h \
                $(srcdir)/dither-policy-sierra3-metal-8bit.h \
                $(srcdir)/dither-policy-lso2-metal-8bit.h \
                $(srcdir)/dither-policy-atkinson-metal-float32.h \
                $(srcdir)/dither-policy-jajuni-metal-float32.h \
                $(srcdir)/dither-policy-stucki-metal-float32.h \
                $(srcdir)/dither-policy-burkes-metal-float32.h \
                $(srcdir)/dither-policy-sierra1-metal-float32.h \
                $(srcdir)/dither-policy-sierra2-metal-float32.h \
                $(srcdir)/dither-policy-sierra3-metal-float32.h \
                $(srcdir)/dither-policy-lso2-metal-float32.h \
                $(srcdir)/dither-policy-a-dither-gpu.c \
                $(srcdir)/dither-policy-a-dither-gpu.h \
                $(srcdir)/dither-policy-x-dither-gpu.c \
                $(srcdir)/dither-policy-x-dither-gpu.h \
                $(srcdir)/dither-policy-bluenoise-gpu.c \
                $(srcdir)/dither-policy-bluenoise-gpu.h \
                $(srcdir)/gpu-palette.c \
                $(srcdir)/gpu-statistics.c \
                $(srcdir)/lookup-policy-ordered-gpu.c \
                $(srcdir)/lookup-policy-none-metal-8bit.c \
                $(srcdir)/lookup-policy-none-vulkan-8bit.c \
                $(srcdir)/lookup-policy-none-webgpu-8bit.c \
                $(srcdir)/lookup-policy-eytzinger-gpu.c \
                $(srcdir)/lookup-policy-gridlut-gpu.c \
                $(srcdir)/lookup-policy-blockcull-gpu.c \
                $(srcdir)/lookup-policy-5bit-gpu.c \
                $(srcdir)/lookup-policy-6bit-gpu.c \
                $(srcdir)/lookup-policy-fhedt-gpu.c \
                $(srcdir)/lookup-policy-delaunay-gpu.c \
                $(srcdir)/lookup-policy-vptree-gpu.c \
                $(srcdir)/lookup-policy-rbc-gpu.c \
                $(srcdir)/lookup-policy-mahalanobis-gpu.c \
                $(srcdir)/lookup-policy-certlut-gpu.c \
                $(srcdir)/lookup-policy-gpu-registry.c \
                $(srcdir)/lookup-policy-gpu-compat.c \
                $(srcdir)/lookup-policy-gpu.h \
                $(srcdir)/lookup-policy-ordered-gpu.h \
                $(srcdir)/lookup-policy-none-metal-8bit.h \
                $(srcdir)/lookup-policy-none-vulkan-8bit.h \
                $(srcdir)/lookup-policy-none-webgpu-8bit.h \
                $(srcdir)/lookup-policy-eytzinger-gpu.h \
                $(srcdir)/lookup-policy-gridlut-gpu.h \
                $(srcdir)/lookup-policy-blockcull-gpu.h \
                $(srcdir)/lookup-policy-5bit-gpu.h \
                $(srcdir)/lookup-policy-6bit-gpu.h \
                $(srcdir)/lookup-policy-fhedt-gpu.h \
                $(srcdir)/lookup-policy-delaunay-gpu.h \
                $(srcdir)/lookup-policy-vptree-gpu.h \
                $(srcdir)/lookup-policy-rbc-gpu.h \
                $(srcdir)/lookup-policy-mahalanobis-gpu.h \
                $(srcdir)/lookup-policy-certlut-gpu.h \
                $(srcdir)/gpu-program.h \
                $(srcdir)/gpu-palette-metal-program.inc.h \
                $(srcdir)/lookup-policy-none-metal-8bit-host.inc.h \
                $(srcdir)/lookup-policy-5bit-metal-8bit-host.inc.h \
                $(srcdir)/lookup-policy-6bit-metal-8bit-host.inc.h \
                $(srcdir)/lookup-policy-fhedt-metal-8bit-host.inc.h \
                $(srcdir)/lookup-policy-eytzinger-metal-8bit-host.inc.h \
                $(srcdir)/lookup-policy-gridlut-metal-8bit-host.inc.h \
                $(srcdir)/lookup-policy-delaunay-metal-8bit-host.inc.h \
                $(srcdir)/lookup-policy-blockcull-metal-8bit-host.inc.h \
                $(srcdir)/gpu-lookup-metal.h \
                $(srcdir)/dither-lookup-preparer.inc.h \
                $(srcdir)/progressive-gpu.c \
                $(srcdir)/progressive-gpu.h \
                $(srcdir)/gpu-palette.h \
                $(srcdir)/gpu-statistics.h \
                $(srcdir)/bluenoise_64x64.h \
                $(srcdir)/timeline-logger.c \
                $(srcdir)/timeline-logger.h \
                $(srcdir)/timeline-writer.c \
                $(srcdir)/timeline-writer.h \
                $(srcdir)/colorspace.c \
                $(srcdir)/colorspace-hls.c \
                $(srcdir)/colorspace.h \
                $(srcdir)/frame.c \
                $(srcdir)/frame.h \
                $(srcdir)/frame-factory.h \
                $(srcdir)/frame-private.h \
                $(srcdir)/frame-normalize.h \
                $(srcdir)/cpu.c \
                $(srcdir)/cpu.h \
                $(srcdir)/pixelformat.c \
                $(srcdir)/pixelformat.h \
                $(srcdir)/filter-colors.c \
                $(srcdir)/filter-colors.h \
                $(srcdir)/filter-gamut.c \
                $(srcdir)/filter-gamut.h \
                $(srcdir)/filter-pipeline.c \
                $(srcdir)/filter-pipeline.h \
                $(srcdir)/filter-load.c \
                $(srcdir)/filter-load.h \
                $(srcdir)/filter-factory.c \
                $(srcdir)/filter-factory.h \
                $(srcdir)/filter-factory-binning.c \
                $(srcdir)/filter-factory-binning.h \
                $(srcdir)/filter-final-merge.c \
                $(srcdir)/filter-final-merge.h \
                $(srcdir)/filter-dither.c \
                $(srcdir)/filter-dither.h \
                $(srcdir)/filter-gradient.c \
                $(srcdir)/filter-gradient.h \
                $(srcdir)/filter-encode.c \
                $(srcdir)/filter-encode.h \
                $(srcdir)/filter-lookup.c \
                $(srcdir)/filter-lookup.h \
                $(srcdir)/filter-binning.c \
                $(srcdir)/filter-binning.h \
                $(srcdir)/filter-binning-heckbert-cpu-float32.c \
                $(srcdir)/filter-binning-heckbert-cpu-float32.h \
                $(srcdir)/filter-palette.c \
                $(srcdir)/filter-palette.h \
                $(srcdir)/filter-fhedt.c \
                $(srcdir)/filter-fhedt.h \
                $(srcdir)/filter-vptree.c \
                $(srcdir)/filter-vptree.h \
                $(srcdir)/filter-eytzinger.c \
                $(srcdir)/filter-eytzinger.h \
                $(srcdir)/filter-clip.c \
                $(srcdir)/filter-clip.h \
                $(srcdir)/filter-resize.c \
                $(srcdir)/filter-resize.h \
                $(srcdir)/filter-sample.c \
                $(srcdir)/filter-sample.h \
                $(srcdir)/filter-sample-metal-float32.h \
                $(srcdir)/palette-heckbert-metal-float32.h \
                $(srcdir)/palette-kmeans-metal-float32.h \
                $(srcdir)/palette-apply-metal-float32.h \
                $(srcdir)/lookup-policy-6bit-metal-8bit-resident.h \
                $(srcdir)/filter-colors-metal-float32.h \
                $(srcdir)/filter.c \
                $(srcdir)/filter.h \
                $(srcdir)/scale.c \
                $(srcdir)/scale.h \
                $(srcdir)/gpu-ycbcr.h \
                $(srcdir)/chunk.c \
                $(srcdir)/chunk.h \
                $(srcdir)/chunk-factory.h \
                $(srcdir)/chunk-view.h \
                $(srcdir)/gamut.c \
                $(srcdir)/gamut.h \
                $(srcdir)/target-color.c \
                $(srcdir)/target-color.h \
                $(srcdir)/color-option.c \
                $(srcdir)/color-option.h \
                $(srcdir)/cms.c \
                $(srcdir)/cms-hdr.c \
                $(srcdir)/cms-hdr.h \
                $(srcdir)/png-chrm-arithmetic.c \
                $(srcdir)/png-chrm-arithmetic.h \
                $(srcdir)/cms.h \
                $(srcdir)/named-color.h \
                $(srcdir)/cms-curv.h \
                $(srcdir)/icc-parse.c \
                $(srcdir)/icc-parse.h \
                $(srcdir)/icc-apply.c \
                $(srcdir)/icc-apply.h \
                $(srcdir)/loader.c \
                $(srcdir)/loader-gdk-pixbuf2.c \
                $(srcdir)/loader-gnome-thumbnailer.c \
                $(srcdir)/loader-coregraphics.c \
                $(srcdir)/loader-quicklook.c \
                $(srcdir)/loader-wic.c \
                $(srcdir)/loader-gd.c \
                $(srcdir)/loader-libpng.c \
                $(srcdir)/loader-libtiff.c \
                $(srcdir)/loader-librsvg.c \
                $(srcdir)/loader-libjpeg.c \
                $(srcdir)/loader-libwebp.c \
                $(srcdir)/loader-builtin.c \
                $(srcdir)/loader-common.c \
                $(srcdir)/loader-order-schema.c \
                $(srcdir)/loader-manager.c \
                $(srcdir)/loader.h \
                $(srcdir)/loader-builtin.h \
                $(srcdir)/loader-common.h \
                $(srcdir)/loader-order-schema.h \
                $(srcdir)/loader-manager.h \
                $(srcdir)/loader-coregraphics.h \
                $(srcdir)/loader-gd.h \
                $(srcdir)/loader-gdk-pixbuf2.h \
                $(srcdir)/loader-gnome-thumbnailer.h \
                $(srcdir)/loader-libjpeg.h \
                $(srcdir)/loader-libpng.h \
                $(srcdir)/loader-libpng-chrm.h \
                $(srcdir)/loader-libpng-chrm-area.h \
                $(srcdir)/loader-libtiff.h \
                $(srcdir)/loader-librsvg.h \
                $(srcdir)/loader-libwebp.h \
                $(srcdir)/loader-quicklook.h \
                $(srcdir)/loader-wic.h \
                $(srcdir)/frompnm.c \
                $(srcdir)/frompnm.h \
                $(srcdir)/frompng.c \
                $(srcdir)/frompng.h \
                $(srcdir)/fromhdr.c \
                $(srcdir)/fromhdr.h \
                $(srcdir)/fromtga.c \
                $(srcdir)/fromtga.h \
                $(srcdir)/frompsd.c \
                $(srcdir)/frompsd.h \
                $(srcdir)/frompsd-internal.h \
                $(srcdir)/frompsd-trace.c \
                $(srcdir)/frompsd-header.c \
                $(srcdir)/frompsd-color.c \
                $(srcdir)/frompsd-color.h \
                $(srcdir)/loader-psd-color.c \
                $(srcdir)/loader-psd-color.h \
                $(srcdir)/loader-psd-process.c \
                $(srcdir)/loader-psd-process.h \
                $(srcdir)/fromgif.c \
                $(srcdir)/fromgif.h \
                $(srcdir)/frombmp-parser.c \
                $(srcdir)/frombmp.c \
                $(srcdir)/frombmp.h \
                $(srcdir)/frombmp-internal.h \
                $(srcdir)/clipboard.c \
                $(srcdir)/clipboard.h \
                $(srcdir)/encoder.c \
                $(srcdir)/encoder.h \
                $(srcdir)/encoder-palette.h \
                $(srcdir)/encoder-palette-store.c \
                $(srcdir)/encoder-palette-scheduler.c \
                $(srcdir)/encoder-palette-store.h \
                $(srcdir)/encoder-palette-scheduler.h \
                $(srcdir)/mapfile.c \
                $(srcdir)/mapfile.h \
                $(srcdir)/drcs.c \
                $(srcdir)/drcs.h \
                $(srcdir)/planner.c \
                $(srcdir)/planner.h \
                $(srcdir)/planner-feedback.c \
                $(srcdir)/planner-feedback.h \
                $(srcdir)/decoder.c \
                $(srcdir)/decoder.h \
                $(srcdir)/decoder-parallel.c \
                $(srcdir)/decoder-parallel.h \
                $(srcdir)/decoder-gpu-chunks.h \
                $(srcdir)/decoder-gpu.h \
                $(srcdir)/decoder-prescan.c \
                $(srcdir)/decoder-prescan.h \
                $(srcdir)/decoder-image.h \
                $(srcdir)/fromsixel-internal.h \
                $(srcdir)/decoder-ormode.h \
                $(srcdir)/decoder-columns.h \
                $(srcdir)/decoder-simd.h \
                $(srcdir)/simd-config.h \
                $(srcdir)/bit-scan.h \
                $(srcdir)/options.c \
                $(srcdir)/options.h \
                $(srcdir)/options-registry.c \
                $(srcdir)/options-registry.h \
                $(srcdir)/path.c \
                $(srcdir)/path.h \
                $(srcdir)/stb_image.h \
                $(srcdir)/writer.c \
                $(srcdir)/writer.h \
                $(srcdir)/stb_image_write.c \
                $(srcdir)/stb_image_write.h \
                $(srcdir)/status.c \
                $(srcdir)/status.h \
                $(srcdir)/stdio_stub.h \
                $(srcdir)/compat_stub.c \
                $(srcdir)/compat_stub.h \
                $(srcdir)/malloc_stub.c \
                $(srcdir)/malloc_stub.h \
                $(srcdir)/allocator.c \
                $(srcdir)/allocator.h \
                $(srcdir)/tty.c \
                $(srcdir)/tty.h \
                $(srcdir)/threading.c \
                $(srcdir)/threading.h \
                $(srcdir)/pthread-once.h \
                $(srcdir)/threadpool.c \
                $(srcdir)/threadpool.h \
                $(srcdir)/probe.c \
                $(srcdir)/probe.h \
                $(srcdir)/sixel_decode_pixels.c \
                $(srcdir)/sixel_decode_pixels.h \
                $(srcdir)/sixel_atomic_fallback.c \
                $(srcdir)/sixel_atomic.h \
                $(srcdir)/classid-factory.h \
                $(srcdir)/classid-service.h \
                $(srcdir)/rgblookup.h \
                $(srcdir)/lso2.h
if HAVE_QUICKLOOK_THUMBNAILING
libsixel_la_SOURCES += \
$(srcdir)/quicklook_thumbnailing.m
endif
if HAVE_VULKAN
libsixel_la_SOURCES += \
$(srcdir)/gpu-runtime-vulkan.c \
$(srcdir)/gpu-compute-vulkan.c \
$(srcdir)/decoder-gpu-vulkan.c \
$(srcdir)/gpu-dequant-vulkan.c \
$(srcdir)/gpu-ycbcr-vulkan.c \
$(srcdir)/palette-kmeans-vulkan.c \
$(srcdir)/palette-ward-vulkan.c \
$(srcdir)/palette-resident-vulkan.c \
$(srcdir)/palette-resident-vulkan.h \
$(srcdir)/palette-heckbert-gpu-vulkan.c \
$(srcdir)/filter-sample-vulkan.c \
$(srcdir)/retained-plane-vulkan.c \
$(srcdir)/encoder-body-gpu-vulkan.c \
$(srcdir)/progressive-gpu-vulkan.c \
$(srcdir)/gpu-palette-vulkan.c \
$(srcdir)/dither-policy-lso2-gpu-vulkan.c \
$(srcdir)/dither-policy-fs-gpu-vulkan.c \
$(srcdir)/dither-policy-atkinson-gpu-vulkan.c \
$(srcdir)/dither-policy-jajuni-gpu-vulkan.c \
$(srcdir)/dither-policy-stucki-gpu-vulkan.c \
$(srcdir)/dither-policy-burkes-gpu-vulkan.c \
$(srcdir)/dither-policy-sierra1-gpu-vulkan.c \
$(srcdir)/dither-policy-sierra2-gpu-vulkan.c \
$(srcdir)/dither-policy-sierra3-gpu-vulkan.c
endif
if HAVE_METAL
libsixel_la_SOURCES += \
$(srcdir)/dither-policy-lso2-metal-8bit.m \
$(srcdir)/dither-policy-fs-metal-8bit.m \
$(srcdir)/dither-policy-atkinson-metal-8bit.m \
$(srcdir)/dither-policy-jajuni-metal-8bit.m \
$(srcdir)/dither-policy-stucki-metal-8bit.m \
$(srcdir)/dither-policy-burkes-metal-8bit.m \
$(srcdir)/dither-policy-sierra1-metal-8bit.m \
$(srcdir)/dither-policy-sierra2-metal-8bit.m \
$(srcdir)/dither-policy-sierra3-metal-8bit.m \
$(srcdir)/gpu-palette-metal.m \
$(srcdir)/dither-policy-none-metal-float32.m \
$(srcdir)/lookup-policy-5bit-metal-float32.m \
$(srcdir)/lookup-policy-6bit-metal-float32.m \
$(srcdir)/lookup-policy-certlut-metal-float32.m \
$(srcdir)/lookup-policy-eytzinger-metal-float32.m \
$(srcdir)/lookup-policy-vptree-metal-float32.m \
$(srcdir)/lookup-policy-rbc-metal-float32.m \
$(srcdir)/lookup-policy-mahalanobis-metal-float32.m \
$(srcdir)/lookup-policy-delaunay-metal-float32.m \
$(srcdir)/lookup-policy-fhedt-metal-float32.m \
$(srcdir)/lookup-policy-gridlut-metal-float32.m \
$(srcdir)/lookup-policy-ordered-metal-float32.m \
$(srcdir)/lookup-policy-blockcull-metal-float32.m \
$(srcdir)/dither-policy-a-dither-metal-float32.m \
$(srcdir)/dither-policy-x-dither-metal-float32.m \
$(srcdir)/dither-policy-bluenoise-metal-float32.m \
$(srcdir)/dither-policy-fs-metal-float32.m \
$(srcdir)/dither-policy-atkinson-metal-float32.m \
$(srcdir)/dither-policy-jajuni-metal-float32.m \
$(srcdir)/dither-policy-stucki-metal-float32.m \
$(srcdir)/dither-policy-burkes-metal-float32.m \
$(srcdir)/dither-policy-sierra1-metal-float32.m \
$(srcdir)/dither-policy-sierra2-metal-float32.m \
$(srcdir)/dither-policy-sierra3-metal-float32.m \
$(srcdir)/dither-policy-lso2-metal-float32.m \
$(srcdir)/encoder-body-gpu-metal.m \
$(srcdir)/retained-plane-metal.m \
$(srcdir)/filter-sample-metal.m \
$(srcdir)/filter-sample-metal-float32.m \
$(srcdir)/palette-heckbert-metal-float32.m \
$(srcdir)/palette-kmeans-metal-float32.m \
$(srcdir)/palette-apply-metal-float32.m \
$(srcdir)/lookup-policy-6bit-metal-8bit-resident.m \
$(srcdir)/filter-colors-metal-float32.m \
$(srcdir)/gpu-ycbcr-metal.m \
$(srcdir)/decoder-gpu-metal.m \
$(srcdir)/palette-kmeans-metal.m \
$(srcdir)/palette-heckbert-gpu-metal.m \
$(srcdir)/palette-ward-metal.m \
$(srcdir)/progressive-gpu-metal.m
endif
if HAVE_CLIPBOARD_MACOS_APPKIT
libsixel_la_SOURCES += \
$(srcdir)/clipboard_macos.m
endif
if HAVE_CLIPBOARD_MACOS_CARBON
libsixel_la_SOURCES += \
$(srcdir)/clipboard_carbon.c
endif
endif
libsixel_la_CPPFLAGS = -I$(top_builddir)/include/ -I$(top_srcdir)/include \
                -I$(top_srcdir) $(AM_CPPFLAGS) \
                @THREAD_CPPFLAGS@ $(AMALGAMATION_CPPFLAGS)
libsixel_la_CFLAGS = $(CFLAGS) $(AM_CFLAGS) $(MAYBE_COVERAGE) \
                $(LIBCURL_CFLAGS) \
                $(LIBFETCH_CFLAGS) \
                $(WINHTTP_CFLAGS) \
                $(LIBPNG_CFLAGS) \
                $(LIBTIFF_CFLAGS) \
                $(LIBJPEG_CFLAGS) \
                $(LCMS2_CFLAGS) \
                $(LIBWEBP_CFLAGS) \
                $(LIBRSVG_CFLAGS) \
                $(GDK_PIXBUF_CFLAGS) \
                $(GD_CFLAGS) \
                $(WIC_CFLAGS) \
                $(COREGRAPHICS_CFLAGS) \
                $(QUICKLOOK_CFLAGS) \
                $(METAL_CFLAGS) \
                $(VULKAN_CFLAGS) \
                $(SHADERC_CFLAGS) \
                $(CLIPBOARD_CFLAGS) \
                @THREAD_CFLAGS@
if BUILDING_ON_WINDOWS
libsixel_la_LDFLAGS = -no-undefined -version-info $(LS_LTVERSION) \
                $(MAYBE_MSVC_DLL_DRIVER_FLAG) $(MAYBE_COVERAGE) \
                $(LIBSIXEL_LDFLAGS)
else
libsixel_la_LDFLAGS = -version-info $(LS_LTVERSION) \
                $(MAYBE_COVERAGE) $(LIBSIXEL_LDFLAGS)
endif
libsixel_la_LIBADD = $(FLOAT_LOOKUP_LIB) -lm \
                $(LIBCURL_LIBS) \
                $(LIBFETCH_LIBS) \
                $(WINHTTP_LIBS) \
                $(LIBPNG_LIBS) \
                $(LIBTIFF_LIBS) \
                $(LIBJPEG_LIBS) \
                $(LCMS2_LIBS) \
                $(LIBWEBP_LIBS) \
                $(LIBRSVG_LIBS) \
                $(GDK_PIXBUF_LIBS) \
                $(GD_LIBS) \
                $(WIC_LIBS) \
                $(COREGRAPHICS_LIBS) \
                $(QUICKLOOK_LIBS) \
                $(METAL_LIBS) \
                $(VULKAN_LIBS) \
                $(SHADERC_LIBS) \
                $(CLIPBOARD_LIBS) \
                @THREAD_LIBS@

dist_man_MANS = $(srcdir)/sixel.5
EXTRA_DIST = $(srcdir)/rgblookup.gperf \
             $(srcdir)/classid-factory.gperf \
             $(srcdir)/classid-service.gperf

.PHONY: libobjs

# Build only the libtool object set for libsixel.
#
# This target lets the top-level Makefile overlap executable object
# compilation in other directories with the libsixel link step.
if OPENVMS_GNV
# GNV make can report the following libtool object target as failed after a
# successful compile when many libtool objects are prerequisites of one target.
# Invoke one recursive make per object so each compile has a fresh make state.
libobjs:
	@set -e; \
	for obj in $(libsixel_la_OBJECTS); do \
		$(MAKE) $(AM_MAKEFLAGS) "$$obj" || exit $$?; \
	done
else
libobjs: $(libsixel_la_OBJECTS)
endif

GPERF_OPT=--ignore-case --language=ANSI-C
GPERF_FACTORY_CLASSID_OPT=--language=ANSI-C \
                  -m5 \
                  -t \
                  -H sixel_factory_classid_hash \
                  -W sixel_factory_classid_wordlist
GPERF_SERVICEID_OPT=--language=ANSI-C \
                  -k1 \
                  -H sixel_components_serviceid_hash \
                  -W sixel_components_serviceid_wordlist

LOOKUP_POLICY_CLASSID_INPUTS = \
    $(srcdir)/lookup-policy-5bit.h \
    $(srcdir)/lookup-policy-6bit.h \
    $(srcdir)/lookup-policy-certlut.h \
    $(srcdir)/lookup-policy-eytzinger.h \
    $(srcdir)/lookup-policy-fhedt.h \
    $(srcdir)/lookup-policy-mahalanobis.h \
    $(srcdir)/lookup-policy-mono-darkbg.h \
    $(srcdir)/lookup-policy-mono-lightbg.h \
    $(srcdir)/lookup-policy-none-cpu-8bit.h \
    $(srcdir)/lookup-policy-none-cpu-float32.h \
    $(srcdir)/lookup-policy-rbc.h \
    $(srcdir)/lookup-policy-vptree.h \
    $(srcdir)/lookup-policy-delaunay.h \
    $(srcdir)/lookup-policy-gridlut-cpu-8bit.h \
    $(srcdir)/lookup-policy-gridlut-cpu-float32.h \
    $(srcdir)/lookup-policy-ordered.h \
    $(srcdir)/lookup-policy-blockcull.h \
    $(srcdir)/lookup-policy-none-metal-8bit.h \
    $(srcdir)/lookup-policy-none-vulkan-8bit.h \
    $(srcdir)/lookup-policy-none-webgpu-8bit.h

DITHER_POLICY_CLASSID_INPUTS = \
    $(srcdir)/dither-policy-none-metal-8bit.h \
    $(srcdir)/dither-policy-none-vulkan-8bit.h \
    $(srcdir)/dither-policy-none-webgpu-8bit.h \
    $(srcdir)/dither-policy-none-metal-float32.h \
    $(srcdir)/lookup-policy-ordered-metal-float32.h \
    $(srcdir)/dither-policy-a-dither-metal-float32.h \
    $(srcdir)/dither-policy-x-dither-metal-float32.h \
    $(srcdir)/dither-policy-bluenoise-metal-float32.h \
    $(srcdir)/dither-policy-fs-metal-float32.h \
    $(srcdir)/dither-policy-fs-metal-8bit.h \
    $(srcdir)/dither-policy-atkinson-metal-8bit.h \
    $(srcdir)/dither-policy-jajuni-metal-8bit.h \
    $(srcdir)/dither-policy-stucki-metal-8bit.h \
    $(srcdir)/dither-policy-burkes-metal-8bit.h \
    $(srcdir)/dither-policy-sierra1-metal-8bit.h \
    $(srcdir)/dither-policy-sierra2-metal-8bit.h \
    $(srcdir)/dither-policy-sierra3-metal-8bit.h \
    $(srcdir)/dither-policy-lso2-metal-8bit.h \
    $(srcdir)/dither-policy-atkinson-metal-float32.h \
    $(srcdir)/dither-policy-jajuni-metal-float32.h \
    $(srcdir)/dither-policy-stucki-metal-float32.h \
    $(srcdir)/dither-policy-burkes-metal-float32.h \
    $(srcdir)/dither-policy-sierra1-metal-float32.h \
    $(srcdir)/dither-policy-sierra2-metal-float32.h \
    $(srcdir)/dither-policy-sierra3-metal-float32.h \
    $(srcdir)/dither-policy-lso2-metal-float32.h \
    $(srcdir)/dither-policy-a-dither-gpu.h \
    $(srcdir)/dither-policy-x-dither-gpu.h \
    $(srcdir)/dither-policy-bluenoise-gpu.h \
    $(srcdir)/dither-policy-none-cpu-8bit.h \
    $(srcdir)/dither-policy-none-cpu-float32.h \
    $(srcdir)/dither-policy-fs.h \
    $(srcdir)/dither-policy-atkinson.h \
    $(srcdir)/dither-policy-jajuni.h \
    $(srcdir)/dither-policy-stucki.h \
    $(srcdir)/dither-policy-burkes.h \
    $(srcdir)/dither-policy-sierra1.h \
    $(srcdir)/dither-policy-sierra2.h \
    $(srcdir)/dither-policy-sierra3.h \
    $(srcdir)/dither-policy-lso2-gpu.h \
    $(srcdir)/dither-policy-fs-gpu.h \
    $(srcdir)/dither-policy-atkinson-gpu.h \
    $(srcdir)/dither-policy-jajuni-gpu.h \
    $(srcdir)/dither-policy-stucki-gpu.h \
    $(srcdir)/dither-policy-burkes-gpu.h \
    $(srcdir)/dither-policy-sierra1-gpu.h \
    $(srcdir)/dither-policy-sierra2-gpu.h \
    $(srcdir)/dither-policy-sierra3-gpu.h \
    $(srcdir)/dither-policy-lso2.h \
    $(srcdir)/dither-policy-a-dither.h \
    $(srcdir)/dither-policy-x-dither.h \
    $(srcdir)/dither-policy-bluenoise.h

LOADER_COMPONENT_CLASSID_INPUTS = \
    $(srcdir)/loader-builtin.h \
    $(srcdir)/loader-coregraphics.h \
    $(srcdir)/loader-gd.h \
    $(srcdir)/loader-gdk-pixbuf2.h \
    $(srcdir)/loader-gnome-thumbnailer.h \
    $(srcdir)/loader-libjpeg.h \
    $(srcdir)/loader-libpng.h \
    $(srcdir)/loader-librsvg.h \
    $(srcdir)/loader-libtiff.h \
    $(srcdir)/loader-libwebp.h \
    $(srcdir)/loader-quicklook.h \
    $(srcdir)/loader-wic.h

FACTORY_CLASSID_INPUTS = \
    $(LOOKUP_POLICY_CLASSID_INPUTS) \
    $(DITHER_POLICY_CLASSID_INPUTS) \
    $(LOADER_COMPONENT_CLASSID_INPUTS) \
    $(srcdir)/encode-result.h \
    $(srcdir)/sixel-writer.h \
    $(srcdir)/encoder-core.h \
    $(srcdir)/chunk.h \
    $(srcdir)/frame.h \
    $(srcdir)/palette.h \
    $(srcdir)/palette-heckbert-gpu.h \
    $(srcdir)/loader-manager.h \
    $(srcdir)/timeline-logger.h \
    $(srcdir)/lookup-policy-blockcull-metal-float32.h \
    $(srcdir)/lookup-policy-5bit-metal-float32.h \
    $(srcdir)/lookup-policy-6bit-metal-float32.h \
    $(srcdir)/lookup-policy-gridlut-metal-float32.h \
    $(srcdir)/lookup-policy-certlut-metal-float32.h \
    $(srcdir)/lookup-policy-eytzinger-metal-float32.h \
    $(srcdir)/lookup-policy-vptree-metal-float32.h \
    $(srcdir)/lookup-policy-rbc-metal-float32.h \
    $(srcdir)/lookup-policy-mahalanobis-metal-float32.h \
    $(srcdir)/lookup-policy-delaunay-metal-float32.h \
    $(srcdir)/lookup-policy-fhedt-metal-float32.h

SERVICEID_CLASSID_INPUTS = \
    $(srcdir)/factory.h \
    $(srcdir)/timeline-writer.h \
    $(srcdir)/threadpool.h

# Attribute diagnostics and coverage to the distributed C headers. gperf's
# input #line paths depend on the generator's working directory.
# Keep this recipe tab-indented; GNU make requires tabs for commands.
gen-rgblookup: $(srcdir)/rgblookup.gperf
	gperf -C -N lookup_rgb $(GPERF_OPT) $<  |\
	sed -e '/^#line /d' -e 's/{""}/\{"", 0, 0, 0\}/g'          |\
	astyle                                  > $(srcdir)/rgblookup.h
	printf '%s\n' '#undef TOTAL_KEYWORDS'    \
	              '#undef MIN_WORD_LENGTH'   \
	              '#undef MAX_WORD_LENGTH'   \
	              '#undef MIN_HASH_VALUE'    \
	              '#undef MAX_HASH_VALUE'    \
	        >> $(srcdir)/rgblookup.h

# Keep this recipe tab-indented; GNU make requires tabs for commands.
gen-classid: $(FACTORY_CLASSID_INPUTS) $(SERVICEID_CLASSID_INPUTS)
	$(AWK) -f $(top_srcdir)/tools/gen_factory_classid_gperf.awk \
	        $(FACTORY_CLASSID_INPUTS) > $(srcdir)/classid-factory.gperf
	gperf -C -N sixel_factory_classid_lookup $(GPERF_FACTORY_CLASSID_OPT) \
	        $(srcdir)/classid-factory.gperf                              |\
	sed -e '/^#line /d' -e 's/{""}/\{"", 0\}/g'                   \
	        > $(srcdir)/classid-factory.h
	printf '%s\n' '#undef TOTAL_KEYWORDS'                                \
	              '#undef MIN_WORD_LENGTH'                               \
	              '#undef MAX_WORD_LENGTH'                               \
	              '#undef MIN_HASH_VALUE'                                \
	              '#undef MAX_HASH_VALUE'                                \
	        >> $(srcdir)/classid-factory.h
	$(AWK) -f $(top_srcdir)/tools/gen_serviceid_gperf.awk \
	        $(SERVICEID_CLASSID_INPUTS) > $(srcdir)/classid-service.gperf
	gperf -C -N sixel_components_serviceid_lookup $(GPERF_SERVICEID_OPT) \
	        $(srcdir)/classid-service.gperf                              |\
	sed -e '/^#line /d' -e 's/{""}/\{"", 0\}/g'                   \
	        > $(srcdir)/classid-service.h
	printf '%s\n' '#undef TOTAL_KEYWORDS'                                \
	              '#undef MIN_WORD_LENGTH'                               \
	              '#undef MAX_WORD_LENGTH'                               \
	              '#undef MIN_HASH_VALUE'                                \
	              '#undef MAX_HASH_VALUE'                                \
	        >> $(srcdir)/classid-service.h



if WITH_SHEBANG_FILE
SIXEL_SHEBANG_TARGETS = $(check_PROGRAMS)
SIXEL_SHEBANG_STAMP =

check-local: $(SIXEL_SHEBANG_STAMP)

# Keep this recipe tab-indented; GNU make requires tabs for commands.
$(SIXEL_SHEBANG_STAMP): $(SIXEL_SHEBANG_TARGETS)
	@if test -n "$(SIXEL_SHEBANG_TARGETS)"; then \
	        $(SIXEL_SHEBANG_HELPER) "$(SIXEL_SHEBANG_FILE)" \
	                $(SIXEL_SHEBANG_TARGETS); \
	fi
	@touch $@

CLEANFILES += $(SIXEL_SHEBANG_STAMP)
endif

include $(top_srcdir)/build-aux/dependency-bootstrap.am

webgpu_shaders = \
    dither-diffusion.wgsl \
    dither-diffusion-batch.wgsl \
    dither-diffusion-fixed.wgsl \
    dither-diffusion-pack.wgsl \
    dither-diffusion-point.wgsl \
    dither-policy-a-dither.wgsl \
    dither-policy-atkinson.wgsl \
    dither-policy-bluenoise.wgsl \
    dither-policy-burkes.wgsl \
    dither-policy-fs.wgsl \
    dither-policy-jajuni.wgsl \
    dither-policy-lso2.wgsl \
    dither-policy-none-webgpu-8bit.wgsl \
    dither-policy-sierra1.wgsl \
    dither-policy-sierra2.wgsl \
    dither-policy-sierra3.wgsl \
    dither-policy-stucki.wgsl \
    dither-policy-x-dither.wgsl \
    encoder-body-webgpu.wgsl \
    filter-sample-gpu.wgsl \
    gpu-palette.wgsl \
    gpu-palette-webgpu-8bit-batch.wgsl \
    gpu-palette-webgpu-8bit-point.wgsl \
    lookup-policy-5bit.wgsl \
    lookup-policy-6bit.wgsl \
    lookup-policy-blockcull.wgsl \
    lookup-policy-cell.wgsl \
    lookup-policy-certlut.wgsl \
    lookup-policy-delaunay.wgsl \
    lookup-policy-eytzinger.wgsl \
    lookup-policy-fhedt.wgsl \
    lookup-policy-gridlut.wgsl \
    lookup-policy-mahalanobis.wgsl \
    lookup-policy-none-webgpu-8bit.wgsl \
    lookup-policy-ordered.wgsl \
    lookup-policy-rbc.wgsl \
    lookup-policy-table.wgsl \
    lookup-policy-vptree.wgsl

# The amalgamation generator emits WGSL headers even without WebGPU support.
webgpu_headers = $(webgpu_shaders:.wgsl=-wgsl.inc.h)
CLEANFILES += $(webgpu_headers)

if HAVE_WEBGPU
if !WANT_AMALGAMATED_LIB
libsixel_la_SOURCES += $(srcdir)/dither-diffusion-webgpu.c \
    $(srcdir)/encoder-body-gpu-webgpu.c \
    $(srcdir)/filter-sample-webgpu.c \
    $(srcdir)/gpu-palette-webgpu.c
endif
BUILT_SOURCES += $(webgpu_headers)
# Depend on generated headers without overriding Automake's compile recipes
# for individual objects. This also supports direct parallel library builds.
webgpu_consumers = \
    libsixel_la-dither-diffusion-webgpu.lo \
    libsixel_la-dither-policy-a-dither-gpu.lo \
    libsixel_la-dither-policy-atkinson-gpu.lo \
    libsixel_la-dither-policy-bluenoise-gpu.lo \
    libsixel_la-dither-policy-burkes-gpu.lo \
    libsixel_la-dither-policy-fs-gpu.lo \
    libsixel_la-dither-policy-jajuni-gpu.lo \
    libsixel_la-dither-policy-lso2-gpu.lo \
    libsixel_la-dither-policy-none-webgpu-8bit.lo \
    libsixel_la-dither-policy-sierra1-gpu.lo \
    libsixel_la-dither-policy-sierra2-gpu.lo \
    libsixel_la-dither-policy-sierra3-gpu.lo \
    libsixel_la-dither-policy-stucki-gpu.lo \
    libsixel_la-dither-policy-x-dither-gpu.lo \
    libsixel_la-encoder-body-gpu-webgpu.lo \
    libsixel_la-filter-sample-webgpu.lo \
    libsixel_la-gpu-palette-webgpu.lo \
    libsixel_la-lookup-policy-5bit-gpu.lo \
    libsixel_la-lookup-policy-6bit-gpu.lo \
    libsixel_la-lookup-policy-blockcull-gpu.lo \
    libsixel_la-lookup-policy-certlut-gpu.lo \
    libsixel_la-lookup-policy-delaunay-gpu.lo \
    libsixel_la-lookup-policy-eytzinger-gpu.lo \
    libsixel_la-lookup-policy-fhedt-gpu.lo \
    libsixel_la-lookup-policy-gridlut-gpu.lo \
    libsixel_la-lookup-policy-mahalanobis-gpu.lo \
    libsixel_la-lookup-policy-none-webgpu-8bit.lo \
    libsixel_la-lookup-policy-ordered-gpu.lo \
    libsixel_la-lookup-policy-rbc-gpu.lo \
    libsixel_la-lookup-policy-vptree-gpu.lo
$(webgpu_consumers): $(webgpu_headers)
%-wgsl.inc.h: $(srcdir)/%.wgsl $(top_srcdir)/tools/embed-metal.sh $(top_srcdir)/tools/embed-metal.awk
	$(AM_V_GEN)AWK="$(AWK)" $(SHELL) $(top_srcdir)/tools/embed-metal.sh "$<" "$@"
endif

EXTRA_DIST += dither-diffusion-webgpu.h
EXTRA_DIST += $(webgpu_shaders) lso2.key lso2-gpu.key $(SIXEL_METAL_INPUTS) generated-metal/meson.build \
    $(SIXEL_VULKAN_INPUTS) generated-vulkan/meson.build
