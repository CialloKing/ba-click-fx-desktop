cmake_minimum_required(VERSION 3.25)

include(../cmake/Version.cmake)
project(BAFX VERSION "${BAFX_VERSION_CORE}" LANGUAGES CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(../cmake/CompilerWarnings.cmake)

# Build only the host-independent libraries. The desktop install stays separate.
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_subdirectory(../src/core core)
add_subdirectory(../src/fx fx)
set_target_properties(bafx_core PROPERTIES EXPORT_NAME core)
set_target_properties(bafx_fx PROPERTIES EXPORT_NAME fx)

install(TARGETS bafx_core bafx_fx EXPORT BAFXTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(DIRECTORY ../src/core/include/ ../src/fx/include/
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(FILES ../LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/BAFX")

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/BAFX")
install(EXPORT BAFXTargets FILE BAFXConfig.cmake NAMESPACE bafx::
    DESTINATION "${package_dir}")
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/BAFXConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/BAFXConfigVersion.cmake"
    DESTINATION "${package_dir}")
