cmake_minimum_required(VERSION 3.25)
project(BAFXReplay LANGUAGES CXX)

find_package(BAFX CONFIG REQUIRED)
add_executable(bafx_replay main.cpp)
target_link_libraries(bafx_replay PRIVATE bafx::fx)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME sdk_capture_replay COMMAND bafx_replay)
endif()
