include(CMakeFindDependencyMacro)
find_dependency(BAFX CONFIG HINTS "${CMAKE_CURRENT_LIST_DIR}/../BAFX")
include("${CMAKE_CURRENT_LIST_DIR}/BAFXRenderTargets.cmake")
