# CMake build for the libtiff unit tests (Google Test)
#
# Each test_<name>.cpp is built into the unit_<name> executable, linked
# against tiff_unit (a static archive exposing the library internals), or,
# for black-box tests of the public API, against the regular tiff library.

# Warnings for the unit tests: the C++ equivalents of the warning options
# (see cmake/CompilerChecks.cmake).
tiff_cxx_warning_flags(tiff_unit_warnings)

# tiff_test_support provides the shared helpers (in-memory TIFF, diagnostic
# capture, diagnostic checks) used by all the unit tests.  It uses only the
# public API and takes just the libtiff and Google Test headers: each test
# executable links either tiff_unit or tiff to provide the library, so that
# black-box tests do not pull in the internals archive.
# The Google Test headers (but not the library: every test executable
# links GTest::gtest through GTest::gtest_main, which resolves the support
# code's references at final link, and listing the library twice draws a
# duplicate-library warning from the Apple linker).
add_library(tiff_test_support STATIC tiff_test_support.cpp raw_tiff.cpp
            tiff_image_compare.cpp)
# Distributed test data, used by the image helpers (tiff_image_compare.cpp)
# only, so the definitions stay private to the support library.
target_compile_definitions(tiff_test_support PRIVATE
    TIFFTEST_IMAGES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../images"
    TIFFTEST_REFS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../refs")
target_include_directories(tiff_test_support PUBLIC
                           ${CMAKE_CURRENT_SOURCE_DIR}
                           $<TARGET_PROPERTY:tiff,INTERFACE_INCLUDE_DIRECTORIES>)
# As system headers, as for targets linking GTest::gtest directly, so that
# warnings in the Google Test headers (for example, from newer Clang
# releases) are not reported against the tests.
target_include_directories(tiff_test_support SYSTEM PUBLIC
                           $<TARGET_PROPERTY:GTest::gtest,INTERFACE_INCLUDE_DIRECTORIES>)
# Carry GTest's usage definitions too: when gtest is a shared library (the
# vcpkg default on Windows), code using it must see
# GTEST_LINKED_AS_SHARED_LIBRARY so that its symbols are dllimport;
# without it the support objects define them locally and the final link
# fails with duplicate symbols (LNK2005).
target_compile_definitions(tiff_test_support PRIVATE
                           $<TARGET_PROPERTY:GTest::gtest,INTERFACE_COMPILE_DEFINITIONS>)
target_compile_features(tiff_test_support PUBLIC cxx_std_20)
target_compile_options(tiff_test_support PRIVATE ${tiff_unit_warnings})
set_target_properties(tiff_test_support PROPERTIES
                      CXX_STANDARD 20
                      CXX_STANDARD_REQUIRED ON
                      UNITY_BUILD OFF)

# The black-box test executables, and the tools the tool suites spawn as
# child processes, load the just-built tiff DLL on Windows and Cygwin;
# prepend its directory to the PATH of each such test (the retired
# TiffTest.cmake wrapper used to do this for the old harness).  The
# white-box tests link the static tiff_unit archive and need no help.
if(WIN32)
  string(REPLACE ";" "\\;" tiff_test_path_rest "$ENV{PATH}")
  set(tiff_test_path_env
      "PATH=$<TARGET_FILE_DIR:tiff>\\;${tiff_test_path_rest}")
elseif(CYGWIN)
  set(tiff_test_path_env "PATH=$<TARGET_FILE_DIR:tiff>:$ENV{PATH}")
endif()

# windows.h is to define no min or max macro, whichever header of a test
# includes it first: the tests use std::min and std::max.
if(WIN32)
  add_compile_definitions(NOMINMAX)
endif()

# tiff_unit_test(<name>) builds unit_<name> from test_<name>.cpp and
# registers it with CTest under the "unit" label.
function(tiff_unit_test name)
  add_executable(unit_${name} test_${name}.cpp)
  # GTest::gtest_main carries GTest::gtest in its interface; listing both
  # would put libgtest.a on the link line twice, which the Apple linker
  # warns about.
  target_link_libraries(unit_${name} PRIVATE
                        tiff_test_support tiff_unit tiff_port GTest::gtest_main)
  target_compile_features(unit_${name} PRIVATE cxx_std_20)
  target_compile_options(unit_${name} PRIVATE ${tiff_unit_warnings})
  set_target_properties(unit_${name} PROPERTIES
                        CXX_STANDARD 20
                        CXX_STANDARD_REQUIRED ON
                        UNITY_BUILD OFF)
  add_test(NAME unit_${name} COMMAND unit_${name})
  set_tests_properties(unit_${name} PROPERTIES LABELS unit)
endfunction()

# tiff_public_test(<name>) builds unit_<name> from test_<name>.cpp as a
# black-box test: it links the regular tiff library rather than tiff_unit,
# so only the public API is available.  Registered under the "unit" label.
function(tiff_public_test name)
  add_executable(unit_${name} test_${name}.cpp)
  # As above: GTest::gtest comes through GTest::gtest_main.
  target_link_libraries(unit_${name} PRIVATE
                        tiff_test_support tiff GTest::gtest_main)
  target_compile_features(unit_${name} PRIVATE cxx_std_20)
  target_compile_options(unit_${name} PRIVATE ${tiff_unit_warnings})
  set_target_properties(unit_${name} PROPERTIES
                        CXX_STANDARD 20
                        CXX_STANDARD_REQUIRED ON
                        UNITY_BUILD OFF)
  add_test(NAME unit_${name} COMMAND unit_${name})
  set_tests_properties(unit_${name} PROPERTIES LABELS unit)
  if(tiff_test_path_env)
    set_property(TEST unit_${name} APPEND PROPERTY ENVIRONMENT
                 "${tiff_test_path_env}")
  endif()
endfunction()

tiff_unit_test(sanity)
tiff_unit_test(support)
tiff_unit_test(swab)
tiff_unit_test(hash_set)
tiff_unit_test(aux)
tiff_unit_test(dirread_internals)
tiff_unit_test(getimage_internals)
tiff_unit_test(thunder_internals)
tiff_unit_test(dirread)
tiff_unit_test(field_roundtrip)

tiff_public_test(public_sanity)
tiff_public_test(raw_tiff)
tiff_public_test(api_signatures)
tiff_public_test(open)
tiff_public_test(open_options)
tiff_public_test(error)
tiff_public_test(get_set_field)
tiff_public_test(field_info)
tiff_public_test(custom_tags)
tiff_public_test(query)
tiff_public_test(size)
tiff_public_test(rational)
# The library's default strip size is configurable (TIFF_DEFAULT_STRIP_SIZE);
# tell the test the configured value.  When strip chopping is disabled the
# variable is unset and the test falls back to the library's own 8192.
if(STRIP_SIZE_DEFAULT)
  target_compile_definitions(unit_size PRIVATE
                             TIFFTEST_STRIP_SIZE_DEFAULT=${STRIP_SIZE_DEFAULT})
endif()
tiff_public_test(scanline_io)
tiff_public_test(strip_io)
tiff_public_test(tile_io)
tiff_public_test(directory)
# With defer-strile-load the strile arrays of every open are validated on
# first access rather than at open; tell the test which to expect.
if(DEFER_STRILE_LOAD)
  target_compile_definitions(unit_directory PRIVATE TIFFTEST_DEFER_STRILE_LOAD)
endif()
tiff_public_test(custom_directory)
tiff_public_test(dirread_types)
tiff_public_test(dirread_malformed)
tiff_public_test(dirread_striles)
# The strip chopping tests size their images from the configured strip size.
if(STRIP_SIZE_DEFAULT)
  target_compile_definitions(unit_dirread_striles PRIVATE
                             TIFFTEST_STRIP_SIZE_DEFAULT=${STRIP_SIZE_DEFAULT})
endif()
tiff_public_test(dirwrite_robustness)
tiff_public_test(rgba)
tiff_public_test(getimage_formats)
tiff_public_test(getimage_orientation)
tiff_public_test(getimage_robustness)
tiff_public_test(color)
tiff_public_test(codec)
tiff_public_test(codec_dumpmode)
tiff_public_test(fillorder_mode)
tiff_public_test(codec_fax)
tiff_public_test(codec_jpeg2000)
tiff_public_test(codec_jxl)
tiff_public_test(codec_jpeg)
if(JPEG_SUPPORT)
  # One test compares with the allocation limit of the libjpeg in use.
  target_compile_definitions(unit_codec_jpeg PRIVATE TIFFTEST_HAVE_LIBJPEG)
  target_link_libraries(unit_codec_jpeg PRIVATE JPEG::JPEG)
  # Before those of GoogleTest, whose directory may hold another libjpeg.
  target_include_directories(unit_codec_jpeg SYSTEM PRIVATE
    $<TARGET_PROPERTY:JPEG::JPEG,INTERFACE_INCLUDE_DIRECTORIES>)
endif()
# 12-bit JPEG: libjpeg-turbo >= 3.0 dual mode, or a separate libjpeg12
if(HAVE_JPEGTURBO_DUAL_MODE_8_12 OR JPEG_DUAL_MODE_8_12)
  target_compile_definitions(unit_codec_jpeg PRIVATE TIFFTEST_HAVE_JPEG12)
endif()
# 16-bit lossless JPEG: libjpeg-turbo >= 3.0
if(HAVE_JPEGTURBO_LOSSLESS_16)
  target_compile_definitions(unit_codec_jpeg PRIVATE TIFFTEST_HAVE_JPEG16)
endif()
# 13- to 15-bit data precision in 16-bit lossless JPEG: libjpeg-turbo >= 3.1
if(HAVE_JPEGTURBO_LOSSLESS_16_ANY_PRECISION)
  target_compile_definitions(unit_codec_jpeg PRIVATE
    TIFFTEST_HAVE_JPEG16_ANY_PRECISION)
endif()
tiff_public_test(codec_lerc)
if(LERC_SUPPORT)
  # Some tests depend on the liblerc API version libtiff was built with.
  target_include_directories(unit_codec_lerc PRIVATE
    $<TARGET_PROPERTY:LERC::LERC,INTERFACE_INCLUDE_DIRECTORIES>)
endif()
if(JBIG_SUPPORT)
  tiff_unit_test(codec_jbig)
  # The TIFF-FX tests encode their data with jbig-kit directly.
  target_link_libraries(unit_codec_jbig PRIVATE JBIG::JBIG)
endif()
tiff_public_test(codec_luv)
tiff_public_test(codec_lzma)
tiff_public_test(codec_lzw)
tiff_public_test(codec_next)
tiff_public_test(codec_packbits)
tiff_public_test(codec_pixarlog)
tiff_public_test(codec_predict)
tiff_public_test(codec_thunder)
tiff_public_test(codec_webp)
tiff_public_test(codec_zip)
tiff_public_test(codec_zstd)
tiff_public_test(memory)
# The C++ stream interface (TIFFStreamOpen) lives in the tiffxx library.
if(CXX_SUPPORT)
  tiff_public_test(stream)
  target_link_libraries(unit_stream PRIVATE tiffxx)
endif()

# tiff_tool_internals_test(<tool> [<source>...]) builds
# unit_tool_<tool>_internals from test_tool_<tool>_internals.cpp and any
# further sources given, for the in-process tests of a tool which has been
# split into modules: it links the library tool_<tool> (see
# tools/<tool>/CMakeLists.txt).  Each tool has a program of its own, which
# links only that tool's library.  Registered under the "unit" label.
function(tiff_tool_internals_test tool)
  set(name unit_tool_${tool}_internals)
  add_executable(${name} test_tool_${tool}_internals.cpp ${ARGN})
  # As above: GTest::gtest comes through GTest::gtest_main.
  target_link_libraries(${name} PRIVATE
                        tool_${tool} tiff_test_support tiff tiff_port
                        GTest::gtest_main)
  target_compile_features(${name} PRIVATE cxx_std_20)
  target_compile_options(${name} PRIVATE ${tiff_unit_warnings})
  set_target_properties(${name} PROPERTIES
                        CXX_STANDARD 20
                        CXX_STANDARD_REQUIRED ON
                        UNITY_BUILD OFF)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES LABELS unit)
  if(tiff_test_path_env)
    set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT
                 "${tiff_test_path_env}")
  endif()
endfunction()

# The tool subprocess suites drive the command-line tools as child
# processes, so they need the tools to be built.  They link nothing but
# the public library, so they are built into one program, unit_tools, to
# save linking a program per tool.  Each suite is still registered as its
# own test, unit_tool_<tool>, by filtering on the GoogleTest suite names
# found in its source files, so the suites run in parallel as before.
if(tiff-tools)
  # The number parsing and other functions shared by the tools.
  tiff_public_test(tools_common)
  target_sources(unit_tools_common PRIVATE tools_common.c)
  target_include_directories(unit_tools_common PRIVATE
                             ${CMAKE_CURRENT_SOURCE_DIR}/../../tools)
  tiff_target_compile_as_cxx(unit_tools_common)

  # In-process tests of the tools which have been split into modules.
  tiff_tool_internals_test(tiffsplit)
  tiff_tool_internals_test(ppm2tiff
                           test_tool_ppm2tiff_internals_header.cpp
                           test_tool_ppm2tiff_internals_pack.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_ppm2tiff_internals PRIVATE
      TIFFTEST_PPM2TIFF_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/ppm2tiff")
  tiff_tool_internals_test(raw2tiff
                           test_tool_raw2tiff_internals_guess.cpp
                           test_tool_raw2tiff_internals_swab.cpp
                           tool_allocation_refusal.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_raw2tiff_internals PRIVATE
      TIFFTEST_RAW2TIFF_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/raw2tiff")
  tiff_tool_internals_test(fax2tiff
                           test_tool_fax2tiff_internals_copy.cpp
                           tool_allocation_refusal.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_fax2tiff_internals PRIVATE
      TIFFTEST_FAX2TIFF_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/fax2tiff")
  tiff_tool_internals_test(fax2ps
                           test_tool_fax2ps_internals_runs.cpp
                           test_tool_fax2ps_internals_select.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_fax2ps_internals PRIVATE
      TIFFTEST_FAX2PS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/fax2ps")
  tiff_tool_internals_test(tiff2ps
                           test_tool_tiff2ps_internals_ascii85.cpp
                           test_tool_tiff2ps_internals_dsc.cpp
                           test_tool_tiff2ps_internals_failure.cpp
                           test_tool_tiff2ps_internals_layout.cpp
                           test_tool_tiff2ps_internals_level1.cpp
                           test_tool_tiff2ps_internals_level2.cpp
                           tool_allocation_refusal.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_tiff2ps_internals PRIVATE
      TIFFTEST_TIFF2PS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiff2ps")
  tiff_tool_internals_test(tiffcrop
                           test_tool_tiffcrop_internals_combine.cpp
                           test_tool_tiffcrop_internals_dump.cpp
                           test_tool_tiffcrop_internals_extract.cpp
                           test_tool_tiffcrop_internals_geometry.cpp
                           test_tool_tiffcrop_internals_mirror.cpp
                           test_tool_tiffcrop_internals_options.cpp
                           test_tool_tiffcrop_internals_read.cpp
                           test_tool_tiffcrop_internals_regions.cpp
                           test_tool_tiffcrop_internals_rotate.cpp
                           test_tool_tiffcrop_internals_write.cpp
                           tool_allocation_refusal.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_tiffcrop_internals PRIVATE
      TIFFTEST_TIFFCROP_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiffcrop")
  tiff_tool_internals_test(pal2rgb
                           test_tool_pal2rgb_internals_cmap.cpp
                           test_tool_pal2rgb_internals_tags.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_pal2rgb_internals PRIVATE
      TIFFTEST_PAL2RGB_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/pal2rgb")
  tiff_tool_internals_test(tiff2bw
                           test_tool_tiff2bw_internals_convert.cpp
                           test_tool_tiff2bw_internals_tags.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_tiff2bw_internals PRIVATE
      TIFFTEST_TIFF2BW_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiff2bw")
  tiff_tool_internals_test(tiff2rgba
                           test_tool_tiff2rgba_internals_blocks.cpp
                           test_tool_tiff2rgba_internals_convert.cpp
                           test_tool_tiff2rgba_internals_whole.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_tiff2rgba_internals PRIVATE
      TIFFTEST_TIFF2RGBA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiff2rgba")
  tiff_tool_internals_test(tiffdither
                           test_tool_tiffdither_internals_dither.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_tiffdither_internals PRIVATE
      TIFFTEST_TIFFDITHER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiffdither")
  tiff_tool_internals_test(tiff2pdf
                           test_tool_tiff2pdf_internals_jpeg.cpp
                           test_tool_tiff2pdf_internals_page.cpp
                           test_tool_tiff2pdf_internals_pdf.cpp
                           test_tool_tiff2pdf_internals_read.cpp
                           test_tool_tiff2pdf_internals_image.cpp
                           test_tool_tiff2pdf_internals_failure.cpp
                           tool_allocation_refusal.cpp)
  tiff_tool_internals_test(tiffcp
                           test_tool_tiffcp_internals_input.cpp
                           test_tool_tiffcp_internals_copy.cpp
                           test_tool_tiffcp_internals_buffer.cpp
                           test_tool_tiffcp_internals_directory.cpp
                           test_tool_tiffcp_internals_tags.cpp
                           test_tool_tiffcp_internals_exif.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_tiffcp_internals PRIVATE
      TIFFTEST_TIFFCP_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiffcp")
  tiff_tool_internals_test(tiffcmp
                           test_tool_tiffcmp_internals_diff.cpp
                           test_tool_tiffcmp_internals_compare.cpp)
  target_compile_definitions(unit_tool_tiffcmp_internals PRIVATE
      TIFFTEST_TIFFCMP_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiffcmp")
  tiff_tool_internals_test(rgb2ycbcr
                           test_tool_rgb2ycbcr_internals_luma.cpp
                           test_tool_rgb2ycbcr_internals_raster.cpp
                           test_tool_rgb2ycbcr_internals_convert.cpp
                           tool_allocation_refusal.cpp)
  target_compile_definitions(unit_tool_rgb2ycbcr_internals PRIVATE
      TIFFTEST_RGB2YCBCR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/rgb2ycbcr")
  tiff_tool_internals_test(tiffmedian
                           test_tool_tiffmedian_internals_boxes.cpp
                           test_tool_tiffmedian_internals_colormap.cpp
                           test_tool_tiffmedian_internals_quant.cpp
                           tool_allocation_refusal.cpp)
  # The test of the reset of the tool's variables reads its sources.
  target_compile_definitions(unit_tool_tiffmedian_internals PRIVATE
      TIFFTEST_TIFFMEDIAN_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiffmedian")
  tiff_tool_internals_test(thumbnail
                           test_tool_thumbnail_internals_tags.cpp
                           test_tool_thumbnail_internals_copy.cpp
                           test_tool_thumbnail_internals_scale.cpp
                           test_tool_thumbnail_internals_generate.cpp
                           tool_allocation_refusal.cpp)
  target_compile_definitions(unit_tool_thumbnail_internals PRIVATE
      TIFFTEST_THUMBNAIL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/thumbnail")
  tiff_tool_internals_test(tiffdump
                           test_tool_tiffdump_internals_print.cpp
                           test_tool_tiffdump_internals_dump.cpp)
  target_compile_definitions(unit_tool_tiffdump_internals PRIVATE
      TIFFTEST_TIFFDUMP_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiffdump")
  tiff_tool_internals_test(tiffinfo
                           test_tool_tiffinfo_internals_data.cpp
                           test_tool_tiffinfo_internals_rawdata.cpp
                           test_tool_tiffinfo_internals_info.cpp)
  target_compile_definitions(unit_tool_tiffinfo_internals PRIVATE
      TIFFTEST_TIFFINFO_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiffinfo")
  tiff_tool_internals_test(tiffset
                           test_tool_tiffset_internals_value.cpp
                           test_tool_tiffset_internals_curve.cpp)
  target_compile_definitions(unit_tool_tiffset_internals PRIVATE
      TIFFTEST_TIFFSET_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/tiffset")

  set(tiff_tool_suites
      tiffcp tiffdump tiffinfo tiffsplit tiff2rgba tiff2bw tiffcrop tiff2ps
      tiff2pdf ppm2tiff fax2tiff tiffmedian pal2rgb tiffcmp tiffset
      tiffdither raw2tiff rgb2ycbcr thumbnail fax2ps)
  # tiffgt is only built with OpenGL and GLUT; its suite tests the
  # argument checks that run before the viewer needs a display.
  if(OPENGL_SUPPORT)
    list(APPEND tiff_tool_suites tiffgt)
  endif()

  # A tool's suites may be split into several files: list here those
  # besides test_tool_<tool>.cpp.
  set(tiff_tool_more_sources_tiffcrop
      test_tool_tiffcrop_args.cpp
      test_tool_tiffcrop_deep.cpp
      test_tool_tiffcrop_depths.cpp
      test_tool_tiffcrop_dump.cpp
      test_tool_tiffcrop_edges.cpp
      test_tool_tiffcrop_export.cpp
      test_tool_tiffcrop_failures.cpp
      test_tool_tiffcrop_large.cpp
      test_tool_tiffcrop_layouts.cpp
      test_tool_tiffcrop_lists.cpp
      test_tool_tiffcrop_multi.cpp
      test_tool_tiffcrop_options.cpp
      test_tool_tiffcrop_orientations.cpp
      test_tool_tiffcrop_read.cpp
      test_tool_tiffcrop_refused.cpp
      test_tool_tiffcrop_sections.cpp
      test_tool_tiffcrop_selection.cpp
      test_tool_tiffcrop_tags.cpp
      test_tool_tiffcrop_transforms.cpp
      test_tool_tiffcrop_units.cpp
      test_tool_tiffcrop_wraps.cpp
      test_tool_tiffcrop_write.cpp
      test_tool_tiffcrop_zones.cpp)
  set(tiff_tool_more_sources_pal2rgb
      test_tool_pal2rgb_args.cpp
      test_tool_pal2rgb_convert.cpp
      test_tool_pal2rgb_output.cpp)
  set(tiff_tool_more_sources_fax2tiff
      test_tool_fax2tiff_args.cpp
      test_tool_fax2tiff_convert.cpp
      test_tool_fax2tiff_damaged.cpp
      test_tool_fax2tiff_pages.cpp
      test_tool_fax2tiff_tags.cpp)
  set(tiff_tool_more_sources_fax2ps
      test_tool_fax2ps_args.cpp
      test_tool_fax2ps_convert.cpp
      test_tool_fax2ps_pages.cpp
      test_tool_fax2ps_refused.cpp)
  set(tiff_tool_more_sources_tiff2ps
      test_tool_tiff2ps_args.cpp
      test_tool_tiff2ps_compression.cpp
      test_tool_tiff2ps_data_refused.cpp
      test_tool_tiff2ps_dsc.cpp
      test_tool_tiff2ps_layout.cpp
      test_tool_tiff2ps_level1.cpp
      test_tool_tiff2ps_level2.cpp
      test_tool_tiff2ps_pages.cpp
      test_tool_tiff2ps_palette.cpp
      test_tool_tiff2ps_reader.cpp
      test_tool_tiff2ps_refused.cpp)
  set(tiff_tool_more_sources_ppm2tiff
      test_tool_ppm2tiff_args.cpp
      test_tool_ppm2tiff_compression.cpp
      test_tool_ppm2tiff_header.cpp
      test_tool_ppm2tiff_samples.cpp
      test_tool_ppm2tiff_stdin.cpp)
  set(tiff_tool_more_sources_raw2tiff
      test_tool_raw2tiff_args.cpp
      test_tool_raw2tiff_compression.cpp
      test_tool_raw2tiff_guess.cpp
      test_tool_raw2tiff_refused.cpp
      test_tool_raw2tiff_samples.cpp
      test_tool_raw2tiff_tags.cpp)
  set(tiff_tool_more_sources_rgb2ycbcr
      test_tool_rgb2ycbcr_args.cpp
      test_tool_rgb2ycbcr_convert.cpp
      test_tool_rgb2ycbcr_refused.cpp
      test_tool_rgb2ycbcr_tags.cpp)
  set(tiff_tool_more_sources_thumbnail
      test_tool_thumbnail_args.cpp
      test_tool_thumbnail_copy.cpp
      test_tool_thumbnail_refused.cpp
      test_tool_thumbnail_scale.cpp
      test_tool_thumbnail_tags.cpp)
  set(tiff_tool_more_sources_tiff2bw
      test_tool_tiff2bw_args.cpp
      test_tool_tiff2bw_convert.cpp
      test_tool_tiff2bw_output.cpp)
  set(tiff_tool_more_sources_tiff2rgba
      test_tool_tiff2rgba_args.cpp
      test_tool_tiff2rgba_errors.cpp
      test_tool_tiff2rgba_layout.cpp
      test_tool_tiff2rgba_output.cpp
      test_tool_tiff2rgba_paths.cpp)
  set(tiff_tool_more_sources_tiffcmp
      test_tool_tiffcmp_args.cpp
      test_tool_tiffcmp_data.cpp
      test_tool_tiffcmp_directories.cpp
      test_tool_tiffcmp_tags.cpp)
  set(tiff_tool_more_sources_tiffcp
      test_tool_tiffcp_codecs.cpp
      test_tool_tiffcp_convert.cpp
      test_tool_tiffcp_errors.cpp
      test_tool_tiffcp_exif.cpp
      test_tool_tiffcp_images.cpp
      test_tool_tiffcp_options.cpp
      test_tool_tiffcp_routines.cpp
      test_tool_tiffcp_separate.cpp
      test_tool_tiffcp_tags.cpp)
  set(tiff_tool_more_sources_tiffdither
      test_tool_tiffdither_args.cpp
      test_tool_tiffdither_dither.cpp
      test_tool_tiffdither_input.cpp
      test_tool_tiffdither_output.cpp)
  set(tiff_tool_more_sources_tiffdump
      test_tool_tiffdump_args.cpp
      test_tool_tiffdump_directories.cpp
      test_tool_tiffdump_header.cpp
      test_tool_tiffdump_types.cpp)
  set(tiff_tool_more_sources_tiffinfo
      test_tool_tiffinfo_args.cpp
      test_tool_tiffinfo_data.cpp
      test_tool_tiffinfo_directories.cpp
      test_tool_tiffinfo_errors.cpp
      test_tool_tiffinfo_options.cpp)
  set(tiff_tool_more_sources_tiffmedian
      test_tool_tiffmedian_args.cpp
      test_tool_tiffmedian_quantize.cpp
      test_tool_tiffmedian_refused.cpp
      test_tool_tiffmedian_tags.cpp)
  set(tiff_tool_more_sources_tiffset
      test_tool_tiffset_args.cpp
      test_tool_tiffset_inputs.cpp
      test_tool_tiffset_types.cpp)
  set(tiff_tool_more_sources_tiff2pdf
      test_tool_tiff2pdf_cmyk.cpp
      test_tool_tiff2pdf_errors.cpp
      test_tool_tiff2pdf_geometry.cpp
      test_tool_tiff2pdf_image.cpp
      test_tool_tiff2pdf_jpeg_strips.cpp
      test_tool_tiff2pdf_jpeg_tiles.cpp
      test_tool_tiff2pdf_options.cpp
      test_tool_tiff2pdf_structure.cpp
      test_tool_tiff2pdf_ycbcr.cpp
      test_tool_tiff2pdf_ycbcr_jpeg.cpp)

  # The suites so far are each named after the tool which they run.  The
  # tests of tool_runner.h, tool_postscript.h and tool_samples.h are of no
  # one tool; they are registered as unit_tool_runner,
  # unit_tool_postscript and unit_tool_samples.
  set(tiff_tool_programs ${tiff_tool_suites})
  list(APPEND tiff_tool_suites runner postscript samples)

  set(tiff_tool_sources)
  foreach(tool IN LISTS tiff_tool_suites)
    list(APPEND tiff_tool_sources test_tool_${tool}.cpp
                ${tiff_tool_more_sources_${tool}})
  endforeach()
  add_executable(unit_tools ${tiff_tool_sources})
  target_link_libraries(unit_tools PRIVATE
                        tiff_test_support tiff GTest::gtest_main)
  target_compile_features(unit_tools PRIVATE cxx_std_20)
  target_compile_options(unit_tools PRIVATE ${tiff_unit_warnings})
  set_target_properties(unit_tools PROPERTIES
                        CXX_STANDARD 20
                        CXX_STANDARD_REQUIRED ON
                        UNITY_BUILD OFF)
  # A tool which has been split into modules has a directory of its own:
  # list those here.  The only other tool with tests, tiffgt, is built only
  # with OpenGL, in the directory of tools/.  The tiffcp suite also drives
  # tiffsplit and thumbnail, and the tiffcrop and tiff2pdf suites also drive
  # tiffcp.  Where the
  # tools are application bundles (by default for iOS and the other
  # Apple embedded platforms), each is in its own <tool>.app directory,
  # so pass the directory holding the bundles instead.
  set(tiff_split_tools fax2ps fax2tiff pal2rgb ppm2tiff raw2tiff rgb2ycbcr thumbnail tiff2bw tiff2pdf tiff2ps tiff2rgba tiffcmp tiffcp tiffcrop tiffdither tiffdump tiffinfo tiffmedian tiffset tiffsplit)
  get_target_property(tiff_tools_bundle tiffinfo MACOSX_BUNDLE)
  if(tiff_tools_bundle)
    target_compile_definitions(unit_tools PRIVATE TIFFTEST_TOOLS_BUNDLE)
  endif()
  # TIFFTEST_TOOLS_DIR is where a tool which has not been split is looked
  # for.  Without tiffgt no suite looks there.
  if(NOT TARGET tiffgt)
    set(tiff_tools_dir "${PROJECT_BINARY_DIR}/tools")
  elseif(tiff_tools_bundle)
    set(tiff_tools_dir "$<TARGET_BUNDLE_DIR:tiffgt>/..")
  else()
    set(tiff_tools_dir "$<TARGET_FILE_DIR:tiffgt>")
  endif()
  # TIFFTEST_SPLIT_TOOL_DIRS is <tool>=<directory> for each split tool,
  # separated by '|' (see tool_runner.h).
  set(tiff_split_tool_dirs)
  foreach(tool IN LISTS tiff_split_tools)
    if(tiff_split_tool_dirs)
      string(APPEND tiff_split_tool_dirs "|")
    endif()
    if(tiff_tools_bundle)
      string(APPEND tiff_split_tool_dirs
             "${tool}=$<TARGET_BUNDLE_DIR:${tool}>/..")
    else()
      string(APPEND tiff_split_tool_dirs
             "${tool}=$<TARGET_FILE_DIR:${tool}>")
    endif()
  endforeach()
  target_compile_definitions(unit_tools PRIVATE
                             TIFFTEST_TOOLS_DIR="${tiff_tools_dir}"
                             TIFFTEST_SPLIT_TOOL_DIRS="${tiff_split_tool_dirs}")
  # 16-bit lossless JPEG: libjpeg-turbo >= 3.0
  if(HAVE_JPEGTURBO_LOSSLESS_16)
    target_compile_definitions(unit_tools PRIVATE TIFFTEST_HAVE_JPEG16)
  endif()
  add_dependencies(unit_tools ${tiff_tool_programs})

  # The suite names come from the TEST, TEST_F and TEST_P definitions in
  # each tool's source files; a value-parameterized suite is run as
  # <prefix>/<suite>.  Rerun CMake when a source file changes, so that a
  # new suite is registered.
  set(tiff_tool_filters)
  foreach(tool IN LISTS tiff_tool_suites)
    set(suites)
    foreach(name IN LISTS tiff_tool_more_sources_${tool}
                 ITEMS test_tool_${tool}.cpp)
      set(source ${CMAKE_CURRENT_SOURCE_DIR}/${name})
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${source})
      file(STRINGS ${source} definitions
           REGEX "^(TEST|TEST_F|TEST_P)\\([A-Za-z0-9_]+")
      if(NOT definitions)
        message(FATAL_ERROR "No GoogleTest suites found in ${source}")
      endif()
      foreach(definition IN LISTS definitions)
        string(REGEX REPLACE "^TEST(_F|_P)?\\(([A-Za-z0-9_]+).*" "\\2" suite
               "${definition}")
        list(APPEND suites ${suite})
      endforeach()
    endforeach()
    list(REMOVE_DUPLICATES suites)
    set(filter)
    foreach(suite IN LISTS suites)
      list(APPEND filter "${suite}.*" "*/${suite}.*")
    endforeach()
    list(JOIN filter ":" filter)
    list(APPEND tiff_tool_filters ${filter})
    add_test(NAME unit_tool_${tool}
             COMMAND unit_tools --gtest_filter=${filter})
    set_tests_properties(unit_tool_${tool} PROPERTIES LABELS unit)
    if(tiff_test_path_env)
      set_property(TEST unit_tool_${tool} APPEND PROPERTY ENVIRONMENT
                   "${tiff_test_path_env}")
    endif()
  endforeach()
  # Run anything the filters above missed (for example a test defined
  # through a macro), so that no test is silently left out.
  list(JOIN tiff_tool_filters ":" tiff_tool_filters)
  add_test(NAME unit_tool_other
           COMMAND unit_tools --gtest_filter=-${tiff_tool_filters})
  set_tests_properties(unit_tool_other PROPERTIES LABELS unit)
  if(tiff_test_path_env)
    set_property(TEST unit_tool_other APPEND PROPERTY ENVIRONMENT
                 "${tiff_test_path_env}")
  endif()
endif()
# The addtiffo and iptcutil suites drive contrib tools, which are only
# built with the contrib directory.  The targets are defined after this
# directory is processed, which the generator expressions and dependencies
# allow.
if(tiff-contrib)
  foreach(tool addtiffo iptcutil)
    tiff_public_test(tool_${tool})
    target_compile_definitions(unit_tool_${tool} PRIVATE
                               TIFFTEST_TOOLS_DIR="$<TARGET_FILE_DIR:${tool}>")
    add_dependencies(unit_tool_${tool} ${tool})
  endforeach()
endif()

# Check that every symbol in the linker map has a pin in test_api_signatures.cpp.
# check_api_pins.cmake is the portable port of check_api_pins.sh (which the
# Autotools harness uses), so the check needs no shell on the host.
add_test(NAME unit_api_pin_completeness
         COMMAND ${CMAKE_COMMAND}
                 -DMAP=${CMAKE_CURRENT_SOURCE_DIR}/../../libtiff/libtiff.map
                 -DPINS=${CMAKE_CURRENT_SOURCE_DIR}/test_api_signatures.cpp
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/check_api_pins.cmake)
set_tests_properties(unit_api_pin_completeness PROPERTIES LABELS unit)
