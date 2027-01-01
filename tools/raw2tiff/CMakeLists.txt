# CMake build for raw2tiff
#
# raw2tiff, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_raw2tiff, which the unit tests also link and
# which is never installed.

add_library(tool_raw2tiff STATIC
    guess.c
    options.c
    swab.c
    raw2tiff.h
)
target_include_directories(tool_raw2tiff PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_raw2tiff PUBLIC tool_common ${CMath_LIBRARIES})

add_executable(raw2tiff ../../placeholder.h)
target_sources(raw2tiff PRIVATE main.c)
if(WIN32)
  target_sources(raw2tiff PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(raw2tiff PRIVATE tool_raw2tiff)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS raw2tiff
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(raw2tiff)

tiff_target_compile_as_cxx(raw2tiff)
tiff_target_compile_as_cxx(tool_raw2tiff)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(raw2tiff PUBLIC "-Wl,--shared-memory")
endif()
