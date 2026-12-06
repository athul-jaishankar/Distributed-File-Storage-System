cmake_minimum_required(VERSION 3.16)
project(distributed_storage VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# DFS_REQUIRE_GRPC=ON fails configuration if gRPC is missing (used by the
# Dockerfile). With OFF, a machine without gRPC still builds and tests the
# core library (ring, hashing, storage, stream grammar, CLI parsing).
option(DFS_REQUIRE_GRPC "Fail if gRPC/Protobuf are not found" OFF)

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)

add_compile_options(-Wall -Wextra)

# ---------------------------------------------------------------- core library
add_library(dfs_common STATIC
  src/common/status.cpp
  src/common/hashing.cpp
  src/common/json.cpp
  src/common/config.cpp
  src/common/ring.cpp
  src/common/key.cpp
  src/common/fsutil.cpp
  src/common/stream.cpp
  src/common/concurrency.cpp
  src/common/object_store.cpp
  src/common/log.cpp
)
target_include_directories(dfs_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(dfs_common PUBLIC OpenSSL::Crypto Threads::Threads)

add_library(dfs_cli_args STATIC src/client/cli_args.cpp)
target_link_libraries(dfs_cli_args PUBLIC dfs_common)

# ---------------------------------------------------------------- unit tests
enable_testing()
add_executable(unit_tests
  tests/unit/test_main.cpp
  tests/unit/test_hashing_json.cpp
  tests/unit/test_config_ring_key.cpp
  tests/unit/test_stream_store.cpp
  tests/unit/test_cli_concurrency.cpp
)
target_link_libraries(unit_tests PRIVATE dfs_common dfs_cli_args)
foreach(suite Hashing Json Config Ring Key Stream Store Fs Cli Concurrency)
  add_test(NAME unit.${suite} COMMAND unit_tests ${suite}.
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
endforeach()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
  # Independent Python implementation must agree with the C++ vectors (T02).
  add_test(NAME reference.ring_vectors
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/reference/check_vectors.py
                   ${CMAKE_CURRENT_SOURCE_DIR})
endif()

# ---------------------------------------------------------------- gRPC parts
set(DFS_HAVE_GRPC OFF)
find_package(Protobuf CONFIG QUIET)
if(NOT Protobuf_FOUND)
  find_package(Protobuf QUIET)
endif()
find_package(gRPC CONFIG QUIET)

find_program(DFS_PROTOC NAMES protoc)
find_program(DFS_GRPC_CPP_PLUGIN NAMES grpc_cpp_plugin)

if(gRPC_FOUND AND Protobuf_FOUND AND DFS_PROTOC AND DFS_GRPC_CPP_PLUGIN)
  set(DFS_HAVE_GRPC ON)
  set(DFS_GRPC_LIBS gRPC::grpc++)
  if(TARGET protobuf::libprotobuf)
    list(APPEND DFS_GRPC_LIBS protobuf::libprotobuf)
  else()
    list(APPEND DFS_GRPC_LIBS ${Protobuf_LIBRARIES})
  endif()
else()
  # Fallback for distributions that ship pkg-config files only.
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(GRPCPP IMPORTED_TARGET grpc++)
    pkg_check_modules(PROTOBUF_PC IMPORTED_TARGET protobuf)
    if(GRPCPP_FOUND AND PROTOBUF_PC_FOUND AND DFS_PROTOC AND DFS_GRPC_CPP_PLUGIN)
      set(DFS_HAVE_GRPC ON)
      set(DFS_GRPC_LIBS PkgConfig::GRPCPP PkgConfig::PROTOBUF_PC)
    endif()
  endif()
endif()

if(NOT DFS_HAVE_GRPC)
  if(DFS_REQUIRE_GRPC)
    message(FATAL_ERROR "gRPC C++ / Protobuf / protoc / grpc_cpp_plugin not found")
  endif()
  message(WARNING "gRPC not found: building and testing the core library only. "
                  "Install gRPC (see README) to build file-server and file-client.")
  return()
endif()

message(STATUS "gRPC found: building file-server, file-client and protocol-probe")

# Generate storage.pb.{h,cc} and storage.grpc.pb.{h,cc} at build time.
set(PROTO_SRC ${CMAKE_CURRENT_SOURCE_DIR}/proto/storage.proto)
set(GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${GEN_DIR})
set(GEN_SRCS
  ${GEN_DIR}/storage.pb.cc ${GEN_DIR}/storage.pb.h
  ${GEN_DIR}/storage.grpc.pb.cc ${GEN_DIR}/storage.grpc.pb.h)
add_custom_command(
  OUTPUT ${GEN_SRCS}
  COMMAND ${DFS_PROTOC}
  ARGS --proto_path=${CMAKE_CURRENT_SOURCE_DIR}/proto
       --cpp_out=${GEN_DIR}
       --grpc_out=${GEN_DIR}
       --plugin=protoc-gen-grpc=${DFS_GRPC_CPP_PLUGIN}
       ${PROTO_SRC}
  DEPENDS ${PROTO_SRC}
  COMMENT "Generating C++ code from storage.proto")

add_library(dfs_proto STATIC ${GEN_SRCS})
target_include_directories(dfs_proto PUBLIC ${GEN_DIR})
target_link_libraries(dfs_proto PUBLIC ${DFS_GRPC_LIBS})
# Generated code is not ours to fix: silence its warnings.
target_compile_options(dfs_proto PRIVATE -w)

add_library(dfs_rpc STATIC src/common/rpc_util.cpp)
target_link_libraries(dfs_rpc PUBLIC dfs_common dfs_proto)

add_executable(file-server
  src/server/main.cpp
  src/server/storage_service.cpp
  src/server/health_monitor.cpp)
target_link_libraries(file-server PRIVATE dfs_rpc)

add_executable(file-client
  src/client/main.cpp
  src/client/client_ops.cpp)
target_link_libraries(file-client PRIVATE dfs_rpc dfs_cli_args)

add_executable(protocol-probe tests/tools/protocol_probe.cpp)
target_link_libraries(protocol-probe PRIVATE dfs_rpc)

install(TARGETS file-server file-client protocol-probe RUNTIME DESTINATION bin)
