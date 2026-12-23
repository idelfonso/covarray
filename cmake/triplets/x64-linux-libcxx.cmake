# vcpkg's x64-linux, built with Clang and libc++ (cmake/toolchains/
# clang-libcxx.cmake), for the `libcxx` preset: a dependency built
# against libstdc++ wouldn't link into a libc++ program.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)
set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/../toolchains/clang-libcxx.cmake)
