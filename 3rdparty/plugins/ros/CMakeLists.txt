# plugins/cppgenerator/CMakeLists.txt
cmake_minimum_required(VERSION 3.21)
set(PLUGIN_NAME ros_plugin)

project(${PLUGIN_NAME})

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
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
  Widgets
)

# ==================================================================
# Plugin generator
# Set the QT plugin file and the platform file
set(JSON_FILE ${CMAKE_CURRENT_SOURCE_DIR}/src/ros.json)
set(PLUGIN_FILE ${CMAKE_CURRENT_SOURCE_DIR}/${PLUGIN_NAME}.json)

add_library(${PLUGIN_NAME} SHARED
  src/ros_plugin.cpp
  src/actions/ros_build.cpp
  src/actions/ros_copy.cpp
  src/actions/ros_launch.cpp
  src/tools/ros_parameter_widget.cpp
  src/tools/ros_parameter_widget.h
  src/tools/ros_graph_widget.cpp
  src/tools/ros_graph_widget.h
  src/tools/ros_graph_model.cpp
  src/tools/ros_graph_model.h
  src/tools/ros_point_capture_widget.cpp
  src/tools/ros_point_capture_widget.h
  src/tools/ros_tools.qrc

  ${JSON_FILE}
)

if(MAKI_WITH_ROS)
  find_package(ament_index_cpp QUIET)
endif()
if(ament_index_cpp_FOUND)
  target_compile_definitions(${PLUGIN_NAME}
    PRIVATE RUN_NATIVE=1
  )
else()
  message(STATUS "ROS package discovery disabled")
endif()

# rclcpp is optional, just like ament_index_cpp. Native environments use a
# persistent C++ backend when both ROS packages expose their imported targets.
option(MAKI_ROS_WITH_RCLCPP "Use the optional native ROS tools backend" ON)
if(MAKI_WITH_ROS AND MAKI_ROS_WITH_RCLCPP AND ament_index_cpp_FOUND)
  find_package(rclcpp QUIET)
  find_package(rcl_interfaces QUIET)
  if(rclcpp_FOUND AND rcl_interfaces_FOUND AND TARGET rclcpp::rclcpp AND TARGET rcl_interfaces::rcl_interfaces__rosidl_typesupport_cpp)
    target_sources(${PLUGIN_NAME} PRIVATE
      src/tools/ros_cpp_graph.h
      src/tools/ros_cpp_graph.cpp
      src/tools/ros_cpp_parameter_backend.h
      src/tools/ros_cpp_parameter_backend.cpp
      src/tools/ros_cpp_parameter_values.h
      src/tools/ros_cpp_parameter_values.cpp
    )
    target_compile_definitions(${PLUGIN_NAME} PRIVATE MAKI_HAS_RCLCPP=1)
    target_link_libraries(${PLUGIN_NAME} PRIVATE
      rclcpp::rclcpp
      rcl_interfaces::rcl_interfaces__rosidl_typesupport_cpp
    )
    message(STATUS "ROS parameter backend: rclcpp (Python fallback available)")
  else()
    message(STATUS "ROS parameter backend: rclpy (rclcpp/rcl_interfaces unavailable)")
  endif()
else()
  message(STATUS "ROS parameter backend: rclpy")
endif()


target_link_libraries(${PLUGIN_NAME} PRIVATE
  Qt6::Core
  Qt6::Widgets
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
