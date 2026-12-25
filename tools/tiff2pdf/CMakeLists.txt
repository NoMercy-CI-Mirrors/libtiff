# CMake build for tiff2pdf
#
# tiff2pdf, split into modules (see "Tool layout" in
# doc/sphinx/project/unit-tests.rst).  main() is in main.c, and the rest is
# in the static library tool_tiff2pdf, which the unit tests also link and
# which is never installed.

add_library(tool_tiff2pdf STATIC
    image.c
    io.c
    jpeg.c
    options.c
    page.c
    pdf.c
    read.c
    sample.c
    size.c
    t2p.c
    xobject.c
    tiff2pdf.h
)
target_include_directories(tool_tiff2pdf PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(tool_tiff2pdf PUBLIC tool_common)

add_executable(tiff2pdf ../../placeholder.h)
target_sources(tiff2pdf PRIVATE main.c)
if(WIN32)
  target_sources(tiff2pdf PRIVATE ../tif_tools_versioninfo.rc)
endif()
target_link_libraries(tiff2pdf PRIVATE tool_tiff2pdf)

# BUNDLE DESTINATION: see ../CMakeLists.txt.
install(TARGETS tiff2pdf
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        BUNDLE DESTINATION "${CMAKE_INSTALL_BINDIR}")
tiff_install_pdb(tiff2pdf)

tiff_target_compile_as_cxx(tiff2pdf)
tiff_target_compile_as_cxx(tool_tiff2pdf)

if(WEBP_SUPPORT AND EMSCRIPTEN)
  # See ../CMakeLists.txt.
  target_link_options(tiff2pdf PUBLIC "-Wl,--shared-memory")
endif()
