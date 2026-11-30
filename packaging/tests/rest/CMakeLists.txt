cmake_minimum_required(VERSION 3.25)
project(zofRestConsumer LANGUAGES CXX)

option(Z_CONSUMER_PKG_CONFIG "Use pkg-config instead of the CMake package" OFF)
add_executable(zof-rest-consumer main.cc)
set_target_properties(zof-rest-consumer PROPERTIES
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
if(Z_CONSUMER_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(zof REQUIRED IMPORTED_TARGET Zrest)
  target_link_libraries(zof-rest-consumer PRIVATE PkgConfig::zof)
else()
  find_package(zof CONFIG REQUIRED COMPONENTS rest)
  target_link_libraries(zof-rest-consumer PRIVATE Z::rest)
endif()

enable_testing()
add_test(NAME installed-rest COMMAND zof-rest-consumer)
