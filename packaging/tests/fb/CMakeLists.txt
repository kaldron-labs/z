cmake_minimum_required(VERSION 3.25)
project(zofFlatBufferConsumer LANGUAGES CXX)

option(Z_CONSUMER_PKG_CONFIG "Use pkg-config instead of the CMake package" OFF)
find_program(ZFLATC NAMES zflatc REQUIRED NO_CMAKE_FIND_ROOT_PATH)
set(schema "${CMAKE_CURRENT_BINARY_DIR}/record")
add_custom_command(OUTPUT "${schema}.hh" "${schema}.cc"
  COMMAND "${ZFLATC}" "${CMAKE_CURRENT_SOURCE_DIR}/record.fbs" -o "${schema}"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/record.fbs" "${ZFLATC}"
  VERBATIM)
add_executable(zof-flatbuffer-consumer main.cc "${schema}.hh" "${schema}.cc")
target_include_directories(zof-flatbuffer-consumer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(zof-flatbuffer-consumer PROPERTIES
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
if(Z_CONSUMER_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(zof REQUIRED IMPORTED_TARGET Zfb)
  target_link_libraries(zof-flatbuffer-consumer PRIVATE PkgConfig::zof)
else()
  find_package(zof CONFIG REQUIRED COMPONENTS fb)
  target_link_libraries(zof-flatbuffer-consumer PRIVATE Z::fb)
endif()
enable_testing()
add_test(NAME installed-flatbuffer COMMAND zof-flatbuffer-consumer)
