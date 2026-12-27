# Embed the Vulkan programs of the "vulkan.lookup-rgb8.v1" ABI at build
# time; nothing is loaded from disk. Every GLSL chunk is embedded as text:
# the runtime composes consumer prefix, lookup policy and consumer body,
# and that exact text identifies the program. When glslc is available the
# whole (consumer x policy) matrix and every policy builder is compiled to
# SPIR-V here; libshaderc compiles any other composition at runtime.
vulkan_headers = []
vulkan_consumers = [
  ['../dither-policy-none-vulkan-8bit-prefix.glsl',
   '../dither-policy-none-vulkan-8bit-body.glsl'],
  ['../dither-policy-a-dither-vulkan-8bit-prefix.glsl',
   '../dither-policy-a-dither-vulkan-8bit.glsl'],
  ['../dither-policy-x-dither-vulkan-8bit-prefix.glsl',
   '../dither-policy-x-dither-vulkan-8bit.glsl'],
  ['../dither-policy-bluenoise-vulkan-8bit-prefix.glsl',
   '../dither-policy-bluenoise-vulkan-8bit.glsl'],
  ['../dither-policy-lso2-vulkan-8bit-prefix.glsl', '../dither-policy-lso2-vulkan-8bit.glsl'],
  ['../dither-policy-fs-vulkan-8bit-prefix.glsl', '../dither-policy-fs-vulkan-8bit.glsl'],
  ['../dither-policy-atkinson-vulkan-8bit-prefix.glsl',
   '../dither-policy-atkinson-vulkan-8bit.glsl'],
  ['../dither-policy-jajuni-vulkan-8bit-prefix.glsl',
   '../dither-policy-jajuni-vulkan-8bit.glsl'],
  ['../dither-policy-stucki-vulkan-8bit-prefix.glsl',
   '../dither-policy-stucki-vulkan-8bit.glsl'],
  ['../dither-policy-burkes-vulkan-8bit-prefix.glsl',
   '../dither-policy-burkes-vulkan-8bit.glsl'],
  ['../dither-policy-sierra1-vulkan-8bit-prefix.glsl',
   '../dither-policy-sierra1-vulkan-8bit.glsl'],
  ['../dither-policy-sierra2-vulkan-8bit-prefix.glsl',
   '../dither-policy-sierra2-vulkan-8bit.glsl'],
  ['../dither-policy-sierra3-vulkan-8bit-prefix.glsl',
   '../dither-policy-sierra3-vulkan-8bit.glsl'],
]
vulkan_builder_prefix = '../lookup-builder-vulkan-8bit-prefix.glsl'
vulkan_policies = [
  '../lookup-policy-none-vulkan-8bit.glsl',
  '../lookup-policy-fhedt-vulkan-8bit.glsl',
  '../lookup-policy-5bit-vulkan-8bit.glsl',
  '../lookup-policy-6bit-vulkan-8bit.glsl',
  '../lookup-policy-eytzinger-vulkan-8bit.glsl',
  '../lookup-policy-ordered-vulkan-8bit.glsl',
  '../lookup-policy-vptree-vulkan-8bit.glsl',
  '../lookup-policy-rbc-vulkan-8bit.glsl',
  '../lookup-policy-mahalanobis-vulkan-8bit.glsl',
  '../lookup-policy-certlut-vulkan-8bit.glsl',
  '../lookup-policy-gridlut-vulkan-8bit.glsl',
  '../lookup-policy-blockcull-vulkan-8bit.glsl',
  '../lookup-policy-delaunay-vulkan-8bit.glsl',
]
vulkan_stages = [
  '../filter-sample-vulkan-8bit.glsl',
  '../dequant-fast4-vulkan-8bit.glsl',
  '../scale-ycbcr-vulkan-8bit-fixed.glsl',
  '../scale-ycbcr-vulkan-8bit.glsl',
  '../decoder-vulkan-8bit.glsl',
  '../palette-kmeans-vulkan-float32.glsl',
  '../palette-ward-vulkan-float32.glsl',
  '../filter-colors-vulkan-float32.glsl',
  '../palette-kmeans-vulkan-float32-staged.glsl',
  '../palette-resident-vulkan-float32.glsl',
  '../dither-map-vulkan-float32.glsl',
  '../palette-resident-vulkan-8bit.glsl',
  '../palette-ward-vulkan-float32-resident.glsl',
  '../palette-heckbert-vulkan-8bit.glsl',
  '../retained-plane-vulkan-8bit.glsl',
  '../encoder-body-vulkan-8bit.glsl',
  '../encoder-body-vulkan-8bit-emit.glsl',
  '../encoder-body-vulkan-8bit-copy.glsl',
  '../progressive-repair-vulkan-float32-scan.glsl',
  '../progressive-repair-vulkan-float32-lookup.glsl',
]
if have_vulkan
  vulkan_chunks = [vulkan_builder_prefix] + vulkan_policies + vulkan_stages
  vulkan_chunks += ['../dither-point-vulkan-float32.glsl']
  foreach consumer : vulkan_consumers
    vulkan_chunks += consumer
  endforeach
  foreach input : vulkan_chunks
    name = fs.stem(input)
    vulkan_headers += custom_target(name + '-vulkan-shader',
      input: input,
      output: name + '-shader.inc.h',
      command: [python3, shader_embed, '@INPUT@', '@OUTPUT@'],
      build_by_default: true)
  endforeach
  if have_vulkan_prebuilt_spirv
    vulkan_matrix_args = []
    foreach consumer : vulkan_consumers
      vulkan_matrix_args += (meson.current_source_dir() / consumer[0] + ':'
        + meson.current_source_dir() / consumer[1])
    endforeach
    vulkan_headers += custom_target('lookup-programs-spirv',
      input: vulkan_chunks,
      output: 'lookup-programs-spirv.inc.h',
      command: [sh, files('../../tools/gen-vulkan-programs.sh'), glslc,
                '@OUTPUT@',
                meson.current_source_dir() / vulkan_builder_prefix]
               + vulkan_matrix_args + ['--']
               + files(vulkan_policies + vulkan_stages),
      build_by_default: true)
  endif
endif
