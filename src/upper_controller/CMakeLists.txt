cmake_minimum_required(VERSION 3.16)
project(upper_controller LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)

set(CMAKE_PREFIX_PATH "${CMAKE_PREFIX_PATH}" ${PROJECT_SOURCE_DIR}/../../deps/${CMAKE_SYSTEM_PROCESSOR}/grpc)

include(protos/grpc_tools.cmake)
find_package(Eigen3 REQUIRED) 
find_package(Threads REQUIRED)
include_directories(${PROJECT_SOURCE_DIR}/../../deps/${CMAKE_SYSTEM_PROCESSOR}/tomlplusplus/include)

add_proto_library(lrc.upper_controller "${PROJECT_SOURCE_DIR}/protos/upper_controller.proto")

add_executable(upper_controller_lite src/upper_controller_no_ros.cpp)
target_link_libraries(upper_controller_lite 
  lrc.upper_controller 
  Eigen3::Eigen
  Threads::Threads
)
set_target_properties(upper_controller_lite
    PROPERTIES INSTALL_RPATH
    ${PROJECT_SOURCE_DIR}/../../deps/${CMAKE_SYSTEM_PROCESSOR}/grpc/lib)

install(TARGETS upper_controller_lite RUNTIME DESTINATION lib/${PROJECT_NAME})


