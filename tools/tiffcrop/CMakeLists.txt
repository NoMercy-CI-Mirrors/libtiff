# CMake build for tiffcrop
#
# tiffcrop, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiffcrop, which the unit tests also link and
# which is never installed.

add_library(tool_tiffcrop STATIC
    combine.c
    dump.c
    extract.c
    geometry.c
    init.c
    mirror.c
    options.c
    read.c
    regions.c
    rotate.c
    sizes.c
    write.c
    tiffcrop.h
)
target_include_directories(tool_tiffcrop PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiffcrop PUBLIC tool_common ${CMath_LIBRARIES})

add_executable(tiffcrop ../../placeholder.h)
target_sources(tiffcrop PRIVATE main.c)
if(WIN32)
  target_sources(tiffcrop PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiffcrop PRIVATE tool_tiffcrop)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiffcrop
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiffcrop)

tiff_target_compile_as_cxx(tiffcrop)
tiff_target_compile_as_cxx(tool_tiffcrop)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiffcrop PUBLIC "-Wl,--shared-memory")
endif()
