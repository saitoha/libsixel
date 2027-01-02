#
# @configure_input@
#
SUBDIRS = include src converters tools python
DIST_SUBDIRS = $(SUBDIRS)

# Keep image fixtures in release archives for converter test coverage.
DIST_IMAGE_FILES = $(shell cd $(srcdir) && find images -type f -print)
# Keep converter regression PoCs referenced from converters/test_impl.
DIST_TEST_FIXTURES = \
	tests/issue/166/poc \
	tests/issue/167/poc \
	tests/issue/200/POC_img2sixel_heap_buffer_overflow \
	tests/issue/220/poc1_gif_oob.gif \
	tests/issue/220/poc2_sixel_dcs_signed_integer_overflow.sixel \
	tests/issue/220/poc3_encoder_integer_overflow.gif \
	tests/issue/220/poc5_encode_integer_overflow.gif \
	tests/issue/220/poc6_quant_integer_overflow_8x8.png \
	tests/issue/222/poc_encode_bytes_packed_g1.c \
	tests/issue/GHSA-hx93-w8p2-ffh5/poc_encode_highcolor_overflow.c \
	tests/issue/GHSA-9jm7-77gr-qghv/parser-overflow.c \
	tests/issue/GHSA-9jm7-77gr-qghv/oob-write-input.c \
	tests/issue/GHSA-wpx3-h5g8-qr3w/decode-raw-null-palette.c \
	tests/issue/GHSA-wpx3-h5g8-qr3w/decode-null-palette.c \
	tests/issue/GHSA-hrj6-5f67-rrwj/writer-scale-dimensions.c \
	tests/issue/GHSA-mfw2-w5fw-rpwh/integer-overflow-variants.c \
	tests/issue/GHSA-cv2c-59gp-q695/frame-resize-caller-owned.c \
	tests/issue/GHSA-cv2c-59gp-q695/frame-init-ownership.c \
	tests/issue/GHSA-jf24-pj36-j537/node-allocation-failure.c \
	tests/issue/GHSA-w2v3-mvfp-r7xw/palette-allocation-failure.c \
	tests/issue/GHSA-ww96-wvpq-9fcq/encode-bytes-color-option-stride.c \
	tests/issue/GHSA-8rff-g942-rpc5/jpeg-dimension-overflow.c \
	tests/issue/GHSA-8rff-g942-rpc5/poc_jpeg_dimension_overflow.jpg \
	tests/issue/GHSA-3jhj-773x-r2p4/highcolor-small-palette.c \
	tests/issue/GHSA-mjvp-xfxp-phmv/pnm-parser-overflow.c \
	tests/issue/GHSA-2fhh-p97h-384x/decoder-palette-slot255.c \
	tests/issue/GHSA-v33x-m44p-24m3/scale-image-stride.c \
	tests/issue/GHSA-wwx7-fc57-fh54/decode-raw-allocator-free.c \
	tests/issue/GHSA-96rq-whcv-65c9/decoder-new-allocator-unref.c \
	tests/issue/226/allocator-free.c \
	tests/issue/release-1.8.7-r3/frame-clip-allocation-failure.c \
	tests/issue/release-1.8.7-r4/encode-bytes-input-unchanged.c \
	tests/issue/GHSA-9fcc-3v28-fv3f/frame-clip-bounds.c \
	tests/issue/GHSA-h55c-frm4-qph3/palette-index-bound.c \
	tests/issue/GHSA-h2p3-x26x-53jr/dither-palette-size.c \
	tests/issue/GHSA-2jwr-87rf-7mq5/transparent-index.gif \
	tests/issue/GHSA-7h68-ch2x-9695/huge-area.six \
	tests/issue/235/frame-new-default-allocator-leak.c

EXTRA_DIST = build-aux/compare/cmp build-aux/compare/diff m4/sixel_compare.m4 \
    LICENSE LICENSE.images LICENSE.mesa LICENSE.pngsuite \
	LICENSE.pnmcolormap LICENSE.sdump LICENSE.sixel LICENSE.stb \
	$(DIST_IMAGE_FILES) \
	$(DIST_TEST_FIXTURES)

ACLOCAL_AMFLAGS = -I m4 ${ACLOCAL_FLAGS}

srcdir = @srcdir@
VPATH = @srcdir@

# pkgconfig
pkgconfigdir = @pkgconfigdir@
pkgconfig_DATA = $(builddir)/libsixel.pc

CLEANFILES = $(builddir)/package.json \
	$(builddir)/poc_encode_highcolor_overflow$(EXEEXT) \
	$(builddir)/issue-ghsa-9jm7-77gr-qghv$(EXEEXT) \
	$(builddir)/issue-ghsa-9jm7-77gr-qghv-oob-input$(EXEEXT) \
	$(builddir)/issue-ghsa-wpx3-h5g8-qr3w-decode-raw$(EXEEXT) \
	$(builddir)/issue-ghsa-wpx3-h5g8-qr3w-decode$(EXEEXT) \
	$(builddir)/issue-ghsa-hrj6-5f67-rrwj$(EXEEXT) \
	$(builddir)/issue-ghsa-mfw2-w5fw-rpwh$(EXEEXT) \
	$(builddir)/issue-ghsa-cv2c-59gp-q695$(EXEEXT) \
	$(builddir)/issue-ghsa-cv2c-59gp-q695-ownership$(EXEEXT) \
	$(builddir)/issue-ghsa-jf24-pj36-j537$(EXEEXT) \
	$(builddir)/issue-ghsa-w2v3-mvfp-r7xw$(EXEEXT) \
	$(builddir)/issue-ghsa-ww96-wvpq-9fcq$(EXEEXT) \
	$(builddir)/issue-ghsa-8rff-g942-rpc5$(EXEEXT) \
	$(builddir)/issue-ghsa-3jhj-773x-r2p4$(EXEEXT) \
	$(builddir)/issue-ghsa-mjvp-xfxp-phmv$(EXEEXT) \
	$(builddir)/issue-ghsa-2fhh-p97h-384x$(EXEEXT) \
	$(builddir)/issue-ghsa-v33x-m44p-24m3$(EXEEXT) \
	$(builddir)/issue-235-frame-new-default-allocator-leak$(EXEEXT) \
	$(builddir)/issue-ghsa-wwx7-fc57-fh54-decode-raw$(EXEEXT) \
	$(builddir)/issue-ghsa-96rq-whcv-65c9$(EXEEXT) \
	$(builddir)/issue-226-allocator-free$(EXEEXT) \
	$(builddir)/issue-r3-frame-clip-allocation$(EXEEXT) \
	$(builddir)/issue-r4-encode-bytes-input$(EXEEXT) \
	$(builddir)/issue-ghsa-9fcc-3v28-fv3f$(EXEEXT) \
	$(builddir)/issue-ghsa-h55c-frm4-qph3$(EXEEXT) \
	$(builddir)/issue-ghsa-h2p3-x26x-53jr$(EXEEXT) \
	$(builddir)/valgrind.log \
	$(builddir)/test.log \
	$(builddir)/unittest.log

all-am:
	cp $(builddir)/package.json.in $(builddir)/package.json

check-am:

dist-windows: dist-zip
	mkdir -p @PACKAGE_NAME@-@PACKAGE_VERSION@/bin-windows
	cp converters/*.exe @PACKAGE_NAME@-@PACKAGE_VERSION@/bin-windows/
	zip -u @PACKAGE_NAME@-@PACKAGE_VERSION@.zip @PACKAGE_NAME@-@PACKAGE_VERSION@/bin-windows/*.exe
	mv -v @PACKAGE_NAME@-@PACKAGE_VERSION@.zip \
	    lib@PACKAGE_NAME@-@PACKAGE_VERSION@-$$(./config.status --config|tr \  \\n|grep ^--host|cut -f2 -d=).zip

dist-windows-i686-vexe:
	tools/vexe --host=i686-w64-mingw32 debian dist-windows
	docker ps -a --filter ancestor=libsixel-debian --format '{{.ID}}' | xargs -I{} docker cp {}:/tmp/libsixel/lib@PACKAGE_NAME@-@PACKAGE_VERSION@-i686-w64-mingw32.zip .

dist-windows-x86_64-vexe:
	tools/vexe --host=x86_64-w64-mingw32 debian dist-windows
	docker ps -a --filter ancestor=libsixel-debian --format '{{.ID}}' | xargs -I{} docker cp {}:/tmp/libsixel/lib@PACKAGE_NAME@-@PACKAGE_VERSION@-x86_64-w64-mingw32.zip .

unittest: all
	cd $(srcdir)/src && $(MAKE) unittest 2>&1 |tee $(builddir)/unittest.log

test: all
	cd src && $(MAKE) unittest 2>&1 |tee $(builddir)/test.log
	cd converters && $(MAKE) test 2>&1 |tee -a $(builddir)/test.log

winetest: all
	cd converters && $(MAKE) winetest

valgrind: all
	valgrind --leak-check=full --show-reachable=no --error-limit=no img2sixel images/snake.jpg -dfs 2>&1 \
		| grep ^== \
		| tee $(builddir)/valgrind.log
	grep "All heap blocks were freed" $(builddir)/valgrind.log || \
		grep "definitely lost: 0 bytes in 0 blocks" valgrind.log
	grep "All heap blocks were freed" $(builddir)/valgrind.log || \
		grep "indirectly lost: 0 bytes in 0 blocks" valgrind.log

coveralls:
	coveralls -e config.h -e stb_image.h -e stb_image_write.h -e examples -e include -e perl -e php -e ruby -e wic

coveralls-dryrun: test
	coveralls -e config.h -e stb_image.h -e stb_image_write.h -e examples -e include -e perl -e php -e ruby -e wic --dryrun

issue-131:
	converters/img2sixel --high-color tests/issue/131/2020-01-30-img2sixel.gif

issue-136:
	converters/img2sixel -8 tests/issue/136/poc

issue-150:
	converters/img2sixel -i tests/issue/150/poc -o tmp.sixel

issue-156:
	converters/img2sixel -o ./a.sixel -7 -p 1 -C 5 -d stucki -E size -i tests/issue/156/poc -o tmp.sixel

issue-156-vexe:
	AFL_USE_ASAN=1 CC=clang CFLAGS="-fsanitize=address -O0 -g" tools/vexe --disable-shared ubuntu issue-156

issue-163:
	converters/img2sixel tests/issue/163/poc0

issue-163-vexe:
	AFL_USE_ASAN=1 CC=clang CFLAGS="-fsanitize=address -O0 -g" tools/vexe --disable-shared ubuntu issue-163

issue-165:
	converters/img2sixel tests/issue/165/poc

issue-165-vexe:
	tools/vexe --without-png ubuntu issue-165

issue-166:
	converters/img2sixel ../tests/issue/166/poc -w128 ; test $$? = 255 -o $$? = 127

issue-166-vexe:
	tools/vexe --platform=amd64 ubuntu issue-166

issue-167:
	converters/img2sixel ../tests/issue/167/poc -h128 ; test $$? = 255 -o $$? = 127

issue-167-vexe:
	tools/vexe --platform=amd64 ubuntu issue-167

issue-200:
	converters/img2sixel --7bit-mode -8 --invert --palette-type=auto --verbose tests/issue/200/POC_img2sixel_heap_buffer_overflow -o /dev/null

issue-207: all
	converters/img2sixel -h 50% -r lanczos3 -w 300px tests/issue/207/poc; test $$? = 255 -o $$? = 127

issue-207-vexe:
	CC=clang CFLAGS="-fsanitize=address -O0 -g -fno-omit-frame-pointer" tools/vexe ubuntu issue-207

issue-220:
	converters/img2sixel -B '#000000' tests/issue/220/poc1_gif_oob.gif -o /dev/null
	converters/sixel2png -i tests/issue/220/poc2_sixel_dcs_signed_integer_overflow.sixel -o /dev/null; test $$? = 255 -o $$? = 127
	converters/img2sixel -h 1890177820 -e -I -C 637555838 -S -o /dev/null tests/issue/220/poc3_encoder_integer_overflow.gif; test $$? = 255 -o $$? = 127
	converters/img2sixel -S -o /dev/null tests/issue/220/poc5_encode_integer_overflow.gif
	converters/img2sixel -p4 -C 2147483647 -o /dev/null tests/issue/220/poc6_quant_integer_overflow_8x8.png; test $$? = 255 -o $$? = 127

issue-ghsa-hx93-w8p2-ffh5: all
	$(LIBTOOL) --mode=link $(CC) $(CFLAGS) $(CPPFLAGS) \
		-I$(builddir)/include -I$(srcdir)/include \
		$(srcdir)/tests/issue/GHSA-hx93-w8p2-ffh5/poc_encode_highcolor_overflow.c \
		src/libsixel.la -o $(builddir)/poc_encode_highcolor_overflow$(EXEEXT)
	$(builddir)/poc_encode_highcolor_overflow$(EXEEXT)

issue-ghsa-9jm7-77gr-qghv:
	$(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/src $(CPPFLAGS) $(LIBCURL_CFLAGS) \
		$(CFLAGS) $(LDFLAGS) \
		-o $(builddir)/issue-ghsa-9jm7-77gr-qghv$(EXEEXT) \
		$(top_srcdir)/tests/issue/GHSA-9jm7-77gr-qghv/parser-overflow.c \
		$(top_srcdir)/src/allocator.c $(top_srcdir)/src/status.c \
		$(LIBCURL_LIBS) $(LIBS) -lm
	$(builddir)/issue-ghsa-9jm7-77gr-qghv$(EXEEXT)

issue-ghsa-9jm7-77gr-qghv-oob: all
	$(CC) $(DEFS) $(DEFAULT_INCLUDES) $(CPPFLAGS) $(CFLAGS) \
		$(LDFLAGS) \
		-o $(builddir)/issue-ghsa-9jm7-77gr-qghv-oob-input$(EXEEXT) \
		$(top_srcdir)/tests/issue/GHSA-9jm7-77gr-qghv/oob-write-input.c \
		$(LIBS)
	ASAN_OPTIONS=abort_on_error=1:detect_leaks=0; \
	export ASAN_OPTIONS; \
	$(builddir)/issue-ghsa-9jm7-77gr-qghv-oob-input$(EXEEXT) \
		| converters/sixel2png -o /dev/null; \
	test $$? = 255 -o $$? = 127

issue-ghsa-wpx3-h5g8-qr3w-decode-raw:
	$(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/src $(CPPFLAGS) $(LIBCURL_CFLAGS) \
		$(CFLAGS) $(LDFLAGS) \
		-o $(builddir)/issue-ghsa-wpx3-h5g8-qr3w-decode-raw$(EXEEXT) \
		$(top_srcdir)/tests/issue/GHSA-wpx3-h5g8-qr3w/decode-raw-null-palette.c \
		$(top_srcdir)/src/fromsixel.c $(top_srcdir)/src/allocator.c \
		$(top_srcdir)/src/status.c $(LIBCURL_LIBS) $(LIBS) -lm
	$(builddir)/issue-ghsa-wpx3-h5g8-qr3w-decode-raw$(EXEEXT)

issue-ghsa-wpx3-h5g8-qr3w-decode:
	$(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/src $(CPPFLAGS) $(LIBCURL_CFLAGS) \
		$(CFLAGS) $(LDFLAGS) \
		-o $(builddir)/issue-ghsa-wpx3-h5g8-qr3w-decode$(EXEEXT) \
		$(top_srcdir)/tests/issue/GHSA-wpx3-h5g8-qr3w/decode-null-palette.c \
		$(top_srcdir)/src/fromsixel.c $(top_srcdir)/src/allocator.c \
		$(top_srcdir)/src/status.c $(LIBCURL_LIBS) $(LIBS) -lm
	$(builddir)/issue-ghsa-wpx3-h5g8-qr3w-decode$(EXEEXT)

issue-ghsa-wpx3-h5g8-qr3w:
	$(MAKE) $(AM_MAKEFLAGS) issue-ghsa-wpx3-h5g8-qr3w-decode-raw
	$(MAKE) $(AM_MAKEFLAGS) issue-ghsa-wpx3-h5g8-qr3w-decode

issue-ghsa-hrj6-5f67-rrwj: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-hrj6-5f67-rrwj/writer-scale-dimensions.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-hrj6-5f67-rrwj$(EXEEXT)
	$(builddir)/issue-ghsa-hrj6-5f67-rrwj$(EXEEXT)

issue-ghsa-mfw2-w5fw-rpwh: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-mfw2-w5fw-rpwh/integer-overflow-variants.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-mfw2-w5fw-rpwh$(EXEEXT)
	$(builddir)/issue-ghsa-mfw2-w5fw-rpwh$(EXEEXT)

issue-ghsa-cv2c-59gp-q695: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-cv2c-59gp-q695/frame-resize-caller-owned.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-cv2c-59gp-q695$(EXEEXT)
	$(builddir)/issue-ghsa-cv2c-59gp-q695$(EXEEXT)

issue-ghsa-jf24-pj36-j537: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-jf24-pj36-j537/node-allocation-failure.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-jf24-pj36-j537$(EXEEXT)
	$(builddir)/issue-ghsa-jf24-pj36-j537$(EXEEXT)

issue-ghsa-w2v3-mvfp-r7xw: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-w2v3-mvfp-r7xw/palette-allocation-failure.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-w2v3-mvfp-r7xw$(EXEEXT)
	$(builddir)/issue-ghsa-w2v3-mvfp-r7xw$(EXEEXT)

issue-ghsa-ww96-wvpq-9fcq: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-ww96-wvpq-9fcq/encode-bytes-color-option-stride.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-ww96-wvpq-9fcq$(EXEEXT)
	$(builddir)/issue-ghsa-ww96-wvpq-9fcq$(EXEEXT)

issue-ghsa-8rff-g942-rpc5: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-8rff-g942-rpc5/jpeg-dimension-overflow.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-8rff-g942-rpc5$(EXEEXT)
	$(builddir)/issue-ghsa-8rff-g942-rpc5$(EXEEXT) \
		$(top_srcdir)/tests/issue/GHSA-8rff-g942-rpc5/poc_jpeg_dimension_overflow.jpg

issue-ghsa-3jhj-773x-r2p4: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-3jhj-773x-r2p4/highcolor-small-palette.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-3jhj-773x-r2p4$(EXEEXT)
	$(builddir)/issue-ghsa-3jhj-773x-r2p4$(EXEEXT)

# Built with UndefinedBehaviorSanitizer so a reverted parser bound traps.
issue-ghsa-mjvp-xfxp-phmv: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) \
		-fsanitize=undefined -fsanitize-undefined-trap-on-error $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-mjvp-xfxp-phmv/pnm-parser-overflow.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-mjvp-xfxp-phmv$(EXEEXT)
	$(builddir)/issue-ghsa-mjvp-xfxp-phmv$(EXEEXT)

issue-ghsa-2fhh-p97h-384x: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-2fhh-p97h-384x/decoder-palette-slot255.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-2fhh-p97h-384x$(EXEEXT)
	$(builddir)/issue-ghsa-2fhh-p97h-384x$(EXEEXT)

issue-ghsa-v33x-m44p-24m3: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-v33x-m44p-24m3/scale-image-stride.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-v33x-m44p-24m3$(EXEEXT)
	$(builddir)/issue-ghsa-v33x-m44p-24m3$(EXEEXT)

issue-235-frame-new-default-allocator-leak:
	$(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		-o $(builddir)/issue-235-frame-new-default-allocator-leak$(EXEEXT) \
		$(top_srcdir)/tests/issue/235/frame-new-default-allocator-leak.c \
		-lm
	$(builddir)/issue-235-frame-new-default-allocator-leak$(EXEEXT)

issue-235:
	$(MAKE) $(AM_MAKEFLAGS) issue-235-frame-new-default-allocator-leak

issue-ghsa-wwx7-fc57-fh54-decode-raw:
	$(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/src $(CPPFLAGS) $(LIBCURL_CFLAGS) \
		$(CFLAGS) $(LDFLAGS) \
		-o $(builddir)/issue-ghsa-wwx7-fc57-fh54-decode-raw$(EXEEXT) \
		$(top_srcdir)/tests/issue/GHSA-wwx7-fc57-fh54/decode-raw-allocator-free.c \
		$(top_srcdir)/src/fromsixel.c $(top_srcdir)/src/allocator.c \
		$(top_srcdir)/src/status.c $(LIBCURL_LIBS) $(LIBS) -lm
	$(builddir)/issue-ghsa-wwx7-fc57-fh54-decode-raw$(EXEEXT)

issue-ghsa-wwx7-fc57-fh54:
	$(MAKE) $(AM_MAKEFLAGS) issue-ghsa-wwx7-fc57-fh54-decode-raw

issue-226-allocator-free: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/226/allocator-free.c \
		src/libsixel.la -o $(builddir)/issue-226-allocator-free$(EXEEXT)
	$(builddir)/issue-226-allocator-free$(EXEEXT)

issue-226:
	$(MAKE) $(AM_MAKEFLAGS) issue-226-allocator-free

issue-r3-frame-clip-allocation: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/release-1.8.7-r3/frame-clip-allocation-failure.c \
		src/libsixel.la -o $(builddir)/issue-r3-frame-clip-allocation$(EXEEXT)
	$(builddir)/issue-r3-frame-clip-allocation$(EXEEXT)

issue-release-1.8.7-r3:
	$(MAKE) $(AM_MAKEFLAGS) issue-r3-frame-clip-allocation

issue-ghsa-cv2c-59gp-q695-ownership: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-cv2c-59gp-q695/frame-init-ownership.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-cv2c-59gp-q695-ownership$(EXEEXT)
	$(builddir)/issue-ghsa-cv2c-59gp-q695-ownership$(EXEEXT)

issue-r4-encode-bytes-input: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/release-1.8.7-r4/encode-bytes-input-unchanged.c \
		src/libsixel.la -o $(builddir)/issue-r4-encode-bytes-input$(EXEEXT)
	$(builddir)/issue-r4-encode-bytes-input$(EXEEXT)

issue-ghsa-9fcc-3v28-fv3f: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-9fcc-3v28-fv3f/frame-clip-bounds.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-9fcc-3v28-fv3f$(EXEEXT)
	$(builddir)/issue-ghsa-9fcc-3v28-fv3f$(EXEEXT)

issue-ghsa-h55c-frm4-qph3: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-h55c-frm4-qph3/palette-index-bound.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-h55c-frm4-qph3$(EXEEXT)
	$(builddir)/issue-ghsa-h55c-frm4-qph3$(EXEEXT)

issue-ghsa-h2p3-x26x-53jr: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-h2p3-x26x-53jr/dither-palette-size.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-h2p3-x26x-53jr$(EXEEXT)
	$(builddir)/issue-ghsa-h2p3-x26x-53jr$(EXEEXT)

issue-release-1.8.7-r4:
	$(MAKE) $(AM_MAKEFLAGS) issue-ghsa-9fcc-3v28-fv3f
	$(MAKE) $(AM_MAKEFLAGS) issue-ghsa-h55c-frm4-qph3
	$(MAKE) $(AM_MAKEFLAGS) issue-ghsa-h2p3-x26x-53jr
	$(MAKE) $(AM_MAKEFLAGS) issue-ghsa-cv2c-59gp-q695-ownership
	$(MAKE) $(AM_MAKEFLAGS) issue-r4-encode-bytes-input

issue-ghsa-96rq-whcv-65c9: all
	$(LIBTOOL) --mode=link $(CC) $(DEFS) $(DEFAULT_INCLUDES) \
		-I$(top_builddir) -I$(top_builddir)/include \
		-I$(top_srcdir)/include -I$(top_srcdir)/src \
		$(CPPFLAGS) $(CFLAGS) $(LDFLAGS) \
		$(top_srcdir)/tests/issue/GHSA-96rq-whcv-65c9/decoder-new-allocator-unref.c \
		src/libsixel.la -o $(builddir)/issue-ghsa-96rq-whcv-65c9$(EXEEXT)
	$(builddir)/issue-ghsa-96rq-whcv-65c9$(EXEEXT)

libsixel-libsixel-issue-73:
	converters/img2sixel tests/issue/libsixel-libsixel/73/stbi_1561_poc.bin

libsixel-libsixel-issue-51:
	converters/img2sixel tests/issue/libsixel-libsixel/51/stbi_1561_poc\ 2.bin
