# Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
# SPDX-License-Identifier: GPL-3.0-only
# TinyV - native C++17 virtual analog synth.
#
# Host build (unit/audio tests + module.json generator):
#   cmake -S . -B build-host && cmake --build build-host --config Release && ctest --test-dir build-host -C Release
# Ableton Move (AArch64 Linux) dsp.so, cross-compiled:
#   cmake -S . -B build-move -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-linux-gnu.cmake -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-move          (or use scripts/build.sh, which also audits and packages TinyV.tar.gz)
cmake_minimum_required(VERSION 3.16)
project(TinyV VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(CMAKE_CROSSCOMPILING)
  set(_tinyv_default_tests OFF)
else()
  set(_tinyv_default_tests ON)
endif()
option(TINYV_BUILD_TESTS "Build the host test binaries" ${_tinyv_default_tests})
option(TINYV_BUILD_MOVE "Build the Ableton Move dsp.so (Linux targets only)" ${CMAKE_CROSSCOMPILING})

# ---- warnings / codegen -------------------------------------------------------------------------------------------
if(MSVC)
  set(TINYV_WARNINGS /W3 /permissive- /wd4244 /wd4305 /D_CRT_SECURE_NO_WARNINGS)
else()
  set(TINYV_WARNINGS -Wall -Wextra -Werror -pedantic -Wshadow -fno-exceptions -fno-rtti)
endif()

# ---- portable core: no OS / framework headers, no allocation in the audio path --------------------------------------
add_library(tinyv_dsp STATIC
  dsp/Voice.cpp dsp/Effects.cpp dsp/Arpeggiator.cpp dsp/TinyVEngine.cpp)
target_include_directories(tinyv_dsp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(tinyv_dsp PRIVATE ${TINYV_WARNINGS})

add_library(tinyv_presets STATIC
  presets/PatchJson.cpp presets/VStationImporter.cpp presets/FactoryPresets.cpp)
target_link_libraries(tinyv_presets PUBLIC tinyv_dsp)
target_compile_options(tinyv_presets PRIVATE ${TINYV_WARNINGS})

add_library(tinyv_movemeta STATIC move/MoveMeta.cpp)
target_link_libraries(tinyv_movemeta PUBLIC tinyv_dsp)
target_compile_options(tinyv_movemeta PRIVATE ${TINYV_WARNINGS})

# ---- host tools / tests -------------------------------------------------------------------------------------------
if(TINYV_BUILD_TESTS)
  enable_testing()
  add_executable(gen_module_json tools/gen_module_json.cpp)
  target_link_libraries(gen_module_json PRIVATE tinyv_movemeta)
  target_compile_options(gen_module_json PRIVATE ${TINYV_WARNINGS})

  add_executable(test_engine tests/test_engine.cpp)
  target_link_libraries(test_engine PRIVATE tinyv_dsp)
  target_compile_options(test_engine PRIVATE ${TINYV_WARNINGS})
  add_test(NAME engine COMMAND test_engine ${CMAKE_BINARY_DIR}/tinyv_demo.wav WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

  add_executable(test_presets tests/test_presets.cpp)
  target_link_libraries(test_presets PRIVATE tinyv_presets)
  target_compile_options(test_presets PRIVATE ${TINYV_WARNINGS})
  add_test(NAME presets COMMAND test_presets WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

  # headless renderer for black-box calibration (calibration/calibrate.py)
  add_executable(tinyv_render tools/tinyv_render.cpp)
  target_link_libraries(tinyv_render PRIVATE tinyv_presets)
  add_test(NAME render COMMAND tinyv_render --factory 0 --chord C4,E4,G4 -o ${CMAKE_BINARY_DIR}/render_smoke.wav
           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

  if(NOT MSVC)   # the wrapper uses POSIX dirent and GCC attributes
    add_executable(test_move tests/test_move.cpp move/schwung_plugin.cpp move/BankScan.cpp)
    target_link_libraries(test_move PRIVATE tinyv_presets tinyv_movemeta)
    target_compile_options(test_move PRIVATE ${TINYV_WARNINGS})
    add_test(NAME move COMMAND test_move WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  endif()
endif()

# ---- Ableton Move module ------------------------------------------------------------------------------------------
if(TINYV_BUILD_MOVE)
  add_library(tinyv_move MODULE move/schwung_plugin.cpp move/BankScan.cpp)
  target_link_libraries(tinyv_move PRIVATE tinyv_presets tinyv_movemeta)
  target_compile_definitions(tinyv_move PRIVATE TINYV_MOVE_DSO)
  target_compile_options(tinyv_move PRIVATE ${TINYV_WARNINGS} -fvisibility=hidden -ffunction-sections -fdata-sections)
  target_link_options(tinyv_move PRIVATE -Wl,--gc-sections -Wl,-z,relro -Wl,-z,now -nostdlib++)
  set_target_properties(tinyv_move PROPERTIES PREFIX "" OUTPUT_NAME "dsp" SUFFIX ".so")
endif()
