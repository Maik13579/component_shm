cmake_minimum_required(VERSION 3.10)
project(component_shm_signal)

if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

find_package(ament_cmake REQUIRED)
find_package(Threads REQUIRED)

add_library(${PROJECT_NAME} INTERFACE)
target_compile_features(${PROJECT_NAME} INTERFACE cxx_std_17)
target_include_directories(${PROJECT_NAME} INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
target_link_libraries(${PROJECT_NAME} INTERFACE Threads::Threads)

install(TARGETS ${PROJECT_NAME} EXPORT export_${PROJECT_NAME})
install(DIRECTORY include/ DESTINATION include)
install(FILES README.md DESTINATION share/${PROJECT_NAME})

if(BUILD_TESTING)
  find_package(ament_cmake_gtest REQUIRED)
  find_package(component_shm REQUIRED)

  foreach(test_name IN ITEMS signal subscriptions concurrency)
    ament_add_gtest(test_${test_name} test/test_${test_name}.cpp TIMEOUT 30)
    target_link_libraries(test_${test_name} ${PROJECT_NAME})
  endforeach()

  ament_add_gtest(test_shm_signal test/test_shm_signal.cpp TIMEOUT 30)
  target_link_libraries(test_shm_signal ${PROJECT_NAME} component_shm::component_shm)

  # Check that invalid fan-out argument types fail for the intended reason.
  foreach(invalid_type IN ITEMS rvalue_reference move_only_value)
    try_compile(accepts_invalid_type
      "${CMAKE_CURRENT_BINARY_DIR}/compile_fail/${invalid_type}"
      "${CMAKE_CURRENT_SOURCE_DIR}/test/compile_fail/${invalid_type}.cpp"
      CMAKE_FLAGS "-DCMAKE_CXX_STANDARD=17"
      COMPILE_DEFINITIONS "-I${CMAKE_CURRENT_SOURCE_DIR}/include"
      OUTPUT_VARIABLE compile_output
    )
    if(accepts_invalid_type OR NOT compile_output MATCHES
        "Signal arguments must be copyable values or lvalue references")
      message(FATAL_ERROR "Invalid ${invalid_type} check failed:\n${compile_output}")
    endif()
  endforeach()
endif()

ament_export_targets(export_${PROJECT_NAME})
ament_export_include_directories(include)
ament_export_dependencies(Threads)
ament_package()
