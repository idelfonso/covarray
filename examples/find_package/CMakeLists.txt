# Uses an installed covarray:
#
#   cmake --install build/release --prefix /some/prefix
#   cmake -S examples/find_package -B build/example \
#       -DCMAKE_PREFIX_PATH=/some/prefix
#   cmake --build build/example && build/example/covarray_example
cmake_minimum_required(VERSION 3.28)
project(covarray_find_package_example LANGUAGES CXX)

find_package(covarray 0.1 REQUIRED)

add_executable(covarray_example ../main.cpp)
target_link_libraries(covarray_example PRIVATE covarray::covarray)
