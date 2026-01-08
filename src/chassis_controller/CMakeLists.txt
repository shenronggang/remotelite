cmake_minimum_required(VERSION 3.16)
project(chassis_controller LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)

set(CMAKE_PREFIX_PATH "${CMAKE_PREFIX_PATH}" ${PROJECT_SOURCE_DIR}/../../deps/${CMAKE_SYSTEM_PROCESSOR}/grpc)

include(protos/grpc_tools.cmake)
find_package(Threads REQUIRED)
find_package(Protobuf CONFIG REQUIRED)
find_package(gRPC CONFIG REQUIRED)
include_directories(${PROJECT_SOURCE_DIR}/../../deps/${CMAKE_SYSTEM_PROCESSOR}/tomlplusplus/include)

add_proto_library(lrc.chassis_controller "${PROJECT_SOURCE_DIR}/protos/chassis_controller.proto")
add_executable(chassis_controller_noros 
  src/puwei_recv.cpp
  src/chassis_control.cpp
)
target_link_libraries(chassis_controller_noros
  Threads::Threads
  lrc.chassis_controller
  protobuf::libprotobuf
  gRPC::grpc++
  gRPC::grpc++_reflection
  chassis_driver
)
target_include_directories(chassis_controller_noros PRIVATE include)
target_link_directories(chassis_controller_noros PRIVATE ${PROJECT_SOURCE_DIR}/lib)
set_target_properties(chassis_controller_noros
    PROPERTIES INSTALL_RPATH
    "${PROJECT_SOURCE_DIR}/../../deps/${CMAKE_SYSTEM_PROCESSOR}/grpc/lib:${PROJECT_SOURCE_DIR}/lib")
install(TARGETS chassis_controller_noros RUNTIME DESTINATION lib/${PROJECT_NAME})

