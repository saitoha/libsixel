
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
    $(srcdir)/dither-cost-metal-8bit.metal \
    $(srcdir)/dither-cost-metal-float32.metal \
    $(srcdir)/dither-policy-fs-metal-8bit.metal \
    $(srcdir)/dither-policy-atkinson-metal-8bit.metal \
    $(srcdir)/dither-policy-jajuni-metal-8bit.metal \
    $(srcdir)/dither-policy-stucki-metal-8bit.metal \
    $(srcdir)/dither-policy-burkes-metal-8bit.metal \
    $(srcdir)/dither-policy-sierra1-metal-8bit.metal \
    $(srcdir)/dither-policy-sierra2-metal-8bit.metal \
    $(srcdir)/dither-policy-sierra3-metal-8bit.metal \
    $(srcdir)/retained-plane-metal-8bit.metal \
    $(srcdir)/filter-sample-metal-8bit.metal \
    $(srcdir)/filter-sample-metal-float32.metal \
    $(srcdir)/palette-heckbert-metal-float32.metal \
    $(srcdir)/palette-kmeans-metal-float32.metal \
    $(srcdir)/palette-apply-metal-float32-grid.metal \
    $(srcdir)/palette-apply-metal-float32-cache.metal \
    $(srcdir)/palette-snap-metal-float32.metal \
    $(srcdir)/palette-cover-metal-float32.metal \
    $(srcdir)/lookup-policy-6bit-metal-8bit-resident.metal \
    $(srcdir)/filter-colors-metal-float32.metal \
    $(srcdir)/refresh-spatial-metal-float32.metal \
    $(srcdir)/decoder-metal-8bit.metal \
    $(srcdir)/encoder-body-metal-8bit.metal \
    $(srcdir)/palette-output-metal-float32.metal \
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
    $(srcdir)/palette-heckbert-metal-8bit.metal \
    $(srcdir)/palette-ward-metal-float32.metal \
    $(srcdir)/palette-ward-metal-float32-moments.metal \
    $(srcdir)/palette-ward-metal-float32-heckbert.metal \
    $(srcdir)/palette-ward-metal-float32-resident.metal \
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
    $(srcdir)/gpu-retained-metal-float32.metal \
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
    $(srcdir)/dequant-fast4-metal-8bit.metal \
    $(srcdir)/scale-ycbcr-metal-8bit-fixed.metal \
    $(srcdir)/scale-ycbcr-metal-8bit.metal \
    $(srcdir)/scale-ycbcr-metal-float32.metal \
    $(srcdir)/lookup-policy-none-metal-8bit-gemm.metal \
    $(srcdir)/lookup-policy-blockcull-metal-8bit.metal \
    $(srcdir)/lookup-policy-fhedt-metal-8bit.metal \
    $(srcdir)/lookup-policy-5bit-metal-8bit.metal \
    $(srcdir)/lookup-policy-6bit-metal-8bit.metal \
    $(srcdir)/dither-policy-none-metal-8bit-prefix.metal \
    $(srcdir)/dither-policy-none-metal-8bit-body.metal \
    $(srcdir)/dither-policy-none-metal-8bit-query.metal \
    $(srcdir)/dither-policy-a-dither-metal-8bit-prefix.metal \
    $(srcdir)/dither-policy-a-dither-metal-8bit.metal \
    $(srcdir)/dither-policy-a-dither-metal-8bit-query.metal \
    $(srcdir)/dither-policy-x-dither-metal-8bit-prefix.metal \
    $(srcdir)/dither-policy-x-dither-metal-8bit.metal \
    $(srcdir)/dither-policy-x-dither-metal-8bit-query.metal \
    $(srcdir)/dither-policy-bluenoise-metal-8bit-prefix.metal \
    $(srcdir)/dither-policy-bluenoise-metal-8bit.metal \
    $(srcdir)/dither-policy-bluenoise-metal-8bit-query.metal
SIXEL_METAL_FRAGMENTS = $(patsubst $(srcdir)/%.metal,generated-metal/%-shader.inc.h,$(SIXEL_METAL_INPUTS))
# The "vulkan.lookup-rgb8.v1" programs. Every GLSL chunk is embedded as
# text: the runtime composes consumer prefix, lookup policy and consumer
# body, and that exact text identifies the program. With glslc the whole
# (consumer x policy) matrix and every policy builder is also compiled to
# SPIR-V; libshaderc compiles any other composition at runtime.
SIXEL_VULKAN_BUILDER_PREFIX = $(srcdir)/lookup-builder-vulkan-8bit-prefix.glsl
SIXEL_VULKAN_POLICIES = $(srcdir)/lookup-policy-none-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-fhedt-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-5bit-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-6bit-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-eytzinger-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-ordered-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-vptree-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-rbc-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-mahalanobis-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-certlut-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-gridlut-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-blockcull-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-delaunay-vulkan-8bit.glsl
SIXEL_VULKAN_CONSUMER_PAIRS = $(srcdir)/dither-policy-none-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-none-vulkan-8bit-body.glsl \
    $(srcdir)/dither-policy-a-dither-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-a-dither-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-x-dither-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-x-dither-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-bluenoise-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-bluenoise-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-lso2-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-lso2-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-fs-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-fs-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-atkinson-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-atkinson-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-jajuni-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-jajuni-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-stucki-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-stucki-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-burkes-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-burkes-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-sierra1-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-sierra1-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-sierra2-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-sierra2-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-sierra3-vulkan-8bit-prefix.glsl:$(srcdir)/dither-policy-sierra3-vulkan-8bit.glsl
SIXEL_VULKAN_STAGES = $(srcdir)/decoder-vulkan-8bit.glsl \
    $(srcdir)/dequant-fast4-vulkan-8bit.glsl \
    $(srcdir)/scale-ycbcr-vulkan-8bit-fixed.glsl \
    $(srcdir)/scale-ycbcr-vulkan-8bit.glsl \
    $(srcdir)/filter-sample-vulkan-8bit.glsl \
    $(srcdir)/palette-kmeans-vulkan-float32.glsl \
    $(srcdir)/palette-ward-vulkan-float32.glsl \
    $(srcdir)/filter-colors-vulkan-float32.glsl \
    $(srcdir)/palette-kmeans-vulkan-float32-staged.glsl \
    $(srcdir)/palette-resident-vulkan-float32.glsl \
    $(srcdir)/dither-map-vulkan-float32.glsl \
    $(srcdir)/palette-resident-vulkan-8bit.glsl \
    $(srcdir)/palette-ward-vulkan-float32-resident.glsl \
    $(srcdir)/palette-heckbert-vulkan-8bit.glsl \
    $(srcdir)/retained-plane-vulkan-8bit.glsl \
    $(srcdir)/encoder-body-vulkan-8bit.glsl \
    $(srcdir)/encoder-body-vulkan-8bit-emit.glsl \
    $(srcdir)/encoder-body-vulkan-8bit-copy.glsl \
    $(srcdir)/progressive-repair-vulkan-float32-scan.glsl \
    $(srcdir)/progressive-repair-vulkan-float32-lookup.glsl
SIXEL_VULKAN_INPUTS = $(SIXEL_VULKAN_STAGES) \
    $(srcdir)/dither-point-vulkan-float32.glsl \
    $(srcdir)/lookup-builder-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-none-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-none-vulkan-8bit-body.glsl \
    $(srcdir)/dither-policy-a-dither-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-a-dither-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-x-dither-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-x-dither-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-bluenoise-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-bluenoise-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-lso2-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-lso2-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-fs-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-fs-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-atkinson-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-atkinson-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-jajuni-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-jajuni-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-stucki-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-stucki-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-burkes-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-burkes-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-sierra1-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-sierra1-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-sierra2-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-sierra2-vulkan-8bit.glsl \
    $(srcdir)/dither-policy-sierra3-vulkan-8bit-prefix.glsl \
    $(srcdir)/dither-policy-sierra3-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-none-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-fhedt-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-5bit-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-6bit-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-eytzinger-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-ordered-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-vptree-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-rbc-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-mahalanobis-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-certlut-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-gridlut-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-blockcull-vulkan-8bit.glsl \
    $(srcdir)/lookup-policy-delaunay-vulkan-8bit.glsl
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
    libsixel_la-decoder-vulkan-8bit.lo \
    libsixel_la-gpu-dequant-vulkan.lo \
    libsixel_la-scale-ycbcr-vulkan-8bit-fixed.lo \
    libsixel_la-scale-ycbcr-vulkan-8bit.lo \
    libsixel_la-palette-kmeans-vulkan-float32-refine.lo \
    libsixel_la-palette-ward-vulkan-float32.lo \
    libsixel_la-filter-colors-vulkan-float32.lo \
    libsixel_la-palette-kmeans-vulkan-float32-staged.lo \
    libsixel_la-palette-resident-vulkan-float32.lo \
    libsixel_la-dither-point-vulkan-float32.lo \
    libsixel_la-palette-resident-vulkan-8bit.lo \
    libsixel_la-palette-heckbert-vulkan-8bit.lo \
    libsixel_la-filter-sample-vulkan-8bit.lo \
    libsixel_la-retained-plane-vulkan-8bit.lo \
    libsixel_la-encoder-body-vulkan-8bit.lo \
    libsixel_la-progressive-repair-vulkan-float32.lo \
    libsixel_la-dither-policy-lso2-vulkan-8bit.lo \
    libsixel_la-dither-policy-none-vulkan-8bit.lo \
    libsixel_la-dither-policy-a-dither-vulkan-8bit.lo \
    libsixel_la-dither-policy-x-dither-vulkan-8bit.lo \
    libsixel_la-dither-policy-bluenoise-vulkan-8bit.lo \
    libsixel_la-dither-policy-fs-vulkan-8bit.lo \
    libsixel_la-dither-policy-atkinson-vulkan-8bit.lo \
    libsixel_la-dither-policy-jajuni-vulkan-8bit.lo \
    libsixel_la-dither-policy-stucki-vulkan-8bit.lo \
    libsixel_la-dither-policy-burkes-vulkan-8bit.lo \
    libsixel_la-dither-policy-sierra1-vulkan-8bit.lo \
    libsixel_la-dither-policy-sierra2-vulkan-8bit.lo \
    libsixel_la-dither-policy-sierra3-vulkan-8bit.lo \
    libsixel_la-lookup-policy-none-vulkan-8bit.lo \
    libsixel_la-lookup-policy-fhedt-vulkan-8bit.lo \
    libsixel_la-lookup-policy-5bit-vulkan-8bit.lo \
    libsixel_la-lookup-policy-6bit-vulkan-8bit.lo \
    libsixel_la-lookup-policy-eytzinger-vulkan-8bit.lo \
    libsixel_la-lookup-policy-ordered-vulkan-8bit.lo \
    libsixel_la-lookup-policy-vptree-vulkan-8bit.lo \
    libsixel_la-lookup-policy-rbc-vulkan-8bit.lo \
    libsixel_la-lookup-policy-mahalanobis-vulkan-8bit.lo \
    libsixel_la-lookup-policy-certlut-vulkan-8bit.lo \
    libsixel_la-lookup-policy-gridlut-vulkan-8bit.lo \
    libsixel_la-lookup-policy-blockcull-vulkan-8bit.lo \
    libsixel_la-lookup-policy-delaunay-vulkan-8bit.lo
$(SIXEL_VULKAN_CONSUMERS): $(SIXEL_VULKAN_FRAGMENTS)

generated-metal/%-shader.inc.h: $(srcdir)/%.metal \
        $(top_srcdir)/tools/embed-metal.sh $(top_srcdir)/tools/embed-metal.awk
	$(AM_V_GEN)AWK="$(AWK)" $(SHELL) $(top_srcdir)/tools/embed-metal.sh "$<" "$@"

# The phased top-level build requests objects directly, bypassing all and
# BUILT_SOURCES. Declare each actual consumer as well as the all prerequisite.
SIXEL_METAL_CONSUMERS = \
    libsixel_la-palette-ward-metal-float32.lo \
    libsixel_la-palette-resident-metal-8bit.lo \
    libsixel_la-dither-policy-lso2-metal-8bit.lo \
    libsixel_la-dither-policy-none-metal-8bit.lo \
    libsixel_la-dither-policy-a-dither-metal-8bit.lo \
    libsixel_la-dither-policy-x-dither-metal-8bit.lo \
    libsixel_la-dither-policy-bluenoise-metal-8bit.lo \
    libsixel_la-dither-policy-fs-metal-8bit.lo \
    libsixel_la-dither-policy-atkinson-metal-8bit.lo \
    libsixel_la-dither-policy-jajuni-metal-8bit.lo \
    libsixel_la-dither-policy-stucki-metal-8bit.lo \
    libsixel_la-dither-policy-burkes-metal-8bit.lo \
    libsixel_la-dither-policy-sierra1-metal-8bit.lo \
    libsixel_la-dither-policy-sierra2-metal-8bit.lo \
    libsixel_la-dither-policy-sierra3-metal-8bit.lo \
    libsixel_la-retained-plane-metal-8bit.lo \
    libsixel_la-filter-sample-metal-8bit.lo \
    libsixel_la-filter-sample-metal-float32.lo \
    libsixel_la-palette-heckbert-metal-float32.lo \
    libsixel_la-palette-kmeans-metal-float32.lo \
    libsixel_la-palette-apply-metal-float32.lo \
    libsixel_la-palette-cover-metal-float32.lo \
    libsixel_la-palette-snap-metal-float32.lo \
    libsixel_la-lookup-policy-6bit-metal-8bit-resident.lo \
    libsixel_la-filter-colors-metal-float32.lo \
    libsixel_la-refresh-spatial-metal-float32.lo \
    libsixel_la-scale-ycbcr-metal-8bit-fixed.lo \
    libsixel_la-scale-ycbcr-metal-8bit.lo \
    libsixel_la-scale-ycbcr-metal-float32.lo \
    libsixel_la-decoder-metal-8bit.lo \
    libsixel_la-encoder-body-metal-8bit.lo \
    libsixel_la-lookup-policy-ordered-metal-8bit.lo \
    libsixel_la-lookup-policy-none-metal-8bit.lo \
    libsixel_la-lookup-policy-eytzinger-metal-8bit.lo \
    libsixel_la-lookup-policy-gridlut-metal-8bit.lo \
    libsixel_la-lookup-policy-blockcull-metal-8bit.lo \
    libsixel_la-lookup-policy-5bit-metal-8bit.lo \
    libsixel_la-lookup-policy-6bit-metal-8bit.lo \
    libsixel_la-lookup-policy-fhedt-metal-8bit.lo \
    libsixel_la-lookup-policy-delaunay-metal-8bit.lo \
    libsixel_la-lookup-policy-vptree-metal-8bit.lo \
    libsixel_la-lookup-policy-rbc-metal-8bit.lo \
    libsixel_la-lookup-policy-mahalanobis-metal-8bit.lo \
    libsixel_la-lookup-policy-certlut-metal-8bit.lo \
    libsixel_la-gpu-palette-metal.lo \
    libsixel_la-dither-policy-none-metal-float32.lo \
    libsixel_la-gpu-retained-metal-float32.lo \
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
    libsixel_la-dither-cost-metal-float32.lo \
    libsixel_la-palette-heckbert-metal-8bit.lo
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
    $(srcdir)/lookup-policy-ordered-cpu-float32.c \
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
                $(srcdir)/retained-plane-device.c \
                $(srcdir)/retained-plane-device.h \
                $(srcdir)/gpu-runtime-metal.h \
                $(srcdir)/encoder-body-device.h \
                $(srcdir)/encoder-body-metal-8bit.h \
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
                $(srcdir)/lookup-policy-mono-darkbg-cpu-8bit.c \
                $(srcdir)/lookup-policy-mono-darkbg-cpu-float32.c \
                $(srcdir)/lookup-policy-mono-lightbg-cpu-8bit.c \
                $(srcdir)/lookup-policy-mono-lightbg-cpu-float32.c \
                $(srcdir)/lookup-policy-certlut-cpu-8bit.c \
                $(srcdir)/lookup-policy-certlut-cpu-float32.c \
                $(srcdir)/lookup-policy-5bit-cpu-8bit.c \
                $(srcdir)/lookup-policy-5bit-cpu-float32.c \
                $(srcdir)/lookup-policy-6bit-cpu-8bit.c \
                $(srcdir)/lookup-policy-6bit-cpu-float32.c \
                $(srcdir)/lookup-policy-eytzinger-cpu-8bit.c \
                $(srcdir)/lookup-policy-eytzinger-cpu-float32.c \
                $(srcdir)/lookup-policy-fhedt-cpu-8bit.c \
                $(srcdir)/lookup-policy-fhedt-cpu-float32.c \
                $(srcdir)/lookup-policy-vptree-cpu-8bit.c \
                $(srcdir)/lookup-policy-vptree-cpu-float32.c \
                $(srcdir)/lookup-policy-delaunay-cpu-8bit.c \
                $(srcdir)/lookup-policy-delaunay-cpu-float32.c \
                $(srcdir)/lookup-policy-gridlut-cpu-8bit.c \
                $(srcdir)/lookup-policy-ordered-cpu-8bit.c \
                $(srcdir)/lookup-policy-blockcull-cpu-8bit.c \
                $(srcdir)/lookup-policy-blockcull-cpu-float32.c \
                $(srcdir)/lookup-policy-rbc-cpu-8bit.c \
                $(srcdir)/lookup-policy-rbc-cpu-float32.c \
                $(srcdir)/lookup-policy-mahalanobis-cpu-8bit.c \
                $(srcdir)/lookup-policy-mahalanobis-cpu-float32.c \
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
                $(srcdir)/lookup-policy-mono-darkbg-cpu-8bit.h \
                $(srcdir)/lookup-policy-mono-darkbg-cpu-float32.h \
                $(srcdir)/lookup-policy-mono-lightbg-cpu-8bit.h \
                $(srcdir)/lookup-policy-mono-lightbg-cpu-float32.h \
                $(srcdir)/lookup-policy-certlut-cpu-8bit.h \
                $(srcdir)/lookup-policy-certlut-cpu-float32.h \
    $(srcdir)/lookup-policy-certlut-metal-8bit.h \
    $(srcdir)/lookup-policy-certlut-vulkan-8bit.h \
    $(srcdir)/lookup-policy-certlut-webgpu-8bit.h \
                $(srcdir)/lookup-policy-5bit-cpu-8bit.h \
                $(srcdir)/lookup-policy-5bit-cpu-float32.h \
    $(srcdir)/lookup-policy-5bit-metal-8bit.h \
    $(srcdir)/lookup-policy-5bit-vulkan-8bit.h \
    $(srcdir)/lookup-policy-5bit-webgpu-8bit.h \
                $(srcdir)/lookup-policy-6bit-cpu-8bit.h \
                $(srcdir)/lookup-policy-6bit-cpu-float32.h \
    $(srcdir)/lookup-policy-6bit-metal-8bit.h \
    $(srcdir)/lookup-policy-6bit-vulkan-8bit.h \
    $(srcdir)/lookup-policy-6bit-webgpu-8bit.h \
                $(srcdir)/lookup-policy-eytzinger-cpu-8bit.h \
                $(srcdir)/lookup-policy-eytzinger-cpu-float32.h \
    $(srcdir)/lookup-policy-eytzinger-metal-8bit.h \
    $(srcdir)/lookup-policy-eytzinger-vulkan-8bit.h \
    $(srcdir)/lookup-policy-eytzinger-webgpu-8bit.h \
                $(srcdir)/lookup-policy-fhedt-cpu-8bit.h \
                $(srcdir)/lookup-policy-fhedt-cpu-float32.h \
    $(srcdir)/lookup-policy-fhedt-metal-8bit.h \
    $(srcdir)/lookup-policy-fhedt-vulkan-8bit.h \
    $(srcdir)/lookup-policy-fhedt-webgpu-8bit.h \
                $(srcdir)/lookup-policy-vptree-cpu-8bit.h \
                $(srcdir)/lookup-policy-vptree-cpu-float32.h \
    $(srcdir)/lookup-policy-vptree-metal-8bit.h \
    $(srcdir)/lookup-policy-vptree-vulkan-8bit.h \
    $(srcdir)/lookup-policy-vptree-webgpu-8bit.h \
                $(srcdir)/lookup-policy-delaunay-cpu-8bit.h \
                $(srcdir)/lookup-policy-delaunay-cpu-float32.h \
    $(srcdir)/lookup-policy-delaunay-metal-8bit.h \
    $(srcdir)/lookup-policy-delaunay-vulkan-8bit.h \
    $(srcdir)/lookup-policy-delaunay-webgpu-8bit.h \
                $(srcdir)/lookup-policy-gridlut-cpu-8bit.h \
                $(srcdir)/lookup-policy-gridlut-cpu-float32.h \
    $(srcdir)/lookup-policy-gridlut-metal-8bit.h \
    $(srcdir)/lookup-policy-gridlut-vulkan-8bit.h \
    $(srcdir)/lookup-policy-gridlut-webgpu-8bit.h \
                $(srcdir)/lookup-policy-ordered-cpu-8bit.h \
                $(srcdir)/lookup-policy-ordered-cpu-float32.h \
                $(srcdir)/lookup-policy-blockcull-cpu-8bit.h \
                $(srcdir)/lookup-policy-blockcull-cpu-float32.h \
    $(srcdir)/lookup-policy-blockcull-metal-8bit.h \
    $(srcdir)/lookup-policy-blockcull-vulkan-8bit.h \
    $(srcdir)/lookup-policy-blockcull-webgpu-8bit.h \
                $(srcdir)/lookup-policy-rbc-cpu-8bit.h \
                $(srcdir)/lookup-policy-rbc-cpu-float32.h \
    $(srcdir)/lookup-policy-rbc-metal-8bit.h \
    $(srcdir)/lookup-policy-rbc-vulkan-8bit.h \
    $(srcdir)/lookup-policy-rbc-webgpu-8bit.h \
                $(srcdir)/lookup-policy-mahalanobis-cpu-8bit.h \
                $(srcdir)/lookup-policy-mahalanobis-cpu-float32.h \
    $(srcdir)/lookup-policy-mahalanobis-metal-8bit.h \
    $(srcdir)/lookup-policy-mahalanobis-vulkan-8bit.h \
    $(srcdir)/lookup-policy-mahalanobis-webgpu-8bit.h \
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
                $(srcdir)/palette-kmeans-refine.c \
                $(srcdir)/palette-kmeans-refine.h \
                $(srcdir)/palette-resident.h \
                $(srcdir)/palette-kmeans-metal-float32-refine.h \
                $(srcdir)/palette-kmeans-vulkan-float32-refine.h \
                $(srcdir)/palette-heckbert-metal-8bit.h \
                $(srcdir)/palette-heckbert-vulkan-8bit.h \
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
                $(srcdir)/dither-policy-fs-cpu-8bit.c \
                $(srcdir)/dither-policy-fs-cpu-float32.c \
                $(srcdir)/dither-policy-atkinson-cpu-8bit.c \
                $(srcdir)/dither-policy-atkinson-cpu-float32.c \
                $(srcdir)/dither-policy-jajuni-cpu-8bit.c \
                $(srcdir)/dither-policy-jajuni-cpu-float32.c \
                $(srcdir)/dither-policy-stucki-cpu-8bit.c \
                $(srcdir)/dither-policy-stucki-cpu-float32.c \
                $(srcdir)/dither-policy-burkes-cpu-8bit.c \
                $(srcdir)/dither-policy-burkes-cpu-float32.c \
                $(srcdir)/dither-policy-sierra1-cpu-8bit.c \
                $(srcdir)/dither-policy-sierra1-cpu-float32.c \
                $(srcdir)/dither-policy-sierra2-cpu-8bit.c \
                $(srcdir)/dither-policy-sierra2-cpu-float32.c \
                $(srcdir)/dither-policy-sierra3-cpu-8bit.c \
                $(srcdir)/dither-policy-sierra3-cpu-float32.c \
                $(srcdir)/dither-policy-a-dither-cpu-8bit.c \
                $(srcdir)/dither-policy-a-dither-cpu-float32.c \
                $(srcdir)/dither-policy-x-dither-cpu-8bit.c \
                $(srcdir)/dither-policy-x-dither-cpu-float32.c \
                $(srcdir)/dither-policy-bluenoise-cpu-8bit.c \
                $(srcdir)/dither-policy-bluenoise-cpu-float32.c \
                $(srcdir)/dither-policy-lso2-webgpu-8bit.c \
                $(srcdir)/dither-policy-fs-metal-8bit-preparer.c \
                $(srcdir)/dither-policy-atkinson-metal-8bit-preparer.c \
                $(srcdir)/dither-policy-jajuni-metal-8bit-preparer.c \
                $(srcdir)/dither-policy-stucki-metal-8bit-preparer.c \
                $(srcdir)/dither-policy-burkes-metal-8bit-preparer.c \
                $(srcdir)/dither-policy-sierra1-metal-8bit-preparer.c \
                $(srcdir)/dither-policy-sierra2-metal-8bit-preparer.c \
                $(srcdir)/dither-policy-sierra3-metal-8bit-preparer.c \
                $(srcdir)/dither-policy-lso2-metal-8bit-preparer.c \
                $(srcdir)/dither-policy-fs-webgpu-8bit.c \
                $(srcdir)/dither-policy-atkinson-webgpu-8bit.c \
                $(srcdir)/dither-policy-jajuni-webgpu-8bit.c \
                $(srcdir)/dither-policy-stucki-webgpu-8bit.c \
                $(srcdir)/dither-policy-burkes-webgpu-8bit.c \
                $(srcdir)/dither-policy-sierra1-webgpu-8bit.c \
                $(srcdir)/dither-policy-sierra2-webgpu-8bit.c \
                $(srcdir)/dither-policy-sierra3-webgpu-8bit.c \
                $(srcdir)/lso2-device-coefficients.h \
                $(srcdir)/dither-policy-lso2-cpu-8bit.c \
                $(srcdir)/dither-policy-lso2-cpu-float32.c \
                $(srcdir)/dither-policy-none-cpu-8bit.h \
                $(srcdir)/dither-policy-none-cpu-float32.h \
                $(srcdir)/dither-policy-fs-cpu-8bit.h \
                $(srcdir)/dither-policy-fs-cpu-float32.h \
                $(srcdir)/dither-policy-atkinson-cpu-8bit.h \
                $(srcdir)/dither-policy-atkinson-cpu-float32.h \
                $(srcdir)/dither-policy-jajuni-cpu-8bit.h \
                $(srcdir)/dither-policy-jajuni-cpu-float32.h \
                $(srcdir)/dither-policy-stucki-cpu-8bit.h \
                $(srcdir)/dither-policy-stucki-cpu-float32.h \
                $(srcdir)/dither-policy-burkes-cpu-8bit.h \
                $(srcdir)/dither-policy-burkes-cpu-float32.h \
                $(srcdir)/dither-policy-sierra1-cpu-8bit.h \
                $(srcdir)/dither-policy-sierra1-cpu-float32.h \
                $(srcdir)/dither-policy-sierra2-cpu-8bit.h \
                $(srcdir)/dither-policy-sierra2-cpu-float32.h \
                $(srcdir)/dither-policy-sierra3-cpu-8bit.h \
                $(srcdir)/dither-policy-sierra3-cpu-float32.h \
                $(srcdir)/dither-policy-lso2-metal-8bit.h \
                $(srcdir)/dither-policy-lso2-vulkan-8bit.h \
                $(srcdir)/dither-policy-lso2-webgpu-8bit.h \
                $(srcdir)/dither-policy-fs-metal-8bit.h \
                $(srcdir)/dither-policy-fs-vulkan-8bit.h \
                $(srcdir)/dither-policy-fs-webgpu-8bit.h \
                $(srcdir)/dither-policy-atkinson-metal-8bit.h \
                $(srcdir)/dither-policy-atkinson-vulkan-8bit.h \
                $(srcdir)/dither-policy-atkinson-webgpu-8bit.h \
                $(srcdir)/dither-policy-jajuni-metal-8bit.h \
                $(srcdir)/dither-policy-jajuni-vulkan-8bit.h \
                $(srcdir)/dither-policy-jajuni-webgpu-8bit.h \
                $(srcdir)/dither-policy-stucki-metal-8bit.h \
                $(srcdir)/dither-policy-stucki-vulkan-8bit.h \
                $(srcdir)/dither-policy-stucki-webgpu-8bit.h \
                $(srcdir)/dither-policy-burkes-metal-8bit.h \
                $(srcdir)/dither-policy-burkes-vulkan-8bit.h \
                $(srcdir)/dither-policy-burkes-webgpu-8bit.h \
                $(srcdir)/dither-policy-sierra1-metal-8bit.h \
                $(srcdir)/dither-policy-sierra1-vulkan-8bit.h \
                $(srcdir)/dither-policy-sierra1-webgpu-8bit.h \
                $(srcdir)/dither-policy-sierra2-metal-8bit.h \
                $(srcdir)/dither-policy-sierra2-vulkan-8bit.h \
                $(srcdir)/dither-policy-sierra2-webgpu-8bit.h \
                $(srcdir)/dither-policy-sierra3-metal-8bit.h \
                $(srcdir)/dither-policy-sierra3-vulkan-8bit.h \
                $(srcdir)/dither-policy-sierra3-webgpu-8bit.h \
                $(srcdir)/dither-policy-lso2-cpu-8bit.h \
                $(srcdir)/dither-policy-lso2-cpu-float32.h \
                $(srcdir)/dither-policy-a-dither-cpu-8bit.h \
                $(srcdir)/dither-policy-a-dither-cpu-float32.h \
                $(srcdir)/dither-policy-x-dither-cpu-8bit.h \
                $(srcdir)/dither-policy-x-dither-cpu-float32.h \
                $(srcdir)/dither-policy-bluenoise-cpu-8bit.h \
                $(srcdir)/dither-policy-bluenoise-cpu-float32.h \
                $(srcdir)/dither-clamp.c \
                $(srcdir)/dither-carry.c \
                $(srcdir)/dither-cost.c \
                $(srcdir)/dither-cost-float32.c \
                $(srcdir)/dither-clamp.h \
                $(srcdir)/dither-carry.h \
                $(srcdir)/dither-cost.h \
                $(srcdir)/dither-common-pipeline.c \
                $(srcdir)/dither-common-pipeline.h \
                $(srcdir)/gpu-dequant.c \
                $(srcdir)/gpu-dequant.h \
                $(srcdir)/delta-residual.c \
                $(srcdir)/delta-residual.h \
                $(srcdir)/refresh-horizontal8.h \
                $(srcdir)/refresh-spatial.c \
                $(srcdir)/refresh-spatial.h \
                $(srcdir)/dither-policy-device.c \
                $(srcdir)/dither-policy-device.h \
                $(srcdir)/dither-policy-none-metal-8bit.c \
                $(srcdir)/dither-policy-none-vulkan-8bit.c \
                $(srcdir)/dither-policy-none-webgpu-8bit.c \
                $(srcdir)/dither-policy-none-metal-8bit.h \
                $(srcdir)/dither-policy-none-vulkan-8bit.h \
                $(srcdir)/filter-colors-vulkan-float32.h \
                $(srcdir)/palette-kmeans-vulkan-float32-staged.h \
                $(srcdir)/dither-point-vulkan-float32.h \
                $(srcdir)/dither-policy-none-webgpu-8bit.h \
                $(srcdir)/dither-policy-none-metal-float32.h \
                $(srcdir)/gpu-retained-metal-float32.h \
                $(srcdir)/lookup-policy-5bit-metal-float32.h \
                $(srcdir)/lookup-policy-6bit-metal-float32.h \
                $(srcdir)/lookup-policy-certlut-metal-float32.h \
                $(srcdir)/lookup-policy-eytzinger-metal-float32.h \
                $(srcdir)/lookup-policy-vptree-metal-float32.h \
                $(srcdir)/lookup-policy-rbc-metal-float32.h \
                $(srcdir)/lookup-policy-mahalanobis-metal-float32.h \
                $(srcdir)/lookup-policy-delaunay-metal-float32.h \
                $(srcdir)/lookup-policy-fhedt-metal-float32.h \
                $(srcdir)/lookup-policy-fhedt-metal-float32-record.h \
                $(srcdir)/lookup-policy-gridlut-metal-float32.h \
                $(srcdir)/lookup-policy-ordered-metal-float32.h \
                $(srcdir)/lookup-policy-blockcull-metal-float32.h \
                $(srcdir)/dither-policy-a-dither-metal-float32.h \
                $(srcdir)/dither-policy-x-dither-metal-float32.h \
                $(srcdir)/dither-policy-bluenoise-metal-float32.h \
                $(srcdir)/dither-policy-fs-metal-float32.h \
                $(srcdir)/dither-policy-atkinson-metal-float32.h \
                $(srcdir)/dither-policy-jajuni-metal-float32.h \
                $(srcdir)/dither-policy-stucki-metal-float32.h \
                $(srcdir)/dither-policy-burkes-metal-float32.h \
                $(srcdir)/dither-policy-sierra1-metal-float32.h \
                $(srcdir)/dither-policy-sierra2-metal-float32.h \
                $(srcdir)/dither-policy-sierra3-metal-float32.h \
                $(srcdir)/dither-policy-lso2-metal-float32.h \
                $(srcdir)/dither-cost-metal-float32.h \
                $(srcdir)/dither-policy-a-dither-metal-8bit.c \
                $(srcdir)/dither-policy-a-dither-vulkan-8bit.c \
                $(srcdir)/dither-policy-a-dither-webgpu-8bit.c \
                $(srcdir)/dither-policy-a-dither-metal-8bit.h \
                $(srcdir)/dither-policy-a-dither-vulkan-8bit.h \
                $(srcdir)/dither-policy-a-dither-webgpu-8bit.h \
                $(srcdir)/dither-policy-x-dither-metal-8bit.c \
                $(srcdir)/dither-policy-x-dither-vulkan-8bit.c \
                $(srcdir)/dither-policy-x-dither-webgpu-8bit.c \
                $(srcdir)/dither-policy-x-dither-metal-8bit.h \
                $(srcdir)/dither-policy-x-dither-vulkan-8bit.h \
                $(srcdir)/dither-policy-x-dither-webgpu-8bit.h \
                $(srcdir)/dither-policy-bluenoise-metal-8bit.c \
                $(srcdir)/dither-policy-bluenoise-vulkan-8bit.c \
                $(srcdir)/dither-policy-bluenoise-webgpu-8bit.c \
                $(srcdir)/dither-policy-bluenoise-metal-8bit.h \
                $(srcdir)/dither-policy-bluenoise-vulkan-8bit.h \
                $(srcdir)/dither-policy-bluenoise-webgpu-8bit.h \
                $(srcdir)/gpu-palette.c \
                $(srcdir)/gpu-statistics.c \
                $(srcdir)/lookup-policy-ordered-metal-8bit.c \
                $(srcdir)/lookup-policy-ordered-vulkan-8bit.c \
                $(srcdir)/lookup-policy-ordered-webgpu-8bit.c \
                $(srcdir)/lookup-policy-none-metal-8bit.c \
                $(srcdir)/lookup-policy-none-vulkan-8bit.c \
                $(srcdir)/lookup-policy-none-webgpu-8bit.c \
                $(srcdir)/lookup-policy-eytzinger-metal-8bit.c \
                $(srcdir)/lookup-policy-eytzinger-vulkan-8bit.c \
                $(srcdir)/lookup-policy-eytzinger-webgpu-8bit.c \
                $(srcdir)/lookup-policy-gridlut-metal-8bit.c \
                $(srcdir)/lookup-policy-gridlut-vulkan-8bit.c \
                $(srcdir)/lookup-policy-gridlut-webgpu-8bit.c \
                $(srcdir)/lookup-policy-blockcull-metal-8bit.c \
                $(srcdir)/lookup-policy-blockcull-vulkan-8bit.c \
                $(srcdir)/lookup-policy-blockcull-webgpu-8bit.c \
                $(srcdir)/lookup-policy-5bit-metal-8bit.c \
                $(srcdir)/lookup-policy-5bit-vulkan-8bit.c \
                $(srcdir)/lookup-policy-5bit-webgpu-8bit.c \
                $(srcdir)/lookup-policy-6bit-metal-8bit.c \
                $(srcdir)/lookup-policy-6bit-vulkan-8bit.c \
                $(srcdir)/lookup-policy-6bit-webgpu-8bit.c \
                $(srcdir)/lookup-policy-fhedt-metal-8bit.c \
                $(srcdir)/lookup-policy-fhedt-vulkan-8bit.c \
                $(srcdir)/lookup-policy-fhedt-webgpu-8bit.c \
                $(srcdir)/lookup-policy-delaunay-metal-8bit.c \
                $(srcdir)/lookup-policy-delaunay-vulkan-8bit.c \
                $(srcdir)/lookup-policy-delaunay-webgpu-8bit.c \
                $(srcdir)/lookup-policy-vptree-metal-8bit.c \
                $(srcdir)/lookup-policy-vptree-vulkan-8bit.c \
                $(srcdir)/lookup-policy-vptree-webgpu-8bit.c \
                $(srcdir)/lookup-policy-rbc-metal-8bit.c \
                $(srcdir)/lookup-policy-rbc-vulkan-8bit.c \
                $(srcdir)/lookup-policy-rbc-webgpu-8bit.c \
                $(srcdir)/lookup-policy-mahalanobis-metal-8bit.c \
                $(srcdir)/lookup-policy-mahalanobis-vulkan-8bit.c \
                $(srcdir)/lookup-policy-mahalanobis-webgpu-8bit.c \
                $(srcdir)/lookup-policy-certlut-metal-8bit.c \
                $(srcdir)/lookup-policy-certlut-vulkan-8bit.c \
                $(srcdir)/lookup-policy-certlut-webgpu-8bit.c \
                $(srcdir)/lookup-policy-device-select.c \
                $(srcdir)/lookup-policy-device-compat.c \
                $(srcdir)/lookup-policy-device.h \
                $(srcdir)/lookup-policy-ordered-metal-8bit.h \
                $(srcdir)/lookup-policy-ordered-vulkan-8bit.h \
                $(srcdir)/lookup-policy-ordered-webgpu-8bit.h \
                $(srcdir)/lookup-policy-none-metal-8bit.h \
                $(srcdir)/lookup-policy-none-vulkan-8bit.h \
                $(srcdir)/lookup-policy-none-webgpu-8bit.h \
                $(srcdir)/lookup-policy-eytzinger-metal-8bit.h \
                $(srcdir)/lookup-policy-eytzinger-vulkan-8bit.h \
                $(srcdir)/lookup-policy-eytzinger-webgpu-8bit.h \
                $(srcdir)/lookup-policy-gridlut-metal-8bit.h \
                $(srcdir)/lookup-policy-gridlut-vulkan-8bit.h \
                $(srcdir)/lookup-policy-gridlut-webgpu-8bit.h \
                $(srcdir)/lookup-policy-blockcull-metal-8bit.h \
                $(srcdir)/lookup-policy-blockcull-vulkan-8bit.h \
                $(srcdir)/lookup-policy-blockcull-webgpu-8bit.h \
                $(srcdir)/lookup-policy-5bit-metal-8bit.h \
                $(srcdir)/lookup-policy-5bit-vulkan-8bit.h \
                $(srcdir)/lookup-policy-5bit-webgpu-8bit.h \
                $(srcdir)/lookup-policy-6bit-metal-8bit.h \
                $(srcdir)/lookup-policy-6bit-vulkan-8bit.h \
                $(srcdir)/lookup-policy-6bit-webgpu-8bit.h \
                $(srcdir)/lookup-policy-fhedt-metal-8bit.h \
                $(srcdir)/lookup-policy-fhedt-vulkan-8bit.h \
                $(srcdir)/lookup-policy-fhedt-webgpu-8bit.h \
                $(srcdir)/lookup-policy-delaunay-metal-8bit.h \
                $(srcdir)/lookup-policy-delaunay-vulkan-8bit.h \
                $(srcdir)/lookup-policy-delaunay-webgpu-8bit.h \
                $(srcdir)/lookup-policy-vptree-metal-8bit.h \
                $(srcdir)/lookup-policy-vptree-vulkan-8bit.h \
                $(srcdir)/lookup-policy-vptree-webgpu-8bit.h \
                $(srcdir)/lookup-policy-rbc-metal-8bit.h \
                $(srcdir)/lookup-policy-rbc-vulkan-8bit.h \
                $(srcdir)/lookup-policy-rbc-webgpu-8bit.h \
                $(srcdir)/lookup-policy-mahalanobis-metal-8bit.h \
                $(srcdir)/lookup-policy-mahalanobis-vulkan-8bit.h \
                $(srcdir)/lookup-policy-mahalanobis-webgpu-8bit.h \
                $(srcdir)/lookup-policy-certlut-metal-8bit.h \
                $(srcdir)/lookup-policy-certlut-vulkan-8bit.h \
                $(srcdir)/lookup-policy-certlut-webgpu-8bit.h \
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
                $(srcdir)/progressive-repair.c \
                $(srcdir)/progressive-repair.h \
                $(srcdir)/progressive-repair-metal-float32.h \
                $(srcdir)/progressive-repair-vulkan-float32.h \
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
                $(srcdir)/scale-ycbcr-8bit-fixed.c \
                $(srcdir)/scale-ycbcr-8bit-fixed.h \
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
                $(srcdir)/filter-sample-cpu-float32.c \
                $(srcdir)/filter-sample-cpu-float32.h \
                $(srcdir)/filter-sample-metal-float32.h \
                $(srcdir)/palette-heckbert-metal-float32.h \
                $(srcdir)/palette-kmeans-metal-float32.h \
                $(srcdir)/palette-apply-metal-float32.h \
                $(srcdir)/palette-cover-metal-float32.h \
                $(srcdir)/palette-snap-metal-float32.h \
                $(srcdir)/lookup-policy-6bit-metal-8bit-resident.h \
                $(srcdir)/filter-colors-metal-float32.h \
                $(srcdir)/refresh-spatial-metal-float32.h \
                $(srcdir)/filter.c \
                $(srcdir)/filter.h \
                $(srcdir)/scale.c \
                $(srcdir)/scale.h \
                $(srcdir)/gpu-ycbcr.h \
                $(srcdir)/scale-ycbcr-metal-float32.h \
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
                $(srcdir)/decoder-chunks.inc.h \
                $(srcdir)/decoder-device.h \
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
$(srcdir)/decoder-vulkan-8bit.c \
$(srcdir)/gpu-dequant-vulkan.c \
$(srcdir)/scale-ycbcr-vulkan-8bit-fixed.c \
$(srcdir)/scale-ycbcr-vulkan-8bit.c \
$(srcdir)/palette-kmeans-vulkan-float32-refine.c \
$(srcdir)/palette-ward-vulkan-float32.c \
$(srcdir)/lookup-vulkan-float32.c \
$(srcdir)/filter-colors-vulkan-float32.c \
$(srcdir)/palette-kmeans-vulkan-float32-staged.c \
$(srcdir)/palette-resident-vulkan-float32.c \
$(srcdir)/dither-point-vulkan-float32.c \
$(srcdir)/palette-resident-vulkan-8bit.c \
$(srcdir)/palette-resident-vulkan-8bit.h \
$(srcdir)/palette-heckbert-vulkan-8bit.c \
$(srcdir)/filter-sample-vulkan-8bit.c \
$(srcdir)/retained-plane-vulkan-8bit.c \
$(srcdir)/encoder-body-vulkan-8bit.c \
$(srcdir)/progressive-repair-vulkan-float32.c \
$(srcdir)/gpu-palette-vulkan.c \
$(srcdir)/dither-policy-lso2-vulkan-8bit.c \
$(srcdir)/dither-policy-fs-vulkan-8bit.c \
$(srcdir)/dither-policy-atkinson-vulkan-8bit.c \
$(srcdir)/dither-policy-jajuni-vulkan-8bit.c \
$(srcdir)/dither-policy-stucki-vulkan-8bit.c \
$(srcdir)/dither-policy-burkes-vulkan-8bit.c \
$(srcdir)/dither-policy-sierra1-vulkan-8bit.c \
$(srcdir)/dither-policy-sierra2-vulkan-8bit.c \
$(srcdir)/dither-policy-sierra3-vulkan-8bit.c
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
$(srcdir)/gpu-retained-metal-float32.m \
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
$(srcdir)/dither-cost-metal-float32.m \
$(srcdir)/encoder-body-metal-8bit.m \
$(srcdir)/retained-plane-metal-8bit.m \
$(srcdir)/filter-sample-metal-8bit.m \
$(srcdir)/filter-sample-metal-float32.m \
$(srcdir)/palette-heckbert-metal-float32.m \
$(srcdir)/palette-kmeans-metal-float32.m \
$(srcdir)/palette-apply-metal-float32.m \
$(srcdir)/palette-cover-metal-float32.m \
$(srcdir)/palette-snap-metal-float32.m \
$(srcdir)/lookup-policy-6bit-metal-8bit-resident.m \
$(srcdir)/filter-colors-metal-float32.m \
$(srcdir)/refresh-spatial-metal-float32.m \
$(srcdir)/scale-ycbcr-metal-8bit-fixed.m \
$(srcdir)/scale-ycbcr-metal-8bit.m \
$(srcdir)/scale-ycbcr-metal-float32.m \
$(srcdir)/decoder-metal-8bit.m \
$(srcdir)/palette-resident-metal-8bit.m \
$(srcdir)/palette-kmeans-metal-float32-refine.m \
$(srcdir)/palette-heckbert-metal-8bit.m \
$(srcdir)/palette-ward-metal-float32.m \
$(srcdir)/progressive-repair-metal-float32.m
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
    $(srcdir)/lookup-policy-5bit-cpu-8bit.h \
    $(srcdir)/lookup-policy-5bit-cpu-float32.h \
    $(srcdir)/lookup-policy-5bit-metal-8bit.h \
    $(srcdir)/lookup-policy-5bit-vulkan-8bit.h \
    $(srcdir)/lookup-policy-5bit-webgpu-8bit.h \
    $(srcdir)/lookup-policy-6bit-cpu-8bit.h \
    $(srcdir)/lookup-policy-6bit-cpu-float32.h \
    $(srcdir)/lookup-policy-6bit-metal-8bit.h \
    $(srcdir)/lookup-policy-6bit-vulkan-8bit.h \
    $(srcdir)/lookup-policy-6bit-webgpu-8bit.h \
    $(srcdir)/lookup-policy-certlut-cpu-8bit.h \
    $(srcdir)/lookup-policy-certlut-cpu-float32.h \
    $(srcdir)/lookup-policy-certlut-metal-8bit.h \
    $(srcdir)/lookup-policy-certlut-vulkan-8bit.h \
    $(srcdir)/lookup-policy-certlut-webgpu-8bit.h \
    $(srcdir)/lookup-policy-eytzinger-cpu-8bit.h \
    $(srcdir)/lookup-policy-eytzinger-cpu-float32.h \
    $(srcdir)/lookup-policy-eytzinger-metal-8bit.h \
    $(srcdir)/lookup-policy-eytzinger-vulkan-8bit.h \
    $(srcdir)/lookup-policy-eytzinger-webgpu-8bit.h \
    $(srcdir)/lookup-policy-fhedt-cpu-8bit.h \
    $(srcdir)/lookup-policy-fhedt-cpu-float32.h \
    $(srcdir)/lookup-policy-fhedt-metal-8bit.h \
    $(srcdir)/lookup-policy-fhedt-vulkan-8bit.h \
    $(srcdir)/lookup-policy-fhedt-webgpu-8bit.h \
    $(srcdir)/lookup-policy-mahalanobis-cpu-8bit.h \
    $(srcdir)/lookup-policy-mahalanobis-cpu-float32.h \
    $(srcdir)/lookup-policy-mahalanobis-metal-8bit.h \
    $(srcdir)/lookup-policy-mahalanobis-vulkan-8bit.h \
    $(srcdir)/lookup-policy-mahalanobis-webgpu-8bit.h \
    $(srcdir)/lookup-policy-mono-darkbg-cpu-8bit.h \
    $(srcdir)/lookup-policy-mono-darkbg-cpu-float32.h \
    $(srcdir)/lookup-policy-mono-lightbg-cpu-8bit.h \
    $(srcdir)/lookup-policy-mono-lightbg-cpu-float32.h \
    $(srcdir)/lookup-policy-none-cpu-8bit.h \
    $(srcdir)/lookup-policy-none-cpu-float32.h \
    $(srcdir)/lookup-policy-rbc-cpu-8bit.h \
    $(srcdir)/lookup-policy-rbc-cpu-float32.h \
    $(srcdir)/lookup-policy-rbc-metal-8bit.h \
    $(srcdir)/lookup-policy-rbc-vulkan-8bit.h \
    $(srcdir)/lookup-policy-rbc-webgpu-8bit.h \
    $(srcdir)/lookup-policy-vptree-cpu-8bit.h \
    $(srcdir)/lookup-policy-vptree-cpu-float32.h \
    $(srcdir)/lookup-policy-vptree-metal-8bit.h \
    $(srcdir)/lookup-policy-vptree-vulkan-8bit.h \
    $(srcdir)/lookup-policy-vptree-webgpu-8bit.h \
    $(srcdir)/lookup-policy-delaunay-cpu-8bit.h \
    $(srcdir)/lookup-policy-delaunay-cpu-float32.h \
    $(srcdir)/lookup-policy-delaunay-metal-8bit.h \
    $(srcdir)/lookup-policy-delaunay-vulkan-8bit.h \
    $(srcdir)/lookup-policy-delaunay-webgpu-8bit.h \
    $(srcdir)/lookup-policy-gridlut-cpu-8bit.h \
    $(srcdir)/lookup-policy-gridlut-cpu-float32.h \
    $(srcdir)/lookup-policy-gridlut-metal-8bit.h \
    $(srcdir)/lookup-policy-gridlut-vulkan-8bit.h \
    $(srcdir)/lookup-policy-gridlut-webgpu-8bit.h \
    $(srcdir)/lookup-policy-ordered-cpu-8bit.h \
    $(srcdir)/lookup-policy-ordered-cpu-float32.h \
    $(srcdir)/lookup-policy-ordered-metal-8bit.h \
    $(srcdir)/lookup-policy-ordered-vulkan-8bit.h \
    $(srcdir)/lookup-policy-ordered-webgpu-8bit.h \
    $(srcdir)/lookup-policy-blockcull-cpu-8bit.h \
    $(srcdir)/lookup-policy-blockcull-cpu-float32.h \
    $(srcdir)/lookup-policy-blockcull-metal-8bit.h \
    $(srcdir)/lookup-policy-blockcull-vulkan-8bit.h \
    $(srcdir)/lookup-policy-blockcull-webgpu-8bit.h \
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
    $(srcdir)/dither-policy-atkinson-metal-float32.h \
    $(srcdir)/dither-policy-jajuni-metal-float32.h \
    $(srcdir)/dither-policy-stucki-metal-float32.h \
    $(srcdir)/dither-policy-burkes-metal-float32.h \
    $(srcdir)/dither-policy-sierra1-metal-float32.h \
    $(srcdir)/dither-policy-sierra2-metal-float32.h \
    $(srcdir)/dither-policy-sierra3-metal-float32.h \
    $(srcdir)/dither-policy-lso2-metal-float32.h \
    $(srcdir)/dither-policy-a-dither-metal-8bit.h \
    $(srcdir)/dither-policy-a-dither-vulkan-8bit.h \
    $(srcdir)/dither-policy-a-dither-webgpu-8bit.h \
    $(srcdir)/dither-policy-x-dither-metal-8bit.h \
    $(srcdir)/dither-policy-x-dither-vulkan-8bit.h \
    $(srcdir)/dither-policy-x-dither-webgpu-8bit.h \
    $(srcdir)/dither-policy-bluenoise-metal-8bit.h \
    $(srcdir)/dither-policy-bluenoise-vulkan-8bit.h \
    $(srcdir)/dither-policy-bluenoise-webgpu-8bit.h \
    $(srcdir)/dither-policy-none-cpu-8bit.h \
    $(srcdir)/dither-policy-none-cpu-float32.h \
    $(srcdir)/dither-policy-fs-cpu-8bit.h \
    $(srcdir)/dither-policy-fs-cpu-float32.h \
    $(srcdir)/dither-policy-atkinson-cpu-8bit.h \
    $(srcdir)/dither-policy-atkinson-cpu-float32.h \
    $(srcdir)/dither-policy-jajuni-cpu-8bit.h \
    $(srcdir)/dither-policy-jajuni-cpu-float32.h \
    $(srcdir)/dither-policy-stucki-cpu-8bit.h \
    $(srcdir)/dither-policy-stucki-cpu-float32.h \
    $(srcdir)/dither-policy-burkes-cpu-8bit.h \
    $(srcdir)/dither-policy-burkes-cpu-float32.h \
    $(srcdir)/dither-policy-sierra1-cpu-8bit.h \
    $(srcdir)/dither-policy-sierra1-cpu-float32.h \
    $(srcdir)/dither-policy-sierra2-cpu-8bit.h \
    $(srcdir)/dither-policy-sierra2-cpu-float32.h \
    $(srcdir)/dither-policy-sierra3-cpu-8bit.h \
    $(srcdir)/dither-policy-sierra3-cpu-float32.h \
    $(srcdir)/dither-policy-lso2-metal-8bit.h \
    $(srcdir)/dither-policy-lso2-vulkan-8bit.h \
    $(srcdir)/dither-policy-lso2-webgpu-8bit.h \
    $(srcdir)/dither-policy-fs-metal-8bit.h \
    $(srcdir)/dither-policy-fs-vulkan-8bit.h \
    $(srcdir)/dither-policy-fs-webgpu-8bit.h \
    $(srcdir)/dither-policy-atkinson-metal-8bit.h \
    $(srcdir)/dither-policy-atkinson-vulkan-8bit.h \
    $(srcdir)/dither-policy-atkinson-webgpu-8bit.h \
    $(srcdir)/dither-policy-jajuni-metal-8bit.h \
    $(srcdir)/dither-policy-jajuni-vulkan-8bit.h \
    $(srcdir)/dither-policy-jajuni-webgpu-8bit.h \
    $(srcdir)/dither-policy-stucki-metal-8bit.h \
    $(srcdir)/dither-policy-stucki-vulkan-8bit.h \
    $(srcdir)/dither-policy-stucki-webgpu-8bit.h \
    $(srcdir)/dither-policy-burkes-metal-8bit.h \
    $(srcdir)/dither-policy-burkes-vulkan-8bit.h \
    $(srcdir)/dither-policy-burkes-webgpu-8bit.h \
    $(srcdir)/dither-policy-sierra1-metal-8bit.h \
    $(srcdir)/dither-policy-sierra1-vulkan-8bit.h \
    $(srcdir)/dither-policy-sierra1-webgpu-8bit.h \
    $(srcdir)/dither-policy-sierra2-metal-8bit.h \
    $(srcdir)/dither-policy-sierra2-vulkan-8bit.h \
    $(srcdir)/dither-policy-sierra2-webgpu-8bit.h \
    $(srcdir)/dither-policy-sierra3-metal-8bit.h \
    $(srcdir)/dither-policy-sierra3-vulkan-8bit.h \
    $(srcdir)/dither-policy-sierra3-webgpu-8bit.h \
    $(srcdir)/dither-policy-lso2-cpu-8bit.h \
    $(srcdir)/dither-policy-lso2-cpu-float32.h \
    $(srcdir)/dither-policy-a-dither-cpu-8bit.h \
    $(srcdir)/dither-policy-a-dither-cpu-float32.h \
    $(srcdir)/dither-policy-x-dither-cpu-8bit.h \
    $(srcdir)/dither-policy-x-dither-cpu-float32.h \
    $(srcdir)/dither-policy-bluenoise-cpu-8bit.h \
    $(srcdir)/dither-policy-bluenoise-cpu-float32.h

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
    $(srcdir)/palette-heckbert-metal-8bit.h \
    $(srcdir)/palette-heckbert-vulkan-8bit.h \
    $(srcdir)/palette-kmeans-metal-float32-refine.h \
    $(srcdir)/palette-kmeans-vulkan-float32-refine.h \
    $(srcdir)/progressive-repair-metal-float32.h \
    $(srcdir)/progressive-repair-vulkan-float32.h \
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
    $(srcdir)/lookup-policy-fhedt-metal-float32.h \
    $(srcdir)/dither-point-vulkan-float32.h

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
    dither-policy-fs-webgpu-8bit-body.wgsl \
    dither-policy-atkinson-webgpu-8bit-body.wgsl \
    dither-policy-jajuni-webgpu-8bit-body.wgsl \
    dither-policy-stucki-webgpu-8bit-body.wgsl \
    dither-policy-burkes-webgpu-8bit-body.wgsl \
    dither-policy-sierra1-webgpu-8bit-body.wgsl \
    dither-policy-sierra2-webgpu-8bit-body.wgsl \
    dither-policy-sierra3-webgpu-8bit-body.wgsl \
    dither-policy-lso2-webgpu-8bit-body.wgsl \
    dither-diffusion-webgpu-8bit-batch.wgsl \
    dither-policy-fs-webgpu-8bit-fixed.wgsl \
    dither-policy-atkinson-webgpu-8bit-fixed.wgsl \
    dither-policy-jajuni-webgpu-8bit-fixed.wgsl \
    dither-policy-stucki-webgpu-8bit-fixed.wgsl \
    dither-policy-burkes-webgpu-8bit-fixed.wgsl \
    dither-policy-sierra1-webgpu-8bit-fixed.wgsl \
    dither-policy-sierra2-webgpu-8bit-fixed.wgsl \
    dither-policy-sierra3-webgpu-8bit-fixed.wgsl \
    dither-diffusion-webgpu-8bit-pack.wgsl \
    dither-diffusion-webgpu-8bit-point.wgsl \
    dither-policy-a-dither-webgpu-8bit.wgsl \
    dither-policy-atkinson-webgpu-8bit.wgsl \
    dither-policy-bluenoise-webgpu-8bit.wgsl \
    dither-policy-burkes-webgpu-8bit.wgsl \
    dither-policy-fs-webgpu-8bit.wgsl \
    dither-policy-jajuni-webgpu-8bit.wgsl \
    dither-policy-lso2-webgpu-8bit.wgsl \
    dither-policy-none-webgpu-8bit.wgsl \
    dither-policy-sierra1-webgpu-8bit.wgsl \
    dither-policy-sierra2-webgpu-8bit.wgsl \
    dither-policy-sierra3-webgpu-8bit.wgsl \
    dither-policy-stucki-webgpu-8bit.wgsl \
    dither-policy-x-dither-webgpu-8bit.wgsl \
    encoder-body-webgpu-8bit.wgsl \
    filter-sample-webgpu-8bit.wgsl \
    gpu-palette-webgpu-8bit-prefix.wgsl \
    gpu-palette-webgpu-8bit-batch.wgsl \
    gpu-palette-webgpu-8bit-point.wgsl \
    lookup-policy-5bit-webgpu-8bit.wgsl \
    lookup-policy-6bit-webgpu-8bit.wgsl \
    lookup-policy-blockcull-webgpu-8bit.wgsl \
    lookup-policy-5bit-webgpu-8bit-cell.wgsl \
    lookup-policy-6bit-webgpu-8bit-cell.wgsl \
    lookup-policy-certlut-webgpu-8bit.wgsl \
    lookup-policy-delaunay-webgpu-8bit.wgsl \
    lookup-policy-eytzinger-webgpu-8bit.wgsl \
    lookup-policy-fhedt-webgpu-8bit.wgsl \
    lookup-policy-gridlut-webgpu-8bit.wgsl \
    lookup-policy-mahalanobis-webgpu-8bit.wgsl \
    lookup-policy-none-webgpu-8bit.wgsl \
    lookup-policy-ordered-webgpu-8bit.wgsl \
    lookup-policy-rbc-webgpu-8bit.wgsl \
    lookup-policy-5bit-webgpu-8bit-table.wgsl \
    lookup-policy-6bit-webgpu-8bit-table.wgsl \
    lookup-policy-fhedt-webgpu-8bit-table.wgsl \
    lookup-policy-vptree-webgpu-8bit.wgsl

# The amalgamation generator emits WGSL headers even without WebGPU support.
webgpu_headers = $(webgpu_shaders:.wgsl=-wgsl.inc.h)
CLEANFILES += $(webgpu_headers)

if HAVE_WEBGPU
if !WANT_AMALGAMATED_LIB
libsixel_la_SOURCES += $(srcdir)/dither-diffusion-webgpu-8bit.c \
    $(srcdir)/encoder-body-webgpu-8bit.c \
    $(srcdir)/filter-sample-webgpu-8bit.c \
    $(srcdir)/gpu-palette-webgpu.c
endif
BUILT_SOURCES += $(webgpu_headers)
# Depend on generated headers without overriding Automake's compile recipes
# for individual objects. This also supports direct parallel library builds.
webgpu_consumers = \
    libsixel_la-dither-diffusion-webgpu-8bit.lo \
    libsixel_la-dither-policy-a-dither-webgpu-8bit.lo \
    libsixel_la-dither-policy-atkinson-webgpu-8bit.lo \
    libsixel_la-dither-policy-bluenoise-webgpu-8bit.lo \
    libsixel_la-dither-policy-burkes-webgpu-8bit.lo \
    libsixel_la-dither-policy-fs-webgpu-8bit.lo \
    libsixel_la-dither-policy-jajuni-webgpu-8bit.lo \
    libsixel_la-dither-policy-lso2-webgpu-8bit.lo \
    libsixel_la-dither-policy-none-webgpu-8bit.lo \
    libsixel_la-dither-policy-sierra1-webgpu-8bit.lo \
    libsixel_la-dither-policy-sierra2-webgpu-8bit.lo \
    libsixel_la-dither-policy-sierra3-webgpu-8bit.lo \
    libsixel_la-dither-policy-stucki-webgpu-8bit.lo \
    libsixel_la-dither-policy-x-dither-webgpu-8bit.lo \
    libsixel_la-encoder-body-webgpu-8bit.lo \
    libsixel_la-filter-sample-webgpu-8bit.lo \
    libsixel_la-gpu-palette-webgpu.lo \
    libsixel_la-lookup-policy-5bit-webgpu-8bit.lo \
    libsixel_la-lookup-policy-6bit-webgpu-8bit.lo \
    libsixel_la-lookup-policy-blockcull-webgpu-8bit.lo \
    libsixel_la-lookup-policy-certlut-webgpu-8bit.lo \
    libsixel_la-lookup-policy-delaunay-webgpu-8bit.lo \
    libsixel_la-lookup-policy-eytzinger-webgpu-8bit.lo \
    libsixel_la-lookup-policy-fhedt-webgpu-8bit.lo \
    libsixel_la-lookup-policy-gridlut-webgpu-8bit.lo \
    libsixel_la-lookup-policy-mahalanobis-webgpu-8bit.lo \
    libsixel_la-lookup-policy-none-webgpu-8bit.lo \
    libsixel_la-lookup-policy-ordered-webgpu-8bit.lo \
    libsixel_la-lookup-policy-rbc-webgpu-8bit.lo \
    libsixel_la-lookup-policy-vptree-webgpu-8bit.lo
$(webgpu_consumers): $(webgpu_headers)
%-wgsl.inc.h: $(srcdir)/%.wgsl $(top_srcdir)/tools/embed-metal.sh $(top_srcdir)/tools/embed-metal.awk
	$(AM_V_GEN)AWK="$(AWK)" $(SHELL) $(top_srcdir)/tools/embed-metal.sh "$<" "$@"
endif

EXTRA_DIST += dither-diffusion-webgpu-8bit.h
EXTRA_DIST += $(webgpu_shaders) lso2.key lso2-gpu.key $(SIXEL_METAL_INPUTS) generated-metal/meson.build \
    $(SIXEL_VULKAN_INPUTS) generated-vulkan/meson.build
