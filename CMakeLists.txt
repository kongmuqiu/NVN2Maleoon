cmake_minimum_required(VERSION 3.16)
project(NVN2Maleoon VERSION 0.2.0 LANGUAGES CXX)

option(NVN2MALEOON_NATIVE "Build the native Maleoon renderer" OFF)
set(MALEOON_INCLUDE_DIR "" CACHE PATH "External include directory containing maleoon/maleoon.h")
include(CTest)

add_library(nvn_commands STATIC
    src/commands.cpp src/null.cpp src/device.cpp src/registry.cpp
    src/memory.cpp src/state.cpp src/sampler.cpp src/texture.cpp src/recording.cpp src/queue.cpp src/program.cpp src/window.cpp src/descriptors.cpp)
add_library(NVN2Maleoon::commands ALIAS nvn_commands)
target_compile_features(nvn_commands PUBLIC cxx_std_17)
target_include_directories(nvn_commands PUBLIC include native)
set_target_properties(nvn_commands PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(NVN2MALEOON_NATIVE)
    if(NOT EXISTS "${MALEOON_INCLUDE_DIR}/maleoon/maleoon.h")
        message(FATAL_ERROR "Set MALEOON_INCLUDE_DIR to your external Maleoon header directory.")
    endif()
    add_library(nvn_maleoon STATIC src/maleoon.cpp src/compute.cpp src/program_native.cpp native/nx_mln_adapter.cpp)
    add_library(NVN2Maleoon::native ALIAS nvn_maleoon)
    target_link_libraries(nvn_maleoon PUBLIC nvn_commands)
    target_include_directories(nvn_maleoon SYSTEM PUBLIC "${MALEOON_INCLUDE_DIR}")
    set_target_properties(nvn_maleoon PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

if(BUILD_TESTING)
    set(host_tests commands registry memory state sampler texture recording queue program window descriptors)
    foreach(test IN LISTS host_tests)
        add_executable(nvn_${test}_test tests/${test}.cpp)
        target_link_libraries(nvn_${test}_test PRIVATE NVN2Maleoon::commands)
        add_test(NAME ${test} COMMAND nvn_${test}_test)
    endforeach()
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND AND NOT CMAKE_CROSSCOMPILING)
        add_test(NAME source_coverage COMMAND "${Python3_EXECUTABLE}" -I -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_interfaces.py"
            --bin "$<TARGET_FILE_DIR:nvn_registry_test>")
        set_tests_properties(source_coverage PROPERTIES TIMEOUT 120)
    endif()
    if(NVN2MALEOON_NATIVE)
        add_executable(nvn_graphics_test tests/adapter_host.cpp)
        target_include_directories(nvn_graphics_test SYSTEM PRIVATE "${MALEOON_INCLUDE_DIR}")
        target_link_libraries(nvn_graphics_test PRIVATE NVN2Maleoon::native)
        add_test(NAME graphics COMMAND nvn_graphics_test)
        add_executable(nvn_compute_test tests/compute.cpp)
        target_link_libraries(nvn_compute_test PRIVATE NVN2Maleoon::native)
        add_test(NAME compute COMMAND nvn_compute_test)
        set_tests_properties(graphics compute PROPERTIES TIMEOUT 30)
    endif()
endif()

# Some localized MSVC/Ninja combinations report zero implicit dependencies
# because /showIncludes uses a different encoding at build time. A stale
# consumer of a changed C++ layout can otherwise link and then fail at run
# time. Track the interface files explicitly for this generator.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    file(GLOB_RECURSE api_headers CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/native/*.h")
    file(GLOB_RECURSE implementation_headers CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/native/*.inl"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.inl"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.inl")
    get_property(local_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS local_targets)
        get_target_property(kind ${target} TYPE)
        if(kind STREQUAL "STATIC_LIBRARY" OR kind STREQUAL "EXECUTABLE")
            get_target_property(files ${target} SOURCES)
            set_property(SOURCE ${files} APPEND PROPERTY OBJECT_DEPENDS ${api_headers} ${implementation_headers})
        endif()
    endforeach()
endif()
