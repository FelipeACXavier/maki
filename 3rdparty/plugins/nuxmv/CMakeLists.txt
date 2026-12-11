# plugins/cppgenerator/CMakeLists.txt
cmake_minimum_required(VERSION 3.21)
set(PLUGIN_NAME nuxmv_plugin)

project(${PLUGIN_NAME})

set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# If we are building with MAKI (with BUILD_PLUGINS), then just use MAKI's settings
if (NOT BUILD_PLUGINS)
  if (MSVC)
    add_compile_options(/W4 /MP)

    if (CMAKE_BUILD_TYPE STREQUAL "Debug")
      add_compile_options(/Zi /Od)
    elseif (CMAKE_BUILD_TYPE STREQUAL "Release")
      add_compile_options(/O2)
    endif()

    find_package(Qt6 ${QT_VERSION} REQUIRED COMPONENTS
      ${QT_REQUIRED_PACKAGES}
    )
  else()
    add_compile_options(-Wall)

    if (CMAKE_BUILD_TYPE STREQUAL "Debug")
      message(STATUS "Compiling with debug symbols")
      set(LINUX_BUILD_DIR "${CMAKE_SOURCE_DIR}/build/linux/debug")
      add_compile_options(-g -O0)
    elseif (CMAKE_BUILD_TYPE STREQUAL "Release")
      message("Compiling in release version")
      set(LINUX_BUILD_DIR "${CMAKE_SOURCE_DIR}/build/linux/release")
      add_compile_options(-O2)
    endif()

    find_package(Qt6 REQUIRED COMPONENTS
      ${QT_REQUIRED_PACKAGES}
    )
  endif()
endif()

find_package(Qt6 REQUIRED COMPONENTS
  Core
  Gui
  Widgets
  Svg
)

# ==================================================================
# Plugin generator
# Set the QT plugin file and the platform file
set(JSON_FILE ${CMAKE_CURRENT_SOURCE_DIR}/src/nuxmv.json)
set(PLUGIN_FILE ${CMAKE_CURRENT_SOURCE_DIR}/${PLUGIN_NAME}.json)

add_library(${PLUGIN_NAME} SHARED
  src/nuxmv_plugin.cpp
  src/actions/generate_action.cpp
  src/actions/verify_action.cpp
  src/actions/verify_action.h
  src/actions/verification_output.cpp
  src/actions/verification_output.h

  ${JSON_FILE}
)

target_link_libraries(${PLUGIN_NAME} PRIVATE
  Qt6::Core
  Qt6::Gui
  Qt6::Widgets
  Qt6::Svg
  libcpphelpers
  libmaki
  libkoda
)

target_include_directories(${PLUGIN_NAME}
  PRIVATE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

include(${CMAKE_SOURCE_DIR}/3rdparty/maki-sdk/cmake/maki-plugin.cmake)

maki_stage_plugin(
    PLUGIN_ID ${PLUGIN_NAME}
    TARGET ${PLUGIN_NAME}
    METADATA ${PLUGIN_FILE}
    ASSET_DIR ${CMAKE_CURRENT_SOURCE_DIR}/assets
  )

option(MAKI_NUXMV_BUILD_TESTS "Build NuXMV verification output tests" OFF)
if(MAKI_NUXMV_BUILD_TESTS)
  enable_testing()
  add_executable(nuxmv_verification_output_tests
    tests/test_verification_output.cpp
    src/actions/verification_output.cpp
  )
  target_include_directories(nuxmv_verification_output_tests PRIVATE src)
  add_test(NAME nuxmv_verification_output_tests COMMAND nuxmv_verification_output_tests)
endif()
