cmake_minimum_required(VERSION 3.16)
project(koda_yasmin_runtime LANGUAGES CXX)

find_package(ament_cmake REQUIRED)
find_package(yasmin REQUIRED)
find_package(Threads REQUIRED)

add_library(${PROJECT_NAME} src/lifecycle_state.cpp src/bound_operation.cpp src/composite_operations.cpp src/parallel_operation.cpp src/handler_operation.cpp src/message_event_bus.cpp src/message_handler_operation.cpp)
target_compile_features(${PROJECT_NAME} PUBLIC cxx_std_20)
target_include_directories(${PROJECT_NAME} PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<INSTALL_INTERFACE:include/${PROJECT_NAME}>")
ament_target_dependencies(${PROJECT_NAME} yasmin)
target_link_libraries(${PROJECT_NAME} PUBLIC Threads::Threads)

install(TARGETS ${PROJECT_NAME}
  EXPORT export_${PROJECT_NAME}
  ARCHIVE DESTINATION lib
  LIBRARY DESTINATION lib
  RUNTIME DESTINATION bin)
install(DIRECTORY include/ DESTINATION include/${PROJECT_NAME})

if(BUILD_TESTING)
  add_executable(test_message_handler_operation test/message_handler_operation_test.cpp)
  target_link_libraries(test_message_handler_operation PRIVATE ${PROJECT_NAME})
  add_test(NAME message_handler_operation COMMAND test_message_handler_operation)
  add_executable(test_handler_operation test/handler_operation_test.cpp)
  target_link_libraries(test_handler_operation PRIVATE ${PROJECT_NAME})
  add_test(NAME handler_operation COMMAND test_handler_operation)
  add_executable(test_parallel_operation test/parallel_operation_test.cpp)
  target_link_libraries(test_parallel_operation PRIVATE ${PROJECT_NAME})
  add_test(NAME parallel_operation COMMAND test_parallel_operation)
  enable_testing()
  add_executable(test_lifecycle_state test/lifecycle_state_test.cpp)
  target_link_libraries(test_lifecycle_state PRIVATE ${PROJECT_NAME})
  add_test(NAME lifecycle_state COMMAND test_lifecycle_state)

  add_executable(test_composite_operations test/composite_operations_test.cpp)
  target_link_libraries(test_composite_operations PRIVATE ${PROJECT_NAME})
  add_test(NAME composite_operations COMMAND test_composite_operations)

  add_executable(test_bound_operation test/bound_operation_test.cpp)
  target_link_libraries(test_bound_operation PRIVATE ${PROJECT_NAME})
  add_test(NAME bound_operation COMMAND test_bound_operation)

endif()

ament_export_targets(export_${PROJECT_NAME} HAS_LIBRARY_TARGET)
ament_export_dependencies(yasmin)
ament_package()
