cmake_minimum_required(VERSION 3.16)
project(body_controller LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)

set(CMAKE_PREFIX_PATH "${CMAKE_PREFIX_PATH}" ${PROJECT_SOURCE_DIR}/../../deps/${CMAKE_SYSTEM_PROCESSOR}/grpc)

include(protos/grpc_tools.cmake)
find_package(Eigen3 REQUIRED) 
find_package(Threads REQUIRED)
include_directories(${PROJECT_SOURCE_DIR}/../../deps/${CMAKE_SYSTEM_PROCESSOR}/tomlplusplus/include)

add_proto_library(lrc.lite_controller "${PROJECT_SOURCE_DIR}/protos/lite_controller.proto")

add_executable(body_controller src/body_controller.cpp)
target_link_libraries(body_controller 
  lrc.lite_controller 
  Eigen3::Eigen
  Threads::Threads
)
set_target_properties(body_controller
    PROPERTIES INSTALL_RPATH
    ${PROJECT_SOURCE_DIR}/../../deps/${CMAKE_SYSTEM_PROCESSOR}/grpc/lib)

install(TARGETS body_controller RUNTIME DESTINATION lib/${PROJECT_NAME})


