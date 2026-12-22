# Install rules, the exported CMake package (`find_package(covarray)`)
# and a pkg-config file. Included from the top-level CMakeLists.txt when
# COVARRAY_INSTALL is on.

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(COVARRAY_INSTALL_CMAKEDIR
    ${CMAKE_INSTALL_LIBDIR}/cmake/covarray
    CACHE STRING "Where to install covarray's CMake package files, relative to the prefix")

set(covarray_export_targets covarray)
if(COVARRAY_WITH_SPDLOG)
    list(APPEND covarray_export_targets covarray_spdlog_sink)
endif()

install(
    TARGETS ${covarray_export_targets}
    EXPORT covarrayTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    FILE_SET HEADERS DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

if(TARGET covarray_cli)
    install(TARGETS covarray_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

install(
    EXPORT covarrayTargets
    NAMESPACE covarray::
    DESTINATION ${COVARRAY_INSTALL_CMAKEDIR}
)

# Read by covarrayConfig.cmake.in: whether this build exported
# covarray::spdlog_sink, so the package looks for spdlog only then.
set(COVARRAY_PACKAGE_WITH_SPDLOG ${COVARRAY_WITH_SPDLOG})
configure_package_config_file(
    ${CMAKE_CURRENT_LIST_DIR}/covarrayConfig.cmake.in
    ${PROJECT_BINARY_DIR}/covarrayConfig.cmake
    INSTALL_DESTINATION ${COVARRAY_INSTALL_CMAKEDIR}
)
# Pre-1.0, a minor release may break the API (SemVer), so only the same
# minor version counts as compatible.
write_basic_package_version_file(
    ${PROJECT_BINARY_DIR}/covarrayConfigVersion.cmake
    COMPATIBILITY SameMinorVersion
)
install(
    FILES
        ${PROJECT_BINARY_DIR}/covarrayConfig.cmake
        ${PROJECT_BINARY_DIR}/covarrayConfigVersion.cmake
    DESTINATION ${COVARRAY_INSTALL_CMAKEDIR}
)

# pkg-config, for builds that don't use CMake. Every path in it is
# relative to the .pc file itself, so the installed tree can be moved.
set(covarray_pkgconfig_dir ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
file(RELATIVE_PATH COVARRAY_PC_PREFIX_FROM_PCDIR
    /prefix/${covarray_pkgconfig_dir} /prefix)
string(REGEX REPLACE "/$" "" COVARRAY_PC_PREFIX_FROM_PCDIR "${COVARRAY_PC_PREFIX_FROM_PCDIR}")
configure_file(
    ${CMAKE_CURRENT_LIST_DIR}/covarray.pc.in
    ${PROJECT_BINARY_DIR}/covarray.pc
    @ONLY
)
install(
    FILES ${PROJECT_BINARY_DIR}/covarray.pc
    DESTINATION ${covarray_pkgconfig_dir}
)
