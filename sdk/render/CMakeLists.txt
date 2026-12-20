cmake_minimum_required(VERSION 3.25)
include(../../cmake/Version.cmake)
project(BAFXRender VERSION "${BAFX_VERSION_CORE}" LANGUAGES CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(../../cmake/CompilerWarnings.cmake)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

option(BAFX_RENDER_GL "Enable OpenGL 3.3 and OpenGL ES 3.0 via a host resolver" ON)
option(BAFX_RENDER_USE_INSTALLED_SDK "Use an installed BAFX package instead of building core/fx" OFF)
option(BAFX_RENDER_TESTS "Build C client, smoke tests and frame comparison tools" OFF)
set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(win "${root}/src/windows/src")

if(BAFX_RENDER_USE_INSTALLED_SDK)
    find_package(BAFX CONFIG REQUIRED)
else()
    foreach(module core fx)
        add_subdirectory("${root}/src/${module}" "${module}")
        # Keep the product's build graph unchanged and make this export relocatable.
        set_target_properties(bafx_${module} PROPERTIES EXPORT_NAME ${module}
            INTERFACE_INCLUDE_DIRECTORIES "$<BUILD_INTERFACE:${root}/src/${module}/include>")
        install(TARGETS bafx_${module} EXPORT BAFXTargets
            ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
        install(DIRECTORY "${root}/src/${module}/include/" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    endforeach()
    install(EXPORT BAFXTargets FILE BAFXConfig.cmake NAMESPACE bafx::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/BAFX")
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/BAFXConfigVersion.cmake"
        COMPATIBILITY SameMinorVersion)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/BAFXConfigVersion.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/BAFX")
endif()

add_library(bafx_render STATIC src/renderer.cpp src/cpu.cpp "${win}/packed_fx_textures.cpp")
add_library(bafx::render ALIAS bafx_render)
set_target_properties(bafx_render PROPERTIES EXPORT_NAME render)
target_link_libraries(bafx_render PUBLIC bafx::fx)
target_include_directories(bafx_render
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    PRIVATE "${win}")
if(BAFX_RENDER_GL)
    target_compile_definitions(bafx_render PRIVATE BAFX_RENDER_GL)
    target_sources(bafx_render PRIVATE src/gl.cpp)
endif()
bafx_enable_warnings(bafx_render)

add_library(bafx_render_c SHARED src/c_api.cpp)
add_library(bafx::render_c ALIAS bafx_render_c)
target_link_libraries(bafx_render_c PRIVATE bafx::render)
target_include_directories(bafx_render_c PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_compile_definitions(bafx_render_c PRIVATE BAFX_RENDER_EXPORTS)
set_target_properties(bafx_render_c PROPERTIES EXPORT_NAME render_c SOVERSION 1)
bafx_enable_warnings(bafx_render_c)

install(TARGETS bafx_render bafx_render_c EXPORT BAFXRenderTargets
    INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(FILES "${root}/LICENSE" THIRD_PARTY_NOTICES.md DESTINATION "${CMAKE_INSTALL_DATADIR}/BAFXRender")
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/BAFXRender")
install(EXPORT BAFXRenderTargets NAMESPACE bafx:: DESTINATION "${package_dir}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/BAFXRenderConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion)
install(FILES BAFXRenderConfig.cmake "${CMAKE_CURRENT_BINARY_DIR}/BAFXRenderConfigVersion.cmake"
    DESTINATION "${package_dir}")

if(BAFX_RENDER_TESTS)
    enable_language(C)
    enable_testing()
    add_subdirectory("${root}/src/reference" reference)
    add_subdirectory(tests)
endif()
