# Clang with LLVM's libc++ instead of libstdc++. Used by the `libcxx`
# preset, both for covarray (chainloaded by vcpkg's toolchain) and for
# its vcpkg dependencies (x64-linux-libcxx triplet), so every C++ object
# in the link uses the same standard library.
set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_CXX_FLAGS_INIT "-stdlib=libc++")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-stdlib=libc++")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-stdlib=libc++")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "-stdlib=libc++")
