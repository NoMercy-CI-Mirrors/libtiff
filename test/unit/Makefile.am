# Tag Image File Format (TIFF) Software
#
# Process this file with automake to produce Makefile.in.
#
# Google Test unit tests.  Each test_<name>.cpp is built into the
# unit_<name> program.  There are two kinds of test program (see
# doc/sphinx/project/unit-tests.rst):
#
# - White-box tests of library internals are linked against the
#   libtiff_unit convenience library (a static, never-installed copy of
#   libtiff) so that internal symbols are visible.
# - Black-box tests of the public API include only tiffio.h and link the
#   regular (shared, where built) library, as an application would.

AUTOMAKE_OPTIONS = 1.11 color-tests parallel-tests foreign

EXTRA_DIST = \
	CMakeLists.txt \
	check_api_pins.cmake \
	check_api_pins.sh \
	gen_rational_golden.py \
	rational_golden.h \
	raw_tiff.h \
	tiff_image_compare.h \
	tiff_test_support.h \
	tool_cli.h \
	tool_codecs.h \
	tool_runner.h \
	tool_unreadable_input.h

if TIFF_UNITTESTS

# gtest requires C++14 or later; the unit tests use C++20.
AM_CXXFLAGS = -std=gnu++20 $(TIFF_CXX_WARNINGS)
AM_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_builddir)/libtiff $(GTEST_CFLAGS)

# Shared helpers (in-memory TIFF, diagnostic capture) linked into every test.
check_LTLIBRARIES = libtifftestsupport.la
libtifftestsupport_la_SOURCES = tiff_test_support.cpp tiff_test_support.h \
	raw_tiff.cpp raw_tiff.h \
	tiff_image_compare.cpp tiff_image_compare.h
# Distributed test data, used by the image helpers.
libtifftestsupport_la_CPPFLAGS = $(AM_CPPFLAGS) \
	-DTIFFTEST_IMAGES_DIR='"$(abs_top_srcdir)/test/images"' \
	-DTIFFTEST_REFS_DIR='"$(abs_top_srcdir)/test/refs"'

check_PROGRAMS = unit_sanity unit_support unit_swab unit_hash_set unit_aux unit_dirread_internals unit_dirread \
	unit_getimage_internals unit_thunder_internals \
	unit_field_roundtrip \
	unit_public_sanity unit_raw_tiff unit_api_signatures unit_open unit_open_options unit_error \
	unit_get_set_field unit_field_info unit_custom_tags unit_query unit_size \
	unit_rational \
	unit_scanline_io unit_strip_io unit_tile_io unit_directory \
	unit_custom_directory unit_dirread_types unit_dirread_malformed \
	unit_dirread_striles unit_dirwrite_robustness \
	unit_rgba unit_getimage_formats unit_getimage_orientation \
	unit_getimage_robustness unit_color unit_codec unit_codec_dumpmode \
	unit_fillorder_mode \
	unit_codec_fax \
	unit_codec_jpeg \
	unit_codec_jpeg2000 \
	unit_codec_jxl \
	unit_codec_lerc unit_codec_luv \
	unit_codec_lzma unit_codec_lzw unit_codec_next unit_codec_packbits \
	unit_codec_pixarlog unit_codec_predict unit_codec_thunder \
	unit_codec_webp unit_codec_zip unit_codec_zstd unit_memory

# The JBIG suite interposes a jbig-kit symbol, so it only exists where
# the codec does.
if HAVE_JBIG
check_PROGRAMS += unit_codec_jbig
endif

# The C++ stream interface (TIFFStreamOpen) lives in the tiffxx library.
if HAVE_CXX
check_PROGRAMS += unit_stream
endif

# The tool subprocess suites drive the command-line tools as child
# processes, so they need the tools to be built.  They link nothing but
# the public library, so they are built into one program, unit_tools.
if TIFF_TOOLS
check_PROGRAMS += unit_tools unit_tools_common
# In-process tests of the tools which have been split into modules.
check_PROGRAMS += unit_tool_tiffsplit_internals
check_PROGRAMS += unit_tool_fax2tiff_internals
check_PROGRAMS += unit_tool_fax2ps_internals
check_PROGRAMS += unit_tool_tiff2ps_internals
check_PROGRAMS += unit_tool_tiffcrop_internals
check_PROGRAMS += unit_tool_pal2rgb_internals
check_PROGRAMS += unit_tool_ppm2tiff_internals
check_PROGRAMS += unit_tool_raw2tiff_internals
check_PROGRAMS += unit_tool_rgb2ycbcr_internals
check_PROGRAMS += unit_tool_thumbnail_internals
check_PROGRAMS += unit_tool_tiffmedian_internals
check_PROGRAMS += unit_tool_tiff2rgba_internals
check_PROGRAMS += unit_tool_tiffdither_internals
check_PROGRAMS += unit_tool_tiff2bw_internals
check_PROGRAMS += unit_tool_tiff2pdf_internals
check_PROGRAMS += unit_tool_tiffcmp_internals
check_PROGRAMS += unit_tool_tiffcp_internals
check_PROGRAMS += unit_tool_tiffdump_internals
check_PROGRAMS += unit_tool_tiffinfo_internals
check_PROGRAMS += unit_tool_tiffset_internals
endif

# The addtiffo and iptcutil suites drive contrib tools, which are only
# built with the contrib directory (built before test/ in the top-level
# SUBDIRS).
if TIFF_CONTRIB
check_PROGRAMS += unit_tool_addtiffo unit_tool_iptcutil
endif

unit_sanity_SOURCES = test_sanity.cpp
unit_sanity_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_support_SOURCES = test_support.cpp
unit_support_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_swab_SOURCES = test_swab.cpp
unit_swab_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_hash_set_SOURCES = test_hash_set.cpp
unit_hash_set_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_aux_SOURCES = test_aux.cpp
unit_aux_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_dirread_internals_SOURCES = test_dirread_internals.cpp
unit_dirread_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_getimage_internals_SOURCES = test_getimage_internals.cpp
unit_getimage_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_thunder_internals_SOURCES = test_thunder_internals.cpp
unit_thunder_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_dirread_SOURCES = test_dirread.cpp
unit_dirread_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_field_roundtrip_SOURCES = test_field_roundtrip.cpp
unit_field_roundtrip_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

# Black-box tests of the public API link the regular (shared) library.
unit_public_sanity_SOURCES = test_public_sanity.cpp
unit_public_sanity_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_raw_tiff_SOURCES = test_raw_tiff.cpp
unit_raw_tiff_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_rational_SOURCES = test_rational.cpp
unit_rational_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_api_signatures_SOURCES = test_api_signatures.cpp
unit_api_signatures_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_open_SOURCES = test_open.cpp
unit_open_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_open_options_SOURCES = test_open_options.cpp
unit_open_options_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_error_SOURCES = test_error.cpp
unit_error_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_get_set_field_SOURCES = test_get_set_field.cpp
unit_get_set_field_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_field_info_SOURCES = test_field_info.cpp
unit_field_info_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_custom_tags_SOURCES = test_custom_tags.cpp
unit_custom_tags_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_query_SOURCES = test_query.cpp
unit_query_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_size_SOURCES = test_size.cpp
unit_size_CPPFLAGS = $(AM_CPPFLAGS) \
	-DTIFFTEST_STRIP_SIZE_DEFAULT=$(TIFF_TEST_STRIP_SIZE_DEFAULT)
unit_size_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_scanline_io_SOURCES = test_scanline_io.cpp
unit_scanline_io_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_strip_io_SOURCES = test_strip_io.cpp
unit_strip_io_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_tile_io_SOURCES = test_tile_io.cpp
unit_tile_io_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_rgba_SOURCES = test_rgba.cpp
unit_rgba_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_getimage_formats_SOURCES = test_getimage_formats.cpp
unit_getimage_formats_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_getimage_orientation_SOURCES = test_getimage_orientation.cpp
unit_getimage_orientation_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_getimage_robustness_SOURCES = test_getimage_robustness.cpp
unit_getimage_robustness_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_directory_SOURCES = test_directory.cpp
unit_directory_CPPFLAGS = $(AM_CPPFLAGS) $(TIFF_TEST_DEFER_STRILE_LOAD_FLAG)
unit_directory_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_custom_directory_SOURCES = test_custom_directory.cpp
unit_custom_directory_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_dirread_types_SOURCES = test_dirread_types.cpp
unit_dirread_types_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_dirread_malformed_SOURCES = test_dirread_malformed.cpp
unit_dirread_malformed_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_dirread_striles_SOURCES = test_dirread_striles.cpp
unit_dirread_striles_CPPFLAGS = $(AM_CPPFLAGS) \
	-DTIFFTEST_STRIP_SIZE_DEFAULT=$(TIFF_TEST_STRIP_SIZE_DEFAULT)
unit_dirread_striles_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_dirwrite_robustness_SOURCES = test_dirwrite_robustness.cpp
unit_dirwrite_robustness_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_color_SOURCES = test_color.cpp
unit_color_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_SOURCES = test_codec.cpp
unit_codec_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_dumpmode_SOURCES = test_codec_dumpmode.cpp
unit_codec_dumpmode_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_fillorder_mode_SOURCES = test_fillorder_mode.cpp
unit_fillorder_mode_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_fax_SOURCES = test_codec_fax.cpp
unit_codec_fax_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_jbig_SOURCES = test_codec_jbig.cpp
unit_codec_jbig_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff_unit.la $(GTEST_LIBS)

unit_codec_jpeg2000_SOURCES = test_codec_jpeg2000.cpp
unit_codec_jpeg2000_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_jxl_SOURCES = test_codec_jxl.cpp
unit_codec_jxl_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_jpeg_SOURCES = test_codec_jpeg.cpp
unit_codec_jpeg_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)
# CPPFLAGS may name the directory of libjpeg's headers.  That of GoogleTest may
# hold another libjpeg, so its flags are in CXXFLAGS, which come after CPPFLAGS.
unit_codec_jpeg_CPPFLAGS = -I$(top_srcdir)/libtiff -I$(top_builddir)/libtiff
unit_codec_jpeg_CXXFLAGS = $(AM_CXXFLAGS) $(GTEST_CFLAGS)
if HAVE_JPEG
# One test compares with the allocation limit of the libjpeg in use, which
# configure adds to LIBS.
unit_codec_jpeg_CPPFLAGS += -DTIFFTEST_HAVE_LIBJPEG
# 12-bit JPEG: libjpeg-turbo >= 3.0 dual mode, or a separate libjpeg12
if HAVE_JPEGTURBO_DUAL_MODE_8_12
unit_codec_jpeg_CPPFLAGS += -DTIFFTEST_HAVE_JPEG12
else
if HAVE_JPEG12
unit_codec_jpeg_CPPFLAGS += -DTIFFTEST_HAVE_JPEG12
endif
endif
# 16-bit lossless JPEG: libjpeg-turbo >= 3.0
if HAVE_JPEGTURBO_LOSSLESS_16
unit_codec_jpeg_CPPFLAGS += -DTIFFTEST_HAVE_JPEG16
endif
# 13- to 15-bit data precision in 16-bit lossless JPEG: libjpeg-turbo >= 3.1
if HAVE_JPEGTURBO_LOSSLESS_16_ANY_PRECISION
unit_codec_jpeg_CPPFLAGS += -DTIFFTEST_HAVE_JPEG16_ANY_PRECISION
endif
endif

unit_codec_lerc_SOURCES = test_codec_lerc.cpp
unit_codec_lerc_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_luv_SOURCES = test_codec_luv.cpp
unit_codec_luv_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_lzma_SOURCES = test_codec_lzma.cpp
unit_codec_lzma_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_lzw_SOURCES = test_codec_lzw.cpp
unit_codec_lzw_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_next_SOURCES = test_codec_next.cpp
unit_codec_next_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_packbits_SOURCES = test_codec_packbits.cpp
unit_codec_packbits_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_pixarlog_SOURCES = test_codec_pixarlog.cpp
unit_codec_pixarlog_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_predict_SOURCES = test_codec_predict.cpp
unit_codec_predict_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_thunder_SOURCES = test_codec_thunder.cpp
unit_codec_thunder_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_webp_SOURCES = test_codec_webp.cpp
unit_codec_webp_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_zip_SOURCES = test_codec_zip.cpp
unit_codec_zip_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_codec_zstd_SOURCES = test_codec_zstd.cpp
unit_codec_zstd_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_memory_SOURCES = test_memory.cpp
unit_memory_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_stream_SOURCES = test_stream.cpp
unit_stream_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiffxx.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_tools_SOURCES = test_tool_tiffcp.cpp test_tool_tiffdump.cpp \
	test_tool_tiffinfo.cpp test_tool_tiffsplit.cpp test_tool_tiff2rgba.cpp \
	test_tool_tiff2bw.cpp test_tool_tiffcrop.cpp test_tool_tiff2ps.cpp \
	test_tool_tiff2pdf.cpp test_tool_ppm2tiff.cpp test_tool_fax2tiff.cpp \
	test_tool_tiffmedian.cpp test_tool_pal2rgb.cpp test_tool_tiffcmp.cpp \
	test_tool_tiffset.cpp test_tool_tiffdither.cpp test_tool_raw2tiff.cpp \
	test_tool_rgb2ycbcr.cpp test_tool_thumbnail.cpp test_tool_fax2ps.cpp \
	test_tool_runner.cpp test_tool_postscript.cpp \
	test_tool_samples.cpp \
	test_tool_tiff2pdf_cmyk.cpp test_tool_tiff2pdf_errors.cpp \
	test_tool_tiff2pdf_geometry.cpp test_tool_tiff2pdf_image.cpp \
	test_tool_tiff2pdf_jpeg_strips.cpp test_tool_tiff2pdf_jpeg_tiles.cpp \
	test_tool_tiff2pdf_options.cpp test_tool_tiff2pdf_structure.cpp \
	test_tool_tiff2pdf_ycbcr.cpp test_tool_tiff2pdf_ycbcr_jpeg.cpp \
	test_tool_tiffcrop_args.cpp test_tool_tiffcrop_edges.cpp \
	test_tool_tiffcrop_depths.cpp test_tool_tiffcrop_export.cpp \
	test_tool_tiffcrop_layouts.cpp \
	test_tool_tiffcrop_lists.cpp test_tool_tiffcrop_multi.cpp \
	test_tool_tiffcrop_options.cpp test_tool_tiffcrop_refused.cpp \
	test_tool_tiffcrop_sections.cpp test_tool_tiffcrop_selection.cpp \
	test_tool_tiffcrop_units.cpp test_tool_tiffcrop_wraps.cpp \
	test_tool_tiffcrop_transforms.cpp test_tool_tiffcrop_zones.cpp \
	test_tool_tiffcrop_dump.cpp test_tool_tiffcrop_orientations.cpp \
	test_tool_tiffcrop_read.cpp test_tool_tiffcrop_tags.cpp \
	test_tool_tiffcrop_write.cpp test_tool_tiffcrop_deep.cpp \
	test_tool_tiffcrop_failures.cpp test_tool_tiffcrop_large.cpp \
	test_tool_tiff2bw_args.cpp test_tool_tiff2bw_convert.cpp \
	test_tool_tiff2bw_output.cpp \
	test_tool_pal2rgb_args.cpp test_tool_pal2rgb_convert.cpp \
	test_tool_pal2rgb_output.cpp \
	test_tool_fax2tiff_args.cpp test_tool_fax2tiff_convert.cpp \
	test_tool_fax2tiff_damaged.cpp test_tool_fax2tiff_pages.cpp \
	test_tool_fax2tiff_tags.cpp \
	test_tool_fax2ps_args.cpp test_tool_fax2ps_convert.cpp \
	test_tool_fax2ps_pages.cpp test_tool_fax2ps_refused.cpp \
	test_tool_tiff2ps_args.cpp test_tool_tiff2ps_compression.cpp \
	test_tool_tiff2ps_data_refused.cpp test_tool_tiff2ps_dsc.cpp \
	test_tool_tiff2ps_layout.cpp test_tool_tiff2ps_level1.cpp \
	test_tool_tiff2ps_level2.cpp test_tool_tiff2ps_pages.cpp \
	test_tool_tiff2ps_palette.cpp test_tool_tiff2ps_reader.cpp \
	test_tool_tiff2ps_refused.cpp \
	test_tool_ppm2tiff_args.cpp test_tool_ppm2tiff_compression.cpp \
	test_tool_ppm2tiff_header.cpp test_tool_ppm2tiff_samples.cpp \
	test_tool_ppm2tiff_stdin.cpp \
	test_tool_raw2tiff_args.cpp test_tool_raw2tiff_compression.cpp \
	test_tool_raw2tiff_guess.cpp test_tool_raw2tiff_refused.cpp \
	test_tool_raw2tiff_samples.cpp test_tool_raw2tiff_tags.cpp \
	test_tool_rgb2ycbcr_args.cpp test_tool_rgb2ycbcr_convert.cpp \
	test_tool_rgb2ycbcr_refused.cpp test_tool_rgb2ycbcr_tags.cpp \
	test_tool_thumbnail_args.cpp test_tool_thumbnail_copy.cpp \
	test_tool_thumbnail_refused.cpp test_tool_thumbnail_scale.cpp \
	test_tool_thumbnail_tags.cpp \
	test_tool_tiff2rgba_args.cpp test_tool_tiff2rgba_errors.cpp \
	test_tool_tiff2rgba_layout.cpp test_tool_tiff2rgba_output.cpp \
	test_tool_tiff2rgba_paths.cpp \
	test_tool_tiffcmp_args.cpp test_tool_tiffcmp_data.cpp \
	test_tool_tiffcmp_directories.cpp test_tool_tiffcmp_tags.cpp \
	test_tool_tiffcp_codecs.cpp test_tool_tiffcp_convert.cpp \
	test_tool_tiffcp_errors.cpp test_tool_tiffcp_exif.cpp \
	test_tool_tiffcp_images.cpp test_tool_tiffcp_options.cpp \
	test_tool_tiffcp_routines.cpp test_tool_tiffcp_separate.cpp \
	test_tool_tiffcp_tags.cpp \
	test_tool_tiffdither_args.cpp test_tool_tiffdither_dither.cpp \
	test_tool_tiffdither_input.cpp test_tool_tiffdither_output.cpp \
	test_tool_tiffdump_args.cpp test_tool_tiffdump_directories.cpp \
	test_tool_tiffdump_header.cpp test_tool_tiffdump_types.cpp \
	test_tool_tiffinfo_args.cpp test_tool_tiffinfo_data.cpp \
	test_tool_tiffinfo_directories.cpp test_tool_tiffinfo_errors.cpp \
	test_tool_tiffinfo_options.cpp \
	test_tool_tiffmedian_args.cpp test_tool_tiffmedian_quantize.cpp \
	test_tool_tiffmedian_refused.cpp test_tool_tiffmedian_tags.cpp \
	test_tool_tiffset_args.cpp test_tool_tiffset_inputs.cpp \
	test_tool_tiffset_types.cpp \
	tool_cli.h tool_codecs.h tool_runner.h tool_test_images.h \
	tool_tiff2pdf.h tool_tiff2pdf_jpeg.h tool_tiffcp.h tool_tiffcp_image.h \
	tool_tiffdump.h tiffdump_format.h tool_tiffinfo.h tiffinfo_images.h \
	tool_tiffset.h tool_tiffcmp.h tiffcmp_inputs.h tool_inputs.h \
	tool_tiff2bw.h tool_converter_inputs.h \
	tool_converter_outputs.h tool_converter_readback.h tool_converter_tags.h \
	tool_pal2rgb.h \
	tool_sanitizers.h rgb2ycbcr_inputs.h tool_tiff2rgba.h tool_tiffdither.h tiffdither_inputs.h \
	tool_rgb2ycbcr.h tool_thumbnail.h thumbnail_inputs.h tool_tiffmedian.h \
	tiffmedian_inputs.h tool_ppm2tiff.h ppm2tiff_inputs.h \
	tool_raw2tiff.h raw2tiff_inputs.h tool_fax2tiff.h fax2tiff_inputs.h \
	tool_postscript.h tool_bits.h tool_unreadable_input.h \
	tool_fax2ps.h fax2ps_inputs.h \
	tool_fax2ps_reader.h tool_tiff2ps.h tiff2ps_inputs.h tiff2ps_steps.h \
	tool_samples.h tool_scratch_file.h tool_tiffcrop.h tiffcrop_inputs.h
# tiffgt is only built with OpenGL and GLUT; its suite tests the argument
# checks that run before the viewer needs a display.
if HAVE_OPENGL
unit_tools_SOURCES += test_tool_tiffgt.cpp
endif
# The tools which have been split into modules are built in a directory
# each: <tool>=<directory>, separated by '|' (see tool_runner.h).
split_tool_dirs = \
	fax2ps=$(abs_top_builddir)/tools/fax2ps | \
	fax2tiff=$(abs_top_builddir)/tools/fax2tiff | \
	pal2rgb=$(abs_top_builddir)/tools/pal2rgb | \
	ppm2tiff=$(abs_top_builddir)/tools/ppm2tiff | \
	raw2tiff=$(abs_top_builddir)/tools/raw2tiff | \
	rgb2ycbcr=$(abs_top_builddir)/tools/rgb2ycbcr | \
	thumbnail=$(abs_top_builddir)/tools/thumbnail | \
	tiff2bw=$(abs_top_builddir)/tools/tiff2bw | \
	tiff2pdf=$(abs_top_builddir)/tools/tiff2pdf | \
	tiff2ps=$(abs_top_builddir)/tools/tiff2ps | \
	tiff2rgba=$(abs_top_builddir)/tools/tiff2rgba | \
	tiffcmp=$(abs_top_builddir)/tools/tiffcmp | \
	tiffcp=$(abs_top_builddir)/tools/tiffcp | \
	tiffcrop=$(abs_top_builddir)/tools/tiffcrop | \
	tiffdither=$(abs_top_builddir)/tools/tiffdither | \
	tiffdump=$(abs_top_builddir)/tools/tiffdump | \
	tiffinfo=$(abs_top_builddir)/tools/tiffinfo | \
	tiffmedian=$(abs_top_builddir)/tools/tiffmedian | \
	tiffset=$(abs_top_builddir)/tools/tiffset | \
	tiffsplit=$(abs_top_builddir)/tools/tiffsplit
unit_tools_CPPFLAGS = $(AM_CPPFLAGS) \
	-DTIFFTEST_TOOLS_DIR='"$(abs_top_builddir)/tools"' \
	-DTIFFTEST_SPLIT_TOOL_DIRS='"$(split_tool_dirs)"'
# 16-bit lossless JPEG: libjpeg-turbo >= 3.0
if HAVE_JPEGTURBO_LOSSLESS_16
unit_tools_CPPFLAGS += -DTIFFTEST_HAVE_JPEG16
endif
unit_tools_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

# The number parsing and other functions shared by the tools.
unit_tools_common_SOURCES = test_tools_common.cpp tools_common.c
unit_tools_common_CPPFLAGS = $(AM_CPPFLAGS) -I$(top_srcdir)/tools
unit_tools_common_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

# The in-process tests of a tool which has been split into modules link its
# convenience library libtool_<tool>.la (tools/<tool>/, built before test/ in the
# top-level SUBDIRS).  Each tool has a program of its own, which links only
# that tool's library.
# The test of the reset of the tool's variables reads its sources.
unit_tool_ppm2tiff_internals_SOURCES = \
	test_tool_ppm2tiff_internals.cpp \
	test_tool_ppm2tiff_internals_header.cpp \
	test_tool_ppm2tiff_internals_pack.cpp \
	ppm2tiff_internals.h \
	ppm2tiff_inputs.h \
	tiff_image_compare.h \
	tool_scratch_file.h \
	tool_state_scan.h
unit_tool_ppm2tiff_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/ppm2tiff \
	-DTIFFTEST_PPM2TIFF_SOURCE_DIR='"$(abs_top_srcdir)/tools/ppm2tiff"'
unit_tool_ppm2tiff_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/ppm2tiff/libtool_ppm2tiff.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_raw2tiff_internals_SOURCES = \
	test_tool_raw2tiff_internals.cpp \
	test_tool_raw2tiff_internals_guess.cpp \
	test_tool_raw2tiff_internals_swab.cpp \
	tool_allocation_refusal.cpp \
	tool_allocation_refusal.h \
	raw2tiff_internals.h \
	raw2tiff_inputs.h \
	tool_scratch_file.h \
	tool_bits.h \
	tool_state_scan.h
unit_tool_raw2tiff_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/raw2tiff \
	-DTIFFTEST_RAW2TIFF_SOURCE_DIR='"$(abs_top_srcdir)/tools/raw2tiff"'
unit_tool_raw2tiff_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/raw2tiff/libtool_raw2tiff.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_fax2tiff_internals_SOURCES = \
	test_tool_fax2tiff_internals.cpp \
	test_tool_fax2tiff_internals_copy.cpp \
	tool_allocation_refusal.cpp \
	tool_allocation_refusal.h \
	fax2tiff_internals.h \
	fax2tiff_inputs.h \
	tool_codecs.h \
	tool_scratch_file.h \
	tool_bits.h \
	tool_unreadable_input.h \
	tool_state_scan.h
unit_tool_fax2tiff_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/fax2tiff \
	-DTIFFTEST_FAX2TIFF_SOURCE_DIR='"$(abs_top_srcdir)/tools/fax2tiff"'
unit_tool_fax2tiff_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/fax2tiff/libtool_fax2tiff.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_fax2ps_internals_SOURCES = \
	test_tool_fax2ps_internals.cpp \
	test_tool_fax2ps_internals_runs.cpp \
	test_tool_fax2ps_internals_select.cpp \
	fax2ps_internals.h \
	fax2ps_inputs.h \
	fax2tiff_inputs.h \
	tool_bits.h \
	tool_fax2ps_reader.h \
	tool_memory_input.h \
	tool_inputs.h \
	tool_postscript.h \
	tool_state_scan.h
unit_tool_fax2ps_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/fax2ps \
	-DTIFFTEST_FAX2PS_SOURCE_DIR='"$(abs_top_srcdir)/tools/fax2ps"'
unit_tool_fax2ps_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/fax2ps/libtool_fax2ps.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiffcrop_internals_SOURCES = \
	test_tool_tiffcrop_internals.cpp \
	test_tool_tiffcrop_internals_combine.cpp \
	test_tool_tiffcrop_internals_dump.cpp \
	test_tool_tiffcrop_internals_extract.cpp \
	test_tool_tiffcrop_internals_geometry.cpp \
	test_tool_tiffcrop_internals_mirror.cpp \
	test_tool_tiffcrop_internals_options.cpp \
	test_tool_tiffcrop_internals_read.cpp \
	test_tool_tiffcrop_internals_regions.cpp \
	test_tool_tiffcrop_internals_rotate.cpp \
	test_tool_tiffcrop_internals_write.cpp \
	tiffcrop_internals.h \
	tool_allocation_refusal.cpp \
	tool_allocation_refusal.h \
	raw_tiff.h \
	tool_bits.h \
	tool_converter_inputs.h \
	tool_converter_readback.h \
	tool_inputs.h \
	tool_memory_input.h \
	tool_samples.h \
	tool_sanitizers.h \
	tool_scratch_file.h \
	tool_state_scan.h
unit_tool_tiffcrop_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiffcrop \
	-DTIFFTEST_TIFFCROP_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiffcrop"'
unit_tool_tiffcrop_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiffcrop/libtool_tiffcrop.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiff2ps_internals_SOURCES = \
	test_tool_tiff2ps_internals.cpp \
	test_tool_tiff2ps_internals_ascii85.cpp \
	test_tool_tiff2ps_internals_dsc.cpp \
	test_tool_tiff2ps_internals_failure.cpp \
	test_tool_tiff2ps_internals_layout.cpp \
	test_tool_tiff2ps_internals_level1.cpp \
	test_tool_tiff2ps_internals_level2.cpp \
	tool_allocation_refusal.cpp \
	tool_allocation_refusal.h \
	tiff2ps_internals.h \
	tiff2ps_inputs.h \
	tiff2ps_steps.h \
	raw_tiff.h \
	tool_inputs.h \
	tool_memory_input.h \
	tool_postscript.h \
	tool_scratch_file.h \
	tool_state_scan.h
unit_tool_tiff2ps_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiff2ps \
	-DTIFFTEST_TIFF2PS_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiff2ps"'
unit_tool_tiff2ps_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiff2ps/libtool_tiff2ps.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

unit_tool_tiffsplit_internals_SOURCES = \
	test_tool_tiffsplit_internals.cpp \
	tool_codecs.h
unit_tool_tiffsplit_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiffsplit
unit_tool_tiffsplit_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiffsplit/libtool_tiffsplit.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiff2rgba_internals_SOURCES = \
	test_tool_tiff2rgba_internals.cpp \
	test_tool_tiff2rgba_internals_blocks.cpp \
	test_tool_tiff2rgba_internals_convert.cpp \
	test_tool_tiff2rgba_internals_whole.cpp \
	tiff2rgba_internals.h \
	tool_sanitizers.h \
	tool_converter_internals.h \
	tool_memory_input.h \
	tool_converter_inputs.h \
	tool_converter_readback.h \
	tool_inputs.h \
	raw_tiff.h \
	tool_state_scan.h \
	tool_codecs.h
unit_tool_tiff2rgba_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiff2rgba \
	-DTIFFTEST_TIFF2RGBA_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiff2rgba"'
unit_tool_tiff2rgba_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiff2rgba/libtool_tiff2rgba.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiffdither_internals_SOURCES = \
	test_tool_tiffdither_internals.cpp \
	test_tool_tiffdither_internals_dither.cpp \
	tiffdither_internals.h \
	tiffdither_inputs.h \
	tool_converter_internals.h \
	tool_memory_input.h \
	tool_converter_inputs.h \
	tool_converter_readback.h \
	tool_inputs.h \
	raw_tiff.h \
	tool_state_scan.h
unit_tool_tiffdither_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiffdither \
	-DTIFFTEST_TIFFDITHER_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiffdither"'
unit_tool_tiffdither_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiffdither/libtool_tiffdither.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiffmedian_internals_SOURCES = \
	test_tool_tiffmedian_internals.cpp \
	test_tool_tiffmedian_internals_boxes.cpp \
	test_tool_tiffmedian_internals_colormap.cpp \
	test_tool_tiffmedian_internals_quant.cpp \
	tiffmedian_internals.h \
	tiffmedian_inputs.h \
	tool_allocation_refusal.cpp \
	tool_allocation_refusal.h \
	tool_converter_internals.h \
	tool_memory_input.h \
	tool_converter_inputs.h \
	tool_converter_readback.h \
	tool_inputs.h \
	raw_tiff.h \
	tool_state_scan.h
unit_tool_tiffmedian_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiffmedian \
	-DTIFFTEST_TIFFMEDIAN_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiffmedian"'
unit_tool_tiffmedian_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiffmedian/libtool_tiffmedian.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_thumbnail_internals_SOURCES = \
	test_tool_thumbnail_internals.cpp \
	test_tool_thumbnail_internals_copy.cpp \
	test_tool_thumbnail_internals_generate.cpp \
	test_tool_thumbnail_internals_scale.cpp \
	test_tool_thumbnail_internals_tags.cpp \
	thumbnail_internals.h \
	thumbnail_inputs.h \
	tool_allocation_refusal.cpp \
	tool_allocation_refusal.h \
	tool_codecs.h \
	tool_converter_internals.h \
	tool_memory_input.h \
	tool_converter_inputs.h \
	tool_converter_readback.h \
	tool_converter_tags.h \
	tool_inputs.h \
	raw_tiff.h \
	tool_state_scan.h
unit_tool_thumbnail_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/thumbnail \
	-DTIFFTEST_THUMBNAIL_SOURCE_DIR='"$(abs_top_srcdir)/tools/thumbnail"'
unit_tool_thumbnail_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/thumbnail/libtool_thumbnail.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_rgb2ycbcr_internals_SOURCES = \
	test_tool_rgb2ycbcr_internals.cpp \
	test_tool_rgb2ycbcr_internals_convert.cpp \
	test_tool_rgb2ycbcr_internals_luma.cpp \
	test_tool_rgb2ycbcr_internals_raster.cpp \
	rgb2ycbcr_internals.h \
	rgb2ycbcr_inputs.h \
	tool_allocation_refusal.cpp \
	tool_allocation_refusal.h \
	tool_codecs.h \
	tool_converter_internals.h \
	tool_memory_input.h \
	tool_converter_inputs.h \
	tool_converter_readback.h \
	tool_inputs.h \
	raw_tiff.h \
	tool_state_scan.h
unit_tool_rgb2ycbcr_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/rgb2ycbcr \
	-DTIFFTEST_RGB2YCBCR_SOURCE_DIR='"$(abs_top_srcdir)/tools/rgb2ycbcr"'
unit_tool_rgb2ycbcr_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/rgb2ycbcr/libtool_rgb2ycbcr.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_pal2rgb_internals_SOURCES = \
	test_tool_pal2rgb_internals.cpp \
	test_tool_pal2rgb_internals_cmap.cpp \
	test_tool_pal2rgb_internals_tags.cpp \
	pal2rgb_internals.h \
	tool_converter_internals.h \
	tool_memory_input.h \
	tool_converter_inputs.h \
	tool_converter_readback.h \
	tool_converter_tags.h \
	tool_inputs.h \
	raw_tiff.h \
	tool_state_scan.h \
	tool_codecs.h
unit_tool_pal2rgb_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/pal2rgb \
	-DTIFFTEST_PAL2RGB_SOURCE_DIR='"$(abs_top_srcdir)/tools/pal2rgb"'
unit_tool_pal2rgb_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/pal2rgb/libtool_pal2rgb.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiff2bw_internals_SOURCES = \
	test_tool_tiff2bw_internals.cpp \
	test_tool_tiff2bw_internals_convert.cpp \
	test_tool_tiff2bw_internals_tags.cpp \
	tiff2bw_internals.h \
	tool_converter_internals.h \
	tool_memory_input.h \
	tool_converter_inputs.h \
	tool_converter_readback.h \
	tool_converter_tags.h \
	tool_inputs.h \
	raw_tiff.h \
	tool_state_scan.h
unit_tool_tiff2bw_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiff2bw \
	-DTIFFTEST_TIFF2BW_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiff2bw"'
unit_tool_tiff2bw_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiff2bw/libtool_tiff2bw.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

unit_tool_tiff2pdf_internals_SOURCES = \
	test_tool_tiff2pdf_internals.cpp \
	test_tool_tiff2pdf_internals_jpeg.cpp \
	test_tool_tiff2pdf_internals_page.cpp \
	test_tool_tiff2pdf_internals_pdf.cpp \
	test_tool_tiff2pdf_internals_read.cpp \
	test_tool_tiff2pdf_internals_image.cpp \
	test_tool_tiff2pdf_internals_failure.cpp \
	tiff2pdf_internals.h \
	tool_allocation_refusal.cpp \
	tool_allocation_refusal.h
unit_tool_tiff2pdf_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiff2pdf
unit_tool_tiff2pdf_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiff2pdf/libtool_tiff2pdf.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiffcmp_internals_SOURCES = \
	test_tool_tiffcmp_internals.cpp \
	test_tool_tiffcmp_internals_diff.cpp \
	test_tool_tiffcmp_internals_compare.cpp \
	tiffcmp_internals.h \
	tiffcmp_inputs.h \
	tool_memory_input.h \
	tool_inputs.h \
	raw_tiff.h \
	tool_state_scan.h \
	tool_codecs.h
unit_tool_tiffcmp_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiffcmp \
	-DTIFFTEST_TIFFCMP_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiffcmp"'
unit_tool_tiffcmp_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiffcmp/libtool_tiffcmp.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiffcp_internals_SOURCES = \
	test_tool_tiffcp_internals.cpp \
	test_tool_tiffcp_internals_input.cpp \
	test_tool_tiffcp_internals_copy.cpp \
	test_tool_tiffcp_internals_buffer.cpp \
	test_tool_tiffcp_internals_directory.cpp \
	test_tool_tiffcp_internals_tags.cpp \
	test_tool_tiffcp_internals_exif.cpp \
	tiffcp_internals.h \
	tool_scratch_file.h \
	tool_state_scan.h \
	tool_codecs.h
unit_tool_tiffcp_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiffcp \
	-DTIFFTEST_TIFFCP_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiffcp"'
unit_tool_tiffcp_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiffcp/libtool_tiffcp.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiffdump_internals_SOURCES = \
	test_tool_tiffdump_internals.cpp \
	test_tool_tiffdump_internals_print.cpp \
	test_tool_tiffdump_internals_dump.cpp \
	tiffdump_internals.h \
	tiffdump_format.h \
	tool_state_scan.h
unit_tool_tiffdump_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiffdump \
	-DTIFFTEST_TIFFDUMP_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiffdump"'
unit_tool_tiffdump_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiffdump/libtool_tiffdump.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiffinfo_internals_SOURCES = \
	test_tool_tiffinfo_internals.cpp \
	test_tool_tiffinfo_internals_data.cpp \
	test_tool_tiffinfo_internals_rawdata.cpp \
	test_tool_tiffinfo_internals_info.cpp \
	tiffinfo_internals.h \
	tiffinfo_images.h \
	raw_tiff.h \
	tool_state_scan.h
unit_tool_tiffinfo_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiffinfo \
	-DTIFFTEST_TIFFINFO_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiffinfo"'
unit_tool_tiffinfo_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiffinfo/libtool_tiffinfo.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

# The test of the reset of the tool's variables reads its sources.
unit_tool_tiffset_internals_SOURCES = \
	test_tool_tiffset_internals.cpp \
	test_tool_tiffset_internals_value.cpp \
	test_tool_tiffset_internals_curve.cpp \
	tiffset_internals.h \
	tool_state_scan.h
unit_tool_tiffset_internals_CPPFLAGS = $(AM_CPPFLAGS) \
	-I$(top_srcdir)/tools -I$(top_srcdir)/tools/tiffset \
	-DTIFFTEST_TIFFSET_SOURCE_DIR='"$(abs_top_srcdir)/tools/tiffset"'
unit_tool_tiffset_internals_LDADD = libtifftestsupport.la \
	$(top_builddir)/tools/tiffset/libtool_tiffset.la \
	$(top_builddir)/libtiff/libtiff.la $(top_builddir)/port/libport.la \
	$(GTEST_LIBS)

unit_tool_addtiffo_SOURCES = test_tool_addtiffo.cpp tool_runner.h
unit_tool_addtiffo_CPPFLAGS = $(AM_CPPFLAGS) \
	-DTIFFTEST_TOOLS_DIR='"$(abs_top_builddir)/contrib/addtiffo"'
unit_tool_addtiffo_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

unit_tool_iptcutil_SOURCES = test_tool_iptcutil.cpp tool_runner.h
unit_tool_iptcutil_CPPFLAGS = $(AM_CPPFLAGS) \
	-DTIFFTEST_TOOLS_DIR='"$(abs_top_builddir)/contrib/iptcutil"'
unit_tool_iptcutil_LDADD = libtifftestsupport.la \
	$(top_builddir)/libtiff/libtiff.la $(GTEST_LIBS)

# Check that every symbol in the linker map has a pin in
# test_api_signatures.cpp.  The wrapper is generated so that the test runs
# from the build directory with paths into the source directory.
check_SCRIPTS = unit_api_pin_completeness
CLEANFILES = unit_api_pin_completeness

unit_api_pin_completeness: Makefile
	$(AM_V_GEN)echo '#!/bin/sh' > $@-t && \
	echo 'exec $(SHELL) "$(abs_srcdir)/check_api_pins.sh" "$(abs_top_srcdir)/libtiff/libtiff.map" "$(abs_srcdir)/test_api_signatures.cpp"' >> $@-t && \
	chmod +x $@-t && mv $@-t $@

# The tiffcp suite drives the thumbnail tool and the rgb2ycbcr suite
# drives rgb2ycbcr; both are EXTRA_PROGRAMS members, of tools/thumbnail/ and
# of tools/rgb2ycbcr/, that only their own "make check" reaches, so build
# them from here too.
# check_SCRIPTS is made before check-TESTS runs (check-local is not); the
# phony target is never up to date, which keeps the recursive make
# current when tools/ sources change.
if TIFF_TOOLS
check_SCRIPTS += tools-extra
.PHONY: tools-extra
tools-extra:
	$(MAKE) -C $(top_builddir)/tools libtool_common.la
	$(MAKE) -C $(top_builddir)/tools/thumbnail thumbnail$(EXEEXT)
	$(MAKE) -C $(top_builddir)/tools/rgb2ycbcr rgb2ycbcr$(EXEEXT)
endif

TESTS = $(check_PROGRAMS) unit_api_pin_completeness

endif
