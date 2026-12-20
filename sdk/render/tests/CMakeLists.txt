add_executable(render_c_test client.c)
target_link_libraries(render_c_test PRIVATE bafx::render_c)
add_test(NAME render_c_abi COMMAND render_c_test)

add_executable(render_frames frames.cpp)
target_link_libraries(render_frames PRIVATE bafx::render bafx::reference bafx::render_c)
bafx_enable_warnings(render_frames)
if(BAFX_RENDER_GL)
    target_sources(render_frames PRIVATE context.cpp)
    target_compile_definitions(render_frames PRIVATE BAFX_RENDER_GL)
    if(WIN32)
        target_link_libraries(render_frames PRIVATE gdi32 user32)
    else()
        target_link_libraries(render_frames PRIVATE ${CMAKE_DL_LIBS})
    endif()
    add_test(NAME render_opengl COMMAND render_frames gl)
    add_test(NAME render_gles COMMAND render_frames gles)
    set_tests_properties(render_opengl render_gles PROPERTIES SKIP_RETURN_CODE 77)
endif()
if(WIN32)
    # Only the reference executable needs D3D11. Use the actual product shaders.
    target_sources(render_frames PRIVATE
        "${win}/fx_gpu_renderer.cpp" "${win}/gpu_texture_readback.cpp"
        "${win}/gpu_timestamp_profiler.cpp" "${win}/packed_fx_texture_loader.cpp"
        "${win}/active_fx_roi_plan_validation_cache.cpp")
    target_include_directories(render_frames PRIVATE "${root}/src/windows/include")
    target_compile_definitions(render_frames PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
    target_link_libraries(render_frames PRIVATE d3d11 d3dcompiler)
    add_test(NAME render_warp COMMAND render_frames warp)
    # Use the live DLL even if only the library changed since the previous build.
    set_target_properties(render_c_test render_frames PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
endif()
add_test(NAME render_cpu COMMAND render_frames cpu)
