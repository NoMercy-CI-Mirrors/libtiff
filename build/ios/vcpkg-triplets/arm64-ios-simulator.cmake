# vcpkg triplet for the libtiff iOS CI builds (see ../vcpkg-update):
# the community arm64-ios-simulator triplet, with the same minimum iOS version
# as the libtiff build, so that the static libraries can be linked into
# it.
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME iOS)
set(VCPKG_OSX_SYSROOT iphonesimulator)
set(VCPKG_OSX_DEPLOYMENT_TARGET 15.0)
