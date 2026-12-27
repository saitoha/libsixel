/* ANSI-C code produced by gperf version 3.0.3 */
/* Command-line: /Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/bin/gperf -C -N sixel_factory_classid_lookup --language=ANSI-C -m5 -t -H sixel_factory_classid_hash -W sixel_factory_classid_wordlist ../../../src/classid-factory.gperf  */
/* Computed positions: -k'1,8,11,14,20' */

#if !((' ' == 32) && ('!' == 33) && ('"' == 34) && ('#' == 35) \
      && ('%' == 37) && ('&' == 38) && ('\'' == 39) && ('(' == 40) \
      && (')' == 41) && ('*' == 42) && ('+' == 43) && (',' == 44) \
      && ('-' == 45) && ('.' == 46) && ('/' == 47) && ('0' == 48) \
      && ('1' == 49) && ('2' == 50) && ('3' == 51) && ('4' == 52) \
      && ('5' == 53) && ('6' == 54) && ('7' == 55) && ('8' == 56) \
      && ('9' == 57) && (':' == 58) && (';' == 59) && ('<' == 60) \
      && ('=' == 61) && ('>' == 62) && ('?' == 63) && ('A' == 65) \
      && ('B' == 66) && ('C' == 67) && ('D' == 68) && ('E' == 69) \
      && ('F' == 70) && ('G' == 71) && ('H' == 72) && ('I' == 73) \
      && ('J' == 74) && ('K' == 75) && ('L' == 76) && ('M' == 77) \
      && ('N' == 78) && ('O' == 79) && ('P' == 80) && ('Q' == 81) \
      && ('R' == 82) && ('S' == 83) && ('T' == 84) && ('U' == 85) \
      && ('V' == 86) && ('W' == 87) && ('X' == 88) && ('Y' == 89) \
      && ('Z' == 90) && ('[' == 91) && ('\\' == 92) && (']' == 93) \
      && ('^' == 94) && ('_' == 95) && ('a' == 97) && ('b' == 98) \
      && ('c' == 99) && ('d' == 100) && ('e' == 101) && ('f' == 102) \
      && ('g' == 103) && ('h' == 104) && ('i' == 105) && ('j' == 106) \
      && ('k' == 107) && ('l' == 108) && ('m' == 109) && ('n' == 110) \
      && ('o' == 111) && ('p' == 112) && ('q' == 113) && ('r' == 114) \
      && ('s' == 115) && ('t' == 116) && ('u' == 117) && ('v' == 118) \
      && ('w' == 119) && ('x' == 120) && ('y' == 121) && ('z' == 122) \
      && ('{' == 123) && ('|' == 124) && ('}' == 125) && ('~' == 126))
/* The character set is not based on ISO-646.  */
#error "gperf generated tables don't work with this execution character set. Please report a bug to <bug-gnu-gperf@gnu.org>."
#endif


#if defined(HAVE_STRING_H) && HAVE_STRING_H
#include <string.h>
#endif
#include "lookup-policy-5bit-cpu-8bit.h"
#include "lookup-policy-5bit-cpu-float32.h"
#include "lookup-policy-5bit-metal-8bit.h"
#include "lookup-policy-5bit-vulkan-8bit.h"
#include "lookup-policy-5bit-webgpu-8bit.h"
#include "lookup-policy-6bit-cpu-8bit.h"
#include "lookup-policy-6bit-cpu-float32.h"
#include "lookup-policy-6bit-metal-8bit.h"
#include "lookup-policy-6bit-vulkan-8bit.h"
#include "lookup-policy-6bit-webgpu-8bit.h"
#include "lookup-policy-certlut-cpu-8bit.h"
#include "lookup-policy-certlut-cpu-float32.h"
#include "lookup-policy-certlut-metal-8bit.h"
#include "lookup-policy-certlut-vulkan-8bit.h"
#include "lookup-policy-certlut-webgpu-8bit.h"
#include "lookup-policy-eytzinger-cpu-8bit.h"
#include "lookup-policy-eytzinger-cpu-float32.h"
#include "lookup-policy-eytzinger-metal-8bit.h"
#include "lookup-policy-eytzinger-vulkan-8bit.h"
#include "lookup-policy-eytzinger-webgpu-8bit.h"
#include "lookup-policy-fhedt-cpu-8bit.h"
#include "lookup-policy-fhedt-cpu-float32.h"
#include "lookup-policy-fhedt-metal-8bit.h"
#include "lookup-policy-fhedt-vulkan-8bit.h"
#include "lookup-policy-fhedt-webgpu-8bit.h"
#include "lookup-policy-mahalanobis-cpu-8bit.h"
#include "lookup-policy-mahalanobis-cpu-float32.h"
#include "lookup-policy-mahalanobis-metal-8bit.h"
#include "lookup-policy-mahalanobis-vulkan-8bit.h"
#include "lookup-policy-mahalanobis-webgpu-8bit.h"
#include "lookup-policy-mono-darkbg-cpu-8bit.h"
#include "lookup-policy-mono-darkbg-cpu-float32.h"
#include "lookup-policy-mono-lightbg-cpu-8bit.h"
#include "lookup-policy-mono-lightbg-cpu-float32.h"
#include "lookup-policy-none-cpu-8bit.h"
#include "lookup-policy-none-cpu-float32.h"
#include "lookup-policy-rbc-cpu-8bit.h"
#include "lookup-policy-rbc-cpu-float32.h"
#include "lookup-policy-rbc-metal-8bit.h"
#include "lookup-policy-rbc-vulkan-8bit.h"
#include "lookup-policy-rbc-webgpu-8bit.h"
#include "lookup-policy-vptree-cpu-8bit.h"
#include "lookup-policy-vptree-cpu-float32.h"
#include "lookup-policy-vptree-metal-8bit.h"
#include "lookup-policy-vptree-vulkan-8bit.h"
#include "lookup-policy-vptree-webgpu-8bit.h"
#include "lookup-policy-delaunay-cpu-8bit.h"
#include "lookup-policy-delaunay-cpu-float32.h"
#include "lookup-policy-delaunay-metal-8bit.h"
#include "lookup-policy-delaunay-vulkan-8bit.h"
#include "lookup-policy-delaunay-webgpu-8bit.h"
#include "lookup-policy-gridlut-cpu-8bit.h"
#include "lookup-policy-gridlut-cpu-float32.h"
#include "lookup-policy-gridlut-metal-8bit.h"
#include "lookup-policy-gridlut-vulkan-8bit.h"
#include "lookup-policy-gridlut-webgpu-8bit.h"
#include "lookup-policy-ordered-cpu-8bit.h"
#include "lookup-policy-ordered-cpu-float32.h"
#include "lookup-policy-ordered-metal-8bit.h"
#include "lookup-policy-ordered-vulkan-8bit.h"
#include "lookup-policy-ordered-webgpu-8bit.h"
#include "lookup-policy-blockcull-cpu-8bit.h"
#include "lookup-policy-blockcull-cpu-float32.h"
#include "lookup-policy-blockcull-metal-8bit.h"
#include "lookup-policy-blockcull-vulkan-8bit.h"
#include "lookup-policy-blockcull-webgpu-8bit.h"
#include "lookup-policy-none-metal-8bit.h"
#include "lookup-policy-none-vulkan-8bit.h"
#include "lookup-policy-none-webgpu-8bit.h"
#include "dither-policy-none-metal-8bit.h"
#include "dither-policy-none-vulkan-8bit.h"
#include "dither-policy-none-webgpu-8bit.h"
#include "dither-policy-none-metal-float32.h"
#include "lookup-policy-ordered-metal-float32.h"
#include "dither-policy-a-dither-metal-float32.h"
#include "dither-policy-x-dither-metal-float32.h"
#include "dither-policy-bluenoise-metal-float32.h"
#include "dither-policy-fs-metal-float32.h"
#include "dither-policy-atkinson-metal-float32.h"
#include "dither-policy-jajuni-metal-float32.h"
#include "dither-policy-stucki-metal-float32.h"
#include "dither-policy-burkes-metal-float32.h"
#include "dither-policy-sierra1-metal-float32.h"
#include "dither-policy-sierra2-metal-float32.h"
#include "dither-policy-sierra3-metal-float32.h"
#include "dither-policy-lso2-metal-float32.h"
#include "dither-policy-a-dither-metal-8bit.h"
#include "dither-policy-a-dither-vulkan-8bit.h"
#include "dither-policy-a-dither-webgpu-8bit.h"
#include "dither-policy-x-dither-metal-8bit.h"
#include "dither-policy-x-dither-vulkan-8bit.h"
#include "dither-policy-x-dither-webgpu-8bit.h"
#include "dither-policy-bluenoise-metal-8bit.h"
#include "dither-policy-bluenoise-vulkan-8bit.h"
#include "dither-policy-bluenoise-webgpu-8bit.h"
#include "dither-policy-none-cpu-8bit.h"
#include "dither-policy-none-cpu-float32.h"
#include "dither-policy-fs-cpu-8bit.h"
#include "dither-policy-fs-cpu-float32.h"
#include "dither-policy-atkinson-cpu-8bit.h"
#include "dither-policy-atkinson-cpu-float32.h"
#include "dither-policy-jajuni-cpu-8bit.h"
#include "dither-policy-jajuni-cpu-float32.h"
#include "dither-policy-stucki-cpu-8bit.h"
#include "dither-policy-stucki-cpu-float32.h"
#include "dither-policy-burkes-cpu-8bit.h"
#include "dither-policy-burkes-cpu-float32.h"
#include "dither-policy-sierra1-cpu-8bit.h"
#include "dither-policy-sierra1-cpu-float32.h"
#include "dither-policy-sierra2-cpu-8bit.h"
#include "dither-policy-sierra2-cpu-float32.h"
#include "dither-policy-sierra3-cpu-8bit.h"
#include "dither-policy-sierra3-cpu-float32.h"
#include "dither-policy-lso2-metal-8bit.h"
#include "dither-policy-lso2-vulkan-8bit.h"
#include "dither-policy-lso2-webgpu-8bit.h"
#include "dither-policy-fs-metal-8bit.h"
#include "dither-policy-fs-vulkan-8bit.h"
#include "dither-policy-fs-webgpu-8bit.h"
#include "dither-policy-atkinson-metal-8bit.h"
#include "dither-policy-atkinson-vulkan-8bit.h"
#include "dither-policy-atkinson-webgpu-8bit.h"
#include "dither-policy-jajuni-metal-8bit.h"
#include "dither-policy-jajuni-vulkan-8bit.h"
#include "dither-policy-jajuni-webgpu-8bit.h"
#include "dither-policy-stucki-metal-8bit.h"
#include "dither-policy-stucki-vulkan-8bit.h"
#include "dither-policy-stucki-webgpu-8bit.h"
#include "dither-policy-burkes-metal-8bit.h"
#include "dither-policy-burkes-vulkan-8bit.h"
#include "dither-policy-burkes-webgpu-8bit.h"
#include "dither-policy-sierra1-metal-8bit.h"
#include "dither-policy-sierra1-vulkan-8bit.h"
#include "dither-policy-sierra1-webgpu-8bit.h"
#include "dither-policy-sierra2-metal-8bit.h"
#include "dither-policy-sierra2-vulkan-8bit.h"
#include "dither-policy-sierra2-webgpu-8bit.h"
#include "dither-policy-sierra3-metal-8bit.h"
#include "dither-policy-sierra3-vulkan-8bit.h"
#include "dither-policy-sierra3-webgpu-8bit.h"
#include "dither-policy-lso2-cpu-8bit.h"
#include "dither-policy-lso2-cpu-float32.h"
#include "dither-policy-a-dither-cpu-8bit.h"
#include "dither-policy-a-dither-cpu-float32.h"
#include "dither-policy-x-dither-cpu-8bit.h"
#include "dither-policy-x-dither-cpu-float32.h"
#include "dither-policy-bluenoise-cpu-8bit.h"
#include "dither-policy-bluenoise-cpu-float32.h"
#include "loader-builtin.h"
#include "loader-coregraphics.h"
#include "loader-gd.h"
#include "loader-gdk-pixbuf2.h"
#include "loader-gnome-thumbnailer.h"
#include "loader-libjpeg.h"
#include "loader-libpng.h"
#include "loader-librsvg.h"
#include "loader-libtiff.h"
#include "loader-libwebp.h"
#include "loader-quicklook.h"
#include "loader-wic.h"
#include "encode-result.h"
#include "sixel-writer.h"
#include "encoder-core.h"
#include "chunk.h"
#include "frame.h"
#include "palette.h"
#include "palette-heckbert-metal-8bit.h"
#include "palette-heckbert-vulkan-8bit.h"
#include "palette-kmeans-metal-float32-refine.h"
#include "palette-kmeans-vulkan-float32-refine.h"
#include "progressive-repair-metal-float32.h"
#include "progressive-repair-vulkan-float32.h"
#include "loader-manager.h"
#include "timeline-logger.h"
#include "lookup-policy-blockcull-metal-float32.h"
#include "lookup-policy-5bit-metal-float32.h"
#include "lookup-policy-6bit-metal-float32.h"
#include "lookup-policy-gridlut-metal-float32.h"
#include "lookup-policy-certlut-metal-float32.h"
#include "lookup-policy-eytzinger-metal-float32.h"
#include "lookup-policy-vptree-metal-float32.h"
#include "lookup-policy-rbc-metal-float32.h"
#include "lookup-policy-mahalanobis-metal-float32.h"
#include "lookup-policy-delaunay-metal-float32.h"
#include "lookup-policy-fhedt-metal-float32.h"
#include "dither-point-vulkan-float32.h"

typedef SIXELSTATUS (*sixel_factory_class_new_fn)(
    sixel_allocator_t *allocator,
    void **object);

#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_1 sixel_lookup_policy_5bit_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_1 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_2 sixel_lookup_policy_5bit_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_2 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_3 sixel_lookup_policy_5bit_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_3 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_4 sixel_lookup_policy_5bit_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_4 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_5 sixel_lookup_policy_5bit_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_5 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_6 sixel_lookup_policy_6bit_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_6 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_7 sixel_lookup_policy_6bit_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_7 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_8 sixel_lookup_policy_6bit_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_8 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_9 sixel_lookup_policy_6bit_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_9 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_10 sixel_lookup_policy_6bit_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_10 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_11 sixel_lookup_policy_certlut_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_11 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_12 sixel_lookup_policy_certlut_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_12 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_13 sixel_lookup_policy_certlut_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_13 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_14 sixel_lookup_policy_certlut_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_14 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_15 sixel_lookup_policy_certlut_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_15 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_16 sixel_lookup_policy_eytzinger_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_16 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_17 sixel_lookup_policy_eytzinger_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_17 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_18 sixel_lookup_policy_eytzinger_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_18 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_19 sixel_lookup_policy_eytzinger_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_19 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_20 sixel_lookup_policy_eytzinger_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_20 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_21 sixel_lookup_policy_fhedt_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_21 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_22 sixel_lookup_policy_fhedt_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_22 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_23 sixel_lookup_policy_fhedt_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_23 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_24 sixel_lookup_policy_fhedt_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_24 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_25 sixel_lookup_policy_fhedt_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_25 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_26 sixel_lookup_policy_mahalanobis_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_26 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_27 sixel_lookup_policy_mahalanobis_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_27 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_28 sixel_lookup_policy_mahalanobis_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_28 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_29 sixel_lookup_policy_mahalanobis_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_29 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_30 sixel_lookup_policy_mahalanobis_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_30 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_31 sixel_lookup_policy_mono_darkbg_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_31 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_32 sixel_lookup_policy_mono_darkbg_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_32 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_33 sixel_lookup_policy_mono_lightbg_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_33 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_34 sixel_lookup_policy_mono_lightbg_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_34 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_35 sixel_lookup_policy_none_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_35 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_36 sixel_lookup_policy_none_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_36 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_37 sixel_lookup_policy_rbc_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_37 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_38 sixel_lookup_policy_rbc_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_38 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_39 sixel_lookup_policy_rbc_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_39 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_40 sixel_lookup_policy_rbc_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_40 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_41 sixel_lookup_policy_rbc_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_41 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_42 sixel_lookup_policy_vptree_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_42 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_43 sixel_lookup_policy_vptree_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_43 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_44 sixel_lookup_policy_vptree_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_44 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_45 sixel_lookup_policy_vptree_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_45 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_46 sixel_lookup_policy_vptree_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_46 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_47 sixel_lookup_policy_delaunay_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_47 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_48 sixel_lookup_policy_delaunay_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_48 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_49 sixel_lookup_policy_delaunay_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_49 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_50 sixel_lookup_policy_delaunay_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_50 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_51 sixel_lookup_policy_delaunay_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_51 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_52 sixel_lookup_policy_gridlut_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_52 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_53 sixel_lookup_policy_gridlut_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_53 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_54 sixel_lookup_policy_gridlut_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_54 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_55 sixel_lookup_policy_gridlut_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_55 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_56 sixel_lookup_policy_gridlut_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_56 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_57 sixel_lookup_policy_ordered_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_57 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_58 sixel_lookup_policy_ordered_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_58 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_59 sixel_lookup_policy_ordered_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_59 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_60 sixel_lookup_policy_ordered_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_60 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_61 sixel_lookup_policy_ordered_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_61 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_62 sixel_lookup_policy_blockcull_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_62 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_63 sixel_lookup_policy_blockcull_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_63 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_64 sixel_lookup_policy_blockcull_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_64 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_65 sixel_lookup_policy_blockcull_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_65 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_66 sixel_lookup_policy_blockcull_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_66 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_67 sixel_lookup_policy_none_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_67 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_68 sixel_lookup_policy_none_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_68 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_69 sixel_lookup_policy_none_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_69 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_70 sixel_dither_policy_none_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_70 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_71 sixel_dither_policy_none_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_71 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_72 sixel_dither_policy_none_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_72 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_73 sixel_dither_policy_none_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_73 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_74 sixel_lookup_policy_ordered_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_74 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_75 sixel_dither_policy_a_dither_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_75 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_76 sixel_dither_policy_x_dither_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_76 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_77 sixel_dither_policy_bluenoise_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_77 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_78 sixel_dither_policy_fs_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_78 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_79 sixel_dither_policy_atkinson_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_79 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_80 sixel_dither_policy_jajuni_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_80 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_81 sixel_dither_policy_stucki_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_81 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_82 sixel_dither_policy_burkes_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_82 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_83 sixel_dither_policy_sierra1_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_83 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_84 sixel_dither_policy_sierra2_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_84 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_85 sixel_dither_policy_sierra3_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_85 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_86 sixel_dither_policy_lso2_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_86 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_87 sixel_dither_policy_a_dither_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_87 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_88 sixel_dither_policy_a_dither_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_88 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_89 sixel_dither_policy_a_dither_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_89 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_90 sixel_dither_policy_x_dither_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_90 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_91 sixel_dither_policy_x_dither_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_91 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_92 sixel_dither_policy_x_dither_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_92 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_93 sixel_dither_policy_bluenoise_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_93 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_94 sixel_dither_policy_bluenoise_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_94 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_95 sixel_dither_policy_bluenoise_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_95 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_96 sixel_dither_policy_none_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_96 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_97 sixel_dither_policy_none_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_97 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_98 sixel_dither_policy_fs_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_98 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_99 sixel_dither_policy_fs_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_99 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_100 sixel_dither_policy_atkinson_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_100 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_101 sixel_dither_policy_atkinson_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_101 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_102 sixel_dither_policy_jajuni_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_102 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_103 sixel_dither_policy_jajuni_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_103 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_104 sixel_dither_policy_stucki_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_104 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_105 sixel_dither_policy_stucki_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_105 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_106 sixel_dither_policy_burkes_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_106 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_107 sixel_dither_policy_burkes_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_107 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_108 sixel_dither_policy_sierra1_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_108 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_109 sixel_dither_policy_sierra1_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_109 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_110 sixel_dither_policy_sierra2_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_110 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_111 sixel_dither_policy_sierra2_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_111 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_112 sixel_dither_policy_sierra3_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_112 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_113 sixel_dither_policy_sierra3_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_113 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_114 sixel_dither_policy_lso2_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_114 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_115 sixel_dither_policy_lso2_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_115 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_116 sixel_dither_policy_lso2_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_116 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_117 sixel_dither_policy_fs_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_117 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_118 sixel_dither_policy_fs_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_118 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_119 sixel_dither_policy_fs_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_119 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_120 sixel_dither_policy_atkinson_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_120 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_121 sixel_dither_policy_atkinson_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_121 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_122 sixel_dither_policy_atkinson_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_122 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_123 sixel_dither_policy_jajuni_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_123 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_124 sixel_dither_policy_jajuni_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_124 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_125 sixel_dither_policy_jajuni_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_125 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_126 sixel_dither_policy_stucki_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_126 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_127 sixel_dither_policy_stucki_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_127 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_128 sixel_dither_policy_stucki_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_128 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_129 sixel_dither_policy_burkes_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_129 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_130 sixel_dither_policy_burkes_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_130 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_131 sixel_dither_policy_burkes_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_131 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_132 sixel_dither_policy_sierra1_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_132 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_133 sixel_dither_policy_sierra1_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_133 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_134 sixel_dither_policy_sierra1_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_134 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_135 sixel_dither_policy_sierra2_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_135 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_136 sixel_dither_policy_sierra2_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_136 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_137 sixel_dither_policy_sierra2_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_137 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_138 sixel_dither_policy_sierra3_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_138 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_139 sixel_dither_policy_sierra3_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_139 0
#endif
#if HAVE_WEBGPU
# define SIXEL_FACTORY_CLASSID_CREATE_140 sixel_dither_policy_sierra3_webgpu_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_140 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_141 sixel_dither_policy_lso2_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_141 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_142 sixel_dither_policy_lso2_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_142 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_143 sixel_dither_policy_a_dither_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_143 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_144 sixel_dither_policy_a_dither_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_144 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_145 sixel_dither_policy_x_dither_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_145 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_146 sixel_dither_policy_x_dither_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_146 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_147 sixel_dither_policy_bluenoise_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_147 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_148 sixel_dither_policy_bluenoise_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_148 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_149 sixel_loader_builtin_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_149 0
#endif
#if HAVE_COREGRAPHICS
# define SIXEL_FACTORY_CLASSID_CREATE_150 sixel_loader_coregraphics_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_150 0
#endif
#if HAVE_GD
# define SIXEL_FACTORY_CLASSID_CREATE_151 sixel_loader_gd_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_151 0
#endif
#if HAVE_GDK_PIXBUF2
# define SIXEL_FACTORY_CLASSID_CREATE_152 sixel_loader_gdkpixbuf2_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_152 0
#endif
#if HAVE_FREEDESKTOP_THUMBNAILING
# define SIXEL_FACTORY_CLASSID_CREATE_153 sixel_loader_gnome_thumbnailer_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_153 0
#endif
#if HAVE_JPEG
# define SIXEL_FACTORY_CLASSID_CREATE_154 sixel_loader_libjpeg_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_154 0
#endif
#if HAVE_LIBPNG
# define SIXEL_FACTORY_CLASSID_CREATE_155 sixel_loader_libpng_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_155 0
#endif
#if HAVE_LIBRSVG
# define SIXEL_FACTORY_CLASSID_CREATE_156 sixel_loader_librsvg_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_156 0
#endif
#if HAVE_LIBTIFF
# define SIXEL_FACTORY_CLASSID_CREATE_157 sixel_loader_libtiff_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_157 0
#endif
#if HAVE_WEBP
# define SIXEL_FACTORY_CLASSID_CREATE_158 sixel_loader_libwebp_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_158 0
#endif
#if HAVE_COREGRAPHICS && HAVE_QUICKLOOK
# define SIXEL_FACTORY_CLASSID_CREATE_159 sixel_loader_quicklook_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_159 0
#endif
#if HAVE_WIC
# define SIXEL_FACTORY_CLASSID_CREATE_160 sixel_loader_wic_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_160 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_161 sixel_retained_plane_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_161 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_162 sixel_palette_apply_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_162 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_163 sixel_writer_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_163 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_164 sixel_encoder_core_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_164 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_165 sixel_encoder_core_normal_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_165 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_166 sixel_encoder_core_ormode_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_166 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_167 sixel_chunk_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_167 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_168 sixel_frame_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_168 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_169 sixel_palette_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_169 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_170 sixel_palette_heckbert_metal_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_170 0
#endif
#if HAVE_VULKAN && !HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_171 sixel_palette_heckbert_vulkan_8bit_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_171 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_172 sixel_palette_kmeans_metal_float32_refine_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_172 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_173 sixel_palette_kmeans_vulkan_float32_refine_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_173 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_174 sixel_progressive_repair_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_174 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_175 sixel_progressive_repair_vulkan_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_175 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_176 sixel_loader_manager_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_176 0
#endif
#if 1
# define SIXEL_FACTORY_CLASSID_CREATE_177 sixel_timeline_logger_factory_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_177 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_178 sixel_lookup_policy_blockcull_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_178 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_179 sixel_lookup_policy_5bit_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_179 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_180 sixel_lookup_policy_6bit_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_180 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_181 sixel_lookup_policy_gridlut_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_181 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_182 sixel_lookup_policy_certlut_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_182 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_183 sixel_lookup_policy_eytzinger_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_183 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_184 sixel_lookup_policy_vptree_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_184 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_185 sixel_lookup_policy_rbc_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_185 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_186 sixel_lookup_policy_mahalanobis_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_186 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_187 sixel_lookup_policy_delaunay_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_187 0
#endif
#if HAVE_METAL
# define SIXEL_FACTORY_CLASSID_CREATE_188 sixel_lookup_policy_fhedt_metal_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_188 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_189 sixel_dither_policy_none_vulkan_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_189 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_190 sixel_dither_policy_a_dither_vulkan_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_190 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_191 sixel_dither_policy_x_dither_vulkan_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_191 0
#endif
#if HAVE_VULKAN
# define SIXEL_FACTORY_CLASSID_CREATE_192 sixel_dither_policy_bluenoise_vulkan_float32_new
#else
# define SIXEL_FACTORY_CLASSID_CREATE_192 0
#endif
struct sixel_factory_classid_entry {
    char const *name;
    sixel_factory_class_new_fn create;
};

#define TOTAL_KEYWORDS 192
#define MIN_WORD_LENGTH 9
#define MAX_WORD_LENGTH 33
#define MIN_HASH_VALUE 21
#define MAX_HASH_VALUE 341
/* maximum key range = 321, duplicates = 0 */

#ifdef __GNUC__
__inline
#else
#ifdef __cplusplus
inline
#endif
#endif
static unsigned int
sixel_factory_classid_hash (register const char *str, register unsigned int len)
{
  static const unsigned short asso_values[] =
    {
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342,  82,  15,   3, 342, 102,
       80,  23, 342, 207, 177, 342,  43, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342,   0,  15,  85,
        3,   1,  38,  46,   5,  11, 135, 127,   0,  17,
        1,  16,  87, 168,  85,  38,   0,  21,  75, 110,
      100, 342, 162, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342, 342, 342, 342, 342,
      342, 342, 342, 342, 342, 342
    };
  register unsigned int hval = len;

  switch (hval)
    {
      default:
        hval += asso_values[(unsigned char)str[19]];
      /*FALLTHROUGH*/
      case 19:
      case 18:
      case 17:
      case 16:
      case 15:
      case 14:
        hval += asso_values[(unsigned char)str[13]];
      /*FALLTHROUGH*/
      case 13:
      case 12:
      case 11:
        hval += asso_values[(unsigned char)str[10]];
      /*FALLTHROUGH*/
      case 10:
      case 9:
      case 8:
        hval += asso_values[(unsigned char)str[7]];
      /*FALLTHROUGH*/
      case 7:
      case 6:
      case 5:
      case 4:
      case 3:
      case 2:
      case 1:
        hval += asso_values[(unsigned char)str[0]];
        break;
    }
  return hval;
}

static const struct sixel_factory_classid_entry sixel_factory_classid_wordlist[] =
  {
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"", 0}, {"", 0}, {"", 0},
    {"lookup/none.float32", SIXEL_FACTORY_CLASSID_CREATE_36},
    {"", 0},
    {"lookup/delaunay.8bit", SIXEL_FACTORY_CLASSID_CREATE_47},
    {"dither/none.float32", SIXEL_FACTORY_CLASSID_CREATE_97},
    {"", 0},
    {"lookup/delaunay.float32", SIXEL_FACTORY_CLASSID_CREATE_48},
    {"", 0}, {"", 0},
    {"lookup/delaunay.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_49},
    {"loader/builtin", SIXEL_FACTORY_CLASSID_CREATE_149},
    {"dither/none.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_73},
    {"lookup/delaunay.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_187},
    {"lookup/none.8bit", SIXEL_FACTORY_CLASSID_CREATE_35},
    {"", 0},
    {"dither/a_dither.8bit", SIXEL_FACTORY_CLASSID_CREATE_143},
    {"dither/none.8bit", SIXEL_FACTORY_CLASSID_CREATE_96},
    {"", 0},
    {"dither/a_dither.float32", SIXEL_FACTORY_CLASSID_CREATE_144},
    {"lookup/ordered.8bit", SIXEL_FACTORY_CLASSID_CREATE_57},
    {"lookup/none.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_67},
    {"dither/a_dither.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_87},
    {"lookup/ordered.float32", SIXEL_FACTORY_CLASSID_CREATE_58},
    {"dither/none.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_70},
    {"dither/a_dither.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_75},
    {"lookup/ordered.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_59},
    {"lookup/ordered.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_60},
    {"image/retained-plane", SIXEL_FACTORY_CLASSID_CREATE_161},
    {"lookup/ordered.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_74},
    {"", 0},
    {"dither/atkinson.8bit", SIXEL_FACTORY_CLASSID_CREATE_100},
    {"", 0},
    {"loader/libtiff", SIXEL_FACTORY_CLASSID_CREATE_157},
    {"dither/atkinson.float32", SIXEL_FACTORY_CLASSID_CREATE_101},
    {"", 0},
    {"loader/gd", SIXEL_FACTORY_CLASSID_CREATE_151},
    {"dither/atkinson.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_120},
    {"dither/bluenoise.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_93},
    {"dither/bluenoise.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_94},
    {"dither/atkinson.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_79},
    {"dither/bluenoise.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_77},
    {"dither/bluenoise.vulkan.float32", SIXEL_FACTORY_CLASSID_CREATE_192},
    {"dither/bluenoise.8bit", SIXEL_FACTORY_CLASSID_CREATE_147},
    {"", 0},
    {"lookup/mahalanobis.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_28},
    {"", 0}, {"", 0},
    {"lookup/mahalanobis.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_186},
    {"lookup/gridlut.8bit", SIXEL_FACTORY_CLASSID_CREATE_52},
    {"lookup/none.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_69},
    {"dither/bluenoise.float32", SIXEL_FACTORY_CLASSID_CREATE_148},
    {"lookup/gridlut.float32", SIXEL_FACTORY_CLASSID_CREATE_53},
    {"dither/none.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_72},
    {"dither/bluenoise.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_95},
    {"lookup/gridlut.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_54},
    {"lookup/gridlut.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_55},
    {"lookup/delaunay.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_51},
    {"lookup/gridlut.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_181},
    {"dither/fs.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_117},
    {"", 0},
    {"diagnostics/timeline-logger", SIXEL_FACTORY_CLASSID_CREATE_177},
    {"dither/fs.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_78},
    {"lookup/mahalanobis.float32", SIXEL_FACTORY_CLASSID_CREATE_27},
    {"lookup/mono-lightbg.8bit", SIXEL_FACTORY_CLASSID_CREATE_33},
    {"lookup/mahalanobis.8bit", SIXEL_FACTORY_CLASSID_CREATE_26},
    {"", 0},
    {"lookup/mono-lightbg.float32", SIXEL_FACTORY_CLASSID_CREATE_34},
    {"loader/gnome-thumbnailer", SIXEL_FACTORY_CLASSID_CREATE_153},
    {"dither/a_dither.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_89},
    {"lookup/none.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_68},
    {"dither/none.vulkan.float32", SIXEL_FACTORY_CLASSID_CREATE_189},
    {"", 0},
    {"dither/none.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_71},
    {"", 0}, {"", 0}, {"", 0},
    {"dither/fs.float32", SIXEL_FACTORY_CLASSID_CREATE_99},
    {"lookup/mono-darkbg.float32", SIXEL_FACTORY_CLASSID_CREATE_32},
    {"dither/fs.8bit", SIXEL_FACTORY_CLASSID_CREATE_98},
    {"lookup/mono-darkbg.8bit", SIXEL_FACTORY_CLASSID_CREATE_31},
    {"loader/libpng", SIXEL_FACTORY_CLASSID_CREATE_155},
    {"lookup/fhedt.8bit", SIXEL_FACTORY_CLASSID_CREATE_21},
    {"dither/lso2.float32", SIXEL_FACTORY_CLASSID_CREATE_142},
    {"dither/atkinson.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_122},
    {"lookup/certlut.8bit", SIXEL_FACTORY_CLASSID_CREATE_11},
    {"loader/coregraphics", SIXEL_FACTORY_CLASSID_CREATE_150},
    {"", 0},
    {"lookup/certlut.float32", SIXEL_FACTORY_CLASSID_CREATE_12},
    {"image/frame", SIXEL_FACTORY_CLASSID_CREATE_168},
    {"dither/lso2.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_86},
    {"lookup/certlut.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_13},
    {"lookup/certlut.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_14},
    {"io/sixel-writer", SIXEL_FACTORY_CLASSID_CREATE_163},
    {"lookup/certlut.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_182},
    {"dither/lso2.8bit", SIXEL_FACTORY_CLASSID_CREATE_141},
    {"", 0},
    {"loader/manager", SIXEL_FACTORY_CLASSID_CREATE_176},
    {"", 0}, {"", 0}, {"", 0},
    {"loader/wic", SIXEL_FACTORY_CLASSID_CREATE_160},
    {"dither/lso2.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_114},
    {"lookup/fhedt.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_188},
    {"lookup/mahalanobis.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_29},
    {"lookup/fhedt.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_23},
    {"processing/palette-apply", SIXEL_FACTORY_CLASSID_CREATE_162},
    {"lookup/rbc.8bit", SIXEL_FACTORY_CLASSID_CREATE_37},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"lookup/rbc.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_39},
    {"lookup/ordered.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_61},
    {"lookup/rbc.float32", SIXEL_FACTORY_CLASSID_CREATE_38},
    {"dither/x_dither.8bit", SIXEL_FACTORY_CLASSID_CREATE_145},
    {"", 0},
    {"lookup/rbc.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_40},
    {"dither/x_dither.float32", SIXEL_FACTORY_CLASSID_CREATE_146},
    {"", 0},
    {"lookup/rbc.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_185},
    {"dither/x_dither.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_90},
    {"", 0}, {"", 0},
    {"dither/x_dither.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_76},
    {"loader/librsvg", SIXEL_FACTORY_CLASSID_CREATE_156},
    {"", 0}, {"", 0},
    {"lookup/blockcull.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_64},
    {"lookup/blockcull.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_65},
    {"dither/lso2.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_116},
    {"lookup/blockcull.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_178},
    {"lookup/rbc.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_41},
    {"lookup/blockcull.8bit", SIXEL_FACTORY_CLASSID_CREATE_62},
    {"image/chunk", SIXEL_FACTORY_CLASSID_CREATE_167},
    {"lookup/fhedt.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_24},
    {"", 0},
    {"lookup/delaunay.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_50},
    {"lookup/mahalanobis.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_30},
    {"dither/stucki.8bit", SIXEL_FACTORY_CLASSID_CREATE_104},
    {"", 0},
    {"lookup/blockcull.float32", SIXEL_FACTORY_CLASSID_CREATE_63},
    {"lookup/gridlut.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_56},
    {"", 0},
    {"lookup/blockcull.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_66},
    {"", 0}, {"", 0},
    {"dither/stucki.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_127},
    {"dither/sierra3.8bit", SIXEL_FACTORY_CLASSID_CREATE_112},
    {"dither/a_dither.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_88},
    {"dither/lso2.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_115},
    {"dither/sierra3.float32", SIXEL_FACTORY_CLASSID_CREATE_113},
    {"dither/a_dither.vulkan.float32", SIXEL_FACTORY_CLASSID_CREATE_190},
    {"", 0},
    {"dither/sierra3.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_138},
    {"dither/sierra3.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_139},
    {"progressive/repair.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_174},
    {"dither/sierra3.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_85},
    {"dither/burkes.8bit", SIXEL_FACTORY_CLASSID_CREATE_106},
    {"lookup/fhedt.float32", SIXEL_FACTORY_CLASSID_CREATE_22},
    {"dither/stucki.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_126},
    {"quant/palette", SIXEL_FACTORY_CLASSID_CREATE_169},
    {"", 0},
    {"dither/stucki.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_81},
    {"dither/atkinson.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_121},
    {"dither/stucki.float32", SIXEL_FACTORY_CLASSID_CREATE_105},
    {"dither/burkes.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_130},
    {"dither/stucki.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_128},
    {"dither/x_dither.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_92},
    {"codec/encoder-core", SIXEL_FACTORY_CLASSID_CREATE_164},
    {"lookup/fhedt.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_25},
    {"", 0},
    {"dither/jajuni.8bit", SIXEL_FACTORY_CLASSID_CREATE_102},
    {"lookup/vptree.8bit", SIXEL_FACTORY_CLASSID_CREATE_42},
    {"", 0},
    {"loader/libjpeg", SIXEL_FACTORY_CLASSID_CREATE_154},
    {"lookup/6bit.float32", SIXEL_FACTORY_CLASSID_CREATE_7},
    {"codec/encoder-core.normal", SIXEL_FACTORY_CLASSID_CREATE_165},
    {"lookup/certlut.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_15},
    {"dither/burkes.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_129},
    {"dither/jajuni.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_124},
    {"lookup/vptree.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_45},
    {"dither/burkes.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_82},
    {"lookup/6bit.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_180},
    {"dither/burkes.float32", SIXEL_FACTORY_CLASSID_CREATE_107},
    {"", 0},
    {"dither/burkes.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_131},
    {"", 0},
    {"lookup/6bit.8bit", SIXEL_FACTORY_CLASSID_CREATE_6},
    {"quant/heckbert.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_170},
    {"quant/heckbert.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_171},
    {"loader/libwebp", SIXEL_FACTORY_CLASSID_CREATE_158},
    {"codec/encoder-core.ormode", SIXEL_FACTORY_CLASSID_CREATE_166},
    {"dither/jajuni.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_123},
    {"lookup/vptree.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_44},
    {"lookup/6bit.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_8},
    {"dither/jajuni.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_80},
    {"lookup/vptree.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_184},
    {"dither/jajuni.float32", SIXEL_FACTORY_CLASSID_CREATE_103},
    {"lookup/vptree.float32", SIXEL_FACTORY_CLASSID_CREATE_43},
    {"dither/jajuni.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_125},
    {"lookup/vptree.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_46},
    {"", 0}, {"", 0}, {"", 0},
    {"dither/sierra2.8bit", SIXEL_FACTORY_CLASSID_CREATE_110},
    {"lookup/5bit.float32", SIXEL_FACTORY_CLASSID_CREATE_2},
    {"", 0},
    {"dither/sierra2.float32", SIXEL_FACTORY_CLASSID_CREATE_111},
    {"dither/fs.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_119},
    {"", 0},
    {"dither/sierra2.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_135},
    {"dither/sierra2.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_136},
    {"lookup/5bit.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_179},
    {"dither/sierra2.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_84},
    {"progressive/repair.vulkan.float32", SIXEL_FACTORY_CLASSID_CREATE_175},
    {"lookup/eytzinger.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_18},
    {"lookup/eytzinger.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_19},
    {"lookup/5bit.8bit", SIXEL_FACTORY_CLASSID_CREATE_1},
    {"lookup/eytzinger.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_183},
    {"", 0},
    {"lookup/eytzinger.8bit", SIXEL_FACTORY_CLASSID_CREATE_16},
    {"", 0}, {"", 0},
    {"lookup/6bit.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_10},
    {"lookup/5bit.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_3},
    {"loader/gdk-pixbuf2", SIXEL_FACTORY_CLASSID_CREATE_152},
    {"dither/sierra1.8bit", SIXEL_FACTORY_CLASSID_CREATE_108},
    {"", 0},
    {"lookup/eytzinger.float32", SIXEL_FACTORY_CLASSID_CREATE_17},
    {"dither/sierra1.float32", SIXEL_FACTORY_CLASSID_CREATE_109},
    {"", 0},
    {"lookup/eytzinger.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_20},
    {"dither/sierra1.metal.8bit", SIXEL_FACTORY_CLASSID_CREATE_132},
    {"dither/sierra1.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_133},
    {"", 0},
    {"dither/sierra1.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_83},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"dither/sierra3.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_140},
    {"", 0},
    {"lookup/6bit.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_9},
    {"", 0}, {"", 0},
    {"quant/kmeans.metal.float32", SIXEL_FACTORY_CLASSID_CREATE_172},
    {"", 0},
    {"dither/x_dither.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_91},
    {"", 0}, {"", 0},
    {"dither/x_dither.vulkan.float32", SIXEL_FACTORY_CLASSID_CREATE_191},
    {"", 0},
    {"lookup/5bit.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_5},
    {"dither/fs.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_118},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"loader/quicklook", SIXEL_FACTORY_CLASSID_CREATE_159},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"lookup/5bit.vulkan.8bit", SIXEL_FACTORY_CLASSID_CREATE_4},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"quant/kmeans.vulkan.float32", SIXEL_FACTORY_CLASSID_CREATE_173},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"dither/sierra2.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_137},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0},
    {"", 0}, {"", 0}, {"", 0},
    {"dither/sierra1.webgpu.8bit", SIXEL_FACTORY_CLASSID_CREATE_134}
  };

const struct sixel_factory_classid_entry *
sixel_factory_classid_lookup (register const char *str, register unsigned int len)
{
  if (len <= MAX_WORD_LENGTH && len >= MIN_WORD_LENGTH)
    {
      unsigned int key = sixel_factory_classid_hash (str, len);

      if (key <= MAX_HASH_VALUE)
        {
          register const char *s = sixel_factory_classid_wordlist[key].name;

          if (*str == *s && !strcmp (str + 1, s + 1))
            return &sixel_factory_classid_wordlist[key];
        }
    }
  return 0;
}

#undef TOTAL_KEYWORDS
#undef MIN_WORD_LENGTH
#undef MAX_WORD_LENGTH
#undef MIN_HASH_VALUE
#undef MAX_HASH_VALUE
