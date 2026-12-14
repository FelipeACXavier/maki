cmake_minimum_required(VERSION 3.22)

set(APPLICATION_NAME maki)

option(DEBUG "Build with debug symbols" OFF)
option(TRACE "Build with trace logs" OFF)
option(BUILD_DOC "Build documentation" ON)
option(BUILD_PLUGINS "Build plugins as part of the application" ON)
option(MAKI_PEDANTIC "Enable all warnings" OFF)
option(MAKI_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(MAKI_VERBOSE_DIAGNOSTICS "Enable detailed compiler diagnostics" OFF)
option(MAKI_BUILD_TESTS "Build MAKI tests" ON)

# Paths as configurable cache variables
set(LOCAL_QT_PATH "" CACHE PATH "Qt path on this machine")
set(LOCAL_PROJECT_PATH "" CACHE PATH "Project path on this machine")
set(BUILD_ASSET_DIR "${CMAKE_BINARY_DIR}/assets")
set(RELEASE_ASSET_DIR "${CMAKE_INSTALL_PREFIX}/assets")

set(DEPLOY_TARGET "auto" CACHE STRING "Deployment target (auto|linux|windows)")
set_property(CACHE DEPLOY_TARGET PROPERTY STRINGS auto linux windows)

# This is used to enable the resources
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE INTERNAL "")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Get QT version
file(READ "${CMAKE_SOURCE_DIR}/.qt-version" QT_VERSION_RAW)
string(STRIP "${QT_VERSION_RAW}" QT_VERSION)

message(STATUS "Using Qt version from .qt-version: ${QT_VERSION}")

project(${APPLICATION_NAME} LANGUAGES CXX)

include(CTest)

set(QT_REQUIRED_PACKAGES
  Core
  Gui
  Svg
  Widgets
  Test
  Core5Compat
  Network
  SvgWidgets
  LinguistTools
)

if(MAKI_BUILD_TESTS)
  enable_testing()
  include(FetchContent)

  set(GTEST_FETCH_OPTIONS)

  if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.24")
    list(APPEND GTEST_FETCH_OPTIONS DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  endif()

  FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
    ${GTEST_FETCH_OPTIONS}
  )
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

  # GoogleTest does not need Qt resource processing.
  set(CMAKE_AUTORCC OFF)
  FetchContent_MakeAvailable(googletest)
  # Restore Qt resource processing for subsequent targets.
  set(CMAKE_AUTORCC ON)
  include(GoogleTest)
endif()

if(MAKI_VERBOSE_DIAGNOSTICS)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(
      # Valid for both C and C++
      -fdiagnostics-color=always
      -fdiagnostics-show-caret
      -fmax-errors=3
      -fmessage-length=0

      # C++ only
      # $<$<COMPILE_LANGUAGE:CXX>:-fno-immediate-escalation>
      $<$<COMPILE_LANGUAGE:CXX>:-fdiagnostics-show-template-tree>
      $<$<COMPILE_LANGUAGE:CXX>:-ftemplate-backtrace-limit=5>
    )

  elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(
      -fcolor-diagnostics
      -ferror-limit=3
      $<$<COMPILE_LANGUAGE:CXX>:-ftemplate-backtrace-limit=5>
    )
  endif()
endif()

# Comment out to allow casting from literal string to QString
# add_compile_definitions(QT_NO_CAST_FROM_ASCII)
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
  if (CMAKE_BUILD_TYPE STREQUAL "Debug")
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


# qt_standard_project_setup(REQUIRES ${QT_VERSION})

# -----------------------------------------
# Some variables
set(PLUGINS_FOLDER ${CMAKE_BINARY_DIR}/plugins)

# -----------------------------------------
# Get the curent build type
if (DEPLOY_TARGET STREQUAL "auto")
  if (WIN32)
    set(DEPLOY_TARGET windows)
  elseif (UNIX AND NOT APPLE)
    set(DEPLOY_TARGET linux)
  else()
    message(FATAL_ERROR "Unknown deployment target")
  endif()
endif()

message(STATUS "Deploy target: ${DEPLOY_TARGET}")
message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")

if (CMAKE_TOOLCHAIN_FILE)
  message(STATUS "Using toolchain file: ${CMAKE_TOOLCHAIN_FILE}")
endif()

# -----------------------------------------
# Linux stuff
if (DEPLOY_TARGET STREQUAL "linux")
  if (UNIX AND NOT APPLE)
    # When installed, binaries will look for libs in ../lib relative to themselves
    set(CMAKE_INSTALL_RPATH "$ORIGIN/../lib")
    set(CMAKE_BUILD_WITH_INSTALL_RPATH OFF)
    set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)
  endif()
endif()

add_subdirectory(3rdparty)
add_subdirectory(app)

# Make sure the compile_commands works in the host and not in the docker
# TODO: We should make this also available on windows
if (DEPLOY_TARGET STREQUAL "linux" AND LOCAL_QT_PATH AND LOCAL_PROJECT_PATH)
  add_custom_target(patch_compile_commands ALL
    COMMAND ${CMAKE_COMMAND}
      -DINPUT="${LINUX_BUILD_DIR}/compile_commands.json"
      -DOLD="/home/ubuntu/maki"
      -DNEW="${LOCAL_PROJECT_PATH}"
      -P "${CMAKE_SOURCE_DIR}/cmake/patch_compile_commands.cmake"

    COMMAND ${CMAKE_COMMAND}
      -DINPUT="${LINUX_BUILD_DIR}/compile_commands.json"
      -DOLD="/home/ubuntu/Qt/${QT_VERSION}/gcc_64"
      -DNEW="${LOCAL_QT_PATH}"
      -P "${CMAKE_SOURCE_DIR}/cmake/patch_compile_commands.cmake"

    COMMENT "Patching compile_commands.json with local paths"

    DEPENDS ${APPLICATION_NAME}
  )
endif()
