# CMake build for pal2rgb
#
# pal2rgb, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_pal2rgb, which the unit tests also link and
# which is never installed.

add_library(tool_pal2rgb STATIC
    cmap.c
    options.c
    tags.c
    pal2rgb.h
)
target_include_directories(tool_pal2rgb PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_pal2rgb PUBLIC tool_common)

add_executable(pal2rgb ../../placeholder.h)
target_sources(pal2rgb PRIVATE main.c)
if(WIN32)
  target_sources(pal2rgb PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(pal2rgb PRIVATE tool_pal2rgb)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS pal2rgb
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(pal2rgb)

tiff_target_compile_as_cxx(pal2rgb)
tiff_target_compile_as_cxx(tool_pal2rgb)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(pal2rgb PUBLIC "-Wl,--shared-memory")
endif()
