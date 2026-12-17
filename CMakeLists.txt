cmake_minimum_required(VERSION 3.16)
project(ros2_imageView LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt5 REQUIRED COMPONENTS Widgets)
find_package(rclcpp REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs videoio)
find_package(Threads REQUIRED)

add_executable(ros2_imageView
  src/main.cpp
  src/main_window.cpp
  src/main_window.h
  src/layout.cpp
  src/layout.h
  src/ros_node.cpp
  src/ros_node.h
  src/image_pane.cpp
  src/image_pane.h
  src/video_recorder.cpp
  src/video_recorder.h
)

target_link_libraries(ros2_imageView PRIVATE
  Qt5::Widgets
  rclcpp::rclcpp
  ${sensor_msgs_TARGETS}
  ${OpenCV_LIBS}
  Threads::Threads
)

install(TARGETS ros2_imageView DESTINATION lib/${PROJECT_NAME})
