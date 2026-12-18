cmake_minimum_required(VERSION 3.21)
project(axiom_licence_tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Test)
include(CTest)
add_executable(axiom_licence_tests
  tst_axiom_licence_manager.cpp
  ../../src/licensing/axiom_licence_manager.cpp
  ../../src/licensing/axiom_licence_manager.h
)
target_include_directories(axiom_licence_tests PRIVATE ../../src)
target_link_libraries(axiom_licence_tests PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Test)
add_test(NAME axiom_licence_tests COMMAND axiom_licence_tests)
