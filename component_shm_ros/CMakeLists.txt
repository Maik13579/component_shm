cmake_minimum_required(VERSION 3.8)
project(component_shm_ros)

if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

find_package(ament_cmake REQUIRED)
find_package(component_shm REQUIRED)
find_package(rcl_interfaces REQUIRED)
find_package(rclcpp REQUIRED)

add_library(${PROJECT_NAME} SHARED
  src/ros_shm_view.cpp
)

target_compile_features(${PROJECT_NAME} PUBLIC cxx_std_17)
target_include_directories(${PROJECT_NAME} PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
ament_target_dependencies(${PROJECT_NAME}
  component_shm
  rcl_interfaces
  rclcpp
)

install(
  TARGETS ${PROJECT_NAME}
  EXPORT export_${PROJECT_NAME}
  ARCHIVE DESTINATION lib
  LIBRARY DESTINATION lib
  RUNTIME DESTINATION bin
)

install(
  DIRECTORY include/
  DESTINATION include
)

if(BUILD_TESTING)
  find_package(ament_cmake_gtest REQUIRED)

  ament_add_gtest(test_ros_shm_view test/test_ros_shm_view.cpp)
  target_link_libraries(test_ros_shm_view ${PROJECT_NAME})
  ament_target_dependencies(test_ros_shm_view
    component_shm
    rclcpp
  )
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/ros_logs")
  set_tests_properties(test_ros_shm_view PROPERTIES
    ENVIRONMENT
      "ROS_LOG_DIR=${CMAKE_CURRENT_BINARY_DIR}/ros_logs;RMW_IMPLEMENTATION=rmw_fastrtps_cpp"
  )
endif()

ament_export_targets(export_${PROJECT_NAME} HAS_LIBRARY_TARGET)
ament_export_include_directories(include)
ament_export_dependencies(component_shm rcl_interfaces rclcpp)
ament_package()
