if(MSVC)
  add_definitions(-D_WIN32_WINNT=0x600)
endif()

find_package(Threads REQUIRED)

option(protobuf_MODULE_COMPATIBLE TRUE)
find_package(Protobuf CONFIG REQUIRED)
message(STATUS "Using protobuf ${Protobuf_VERSION}")

set(_PROTOBUF_LIBPROTOBUF protobuf::libprotobuf)
set(_REFLECTION gRPC::grpc++_reflection)
set(_GRPC_GRPCPP gRPC::grpc++)
find_program(_PROTOBUF_PROTOC protoc)
find_package(gRPC CONFIG REQUIRED)
find_program(_GRPC_CPP_PLUGIN_EXECUTABLE grpc_cpp_plugin)
message(STATUS "Using gRPC: " ${gRPC_VERSION})
message(STATUS "Protobuf protoc path: " ${_PROTOBUF_PROTOC})
message(STATUS "gRPC plugin path: " ${_GRPC_CPP_PLUGIN_EXECUTABLE})
message(STATUS "Using CMAKE_CURRENT_BINARY_DIR: ${CMAKE_CURRENT_BINARY_DIR}")


function(add_proto_library TARGET_NAME)
    # 解析传入的参数（多个proto文件路径）
    set(proto_files ${ARGN})
    
    # 初始化变量
    set(all_proto_srcs "")
    set(all_proto_hdrs "")
    set(all_grpc_srcs "")
    set(all_grpc_hdrs "")
    set(proto_include_dirs "")
    
    # 处理每个proto文件
    foreach(proto_file ${proto_files})
        # 获取proto文件的绝对路径和目录
        get_filename_component(proto_abs "${proto_file}" ABSOLUTE)
        get_filename_component(proto_path "${proto_abs}" PATH)
        get_filename_component(proto_name "${proto_abs}" NAME_WE)
        
        message(STATUS "Processing proto file: ${proto_abs}")
        message(STATUS "Proto path: ${proto_path}")
        message(STATUS "Proto base name: ${proto_name}")
        
        # 设置生成的文件路径
        set(proto_srcs "${CMAKE_CURRENT_BINARY_DIR}/${proto_name}.pb.cc")
        set(proto_hdrs "${CMAKE_CURRENT_BINARY_DIR}/${proto_name}.pb.h")
        set(grpc_srcs "${CMAKE_CURRENT_BINARY_DIR}/${proto_name}.grpc.pb.cc")
        set(grpc_hdrs "${CMAKE_CURRENT_BINARY_DIR}/${proto_name}.grpc.pb.h")
        
        # 收集所有生成的文件
        list(APPEND all_proto_srcs ${proto_srcs})
        list(APPEND all_proto_hdrs ${proto_hdrs})
        list(APPEND all_grpc_srcs ${grpc_srcs})
        list(APPEND all_grpc_hdrs ${grpc_hdrs})
        list(APPEND proto_include_dirs ${proto_path})
        
        # 生成proto和grpc文件
        add_custom_command(
            OUTPUT "${proto_srcs}" "${proto_hdrs}" "${grpc_srcs}" "${grpc_hdrs}"
            COMMAND ${_PROTOBUF_PROTOC}
            ARGS --grpc_out "${CMAKE_CURRENT_BINARY_DIR}"
                 --cpp_out "${CMAKE_CURRENT_BINARY_DIR}"
                 -I "${proto_path}"
                 --plugin=protoc-gen-grpc="${_GRPC_CPP_PLUGIN_EXECUTABLE}"
                 "${proto_abs}"
            DEPENDS "${proto_abs}"
        )
    endforeach()
    
    # 去重包含目录
    list(REMOVE_DUPLICATES proto_include_dirs)
    
    # 包含生成的头文件目录
    include_directories("${CMAKE_CURRENT_BINARY_DIR}")
    
    # 添加所有proto文件的包含路径
    foreach(include_dir ${proto_include_dirs})
        include_directories("${include_dir}")
    endforeach()
    
    # 创建库
    add_library(${TARGET_NAME} STATIC
        ${all_grpc_srcs}
        ${all_grpc_hdrs}
        ${all_proto_srcs}
        ${all_proto_hdrs}
    )
    
    # 链接依赖库
    target_link_libraries(${TARGET_NAME}
        absl::check
        gRPC::grpc++
        gRPC::grpc++_reflection
        protobuf::libprotobuf   
    )

endfunction()