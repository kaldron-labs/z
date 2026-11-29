cmake_minimum_required(VERSION 3.25)
project(ZFrameworkHttpConsumer LANGUAGES CXX)

option(Z_CONSUMER_PKG_CONFIG "Use pkg-config instead of the CMake package" OFF)
add_executable(zframework-http-consumer main.cc)
set_target_properties(zframework-http-consumer PROPERTIES
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
if(Z_CONSUMER_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(ZFramework REQUIRED IMPORTED_TARGET Zhttp)
  target_link_libraries(zframework-http-consumer PRIVATE PkgConfig::ZFramework)
else()
  find_package(ZFramework CONFIG REQUIRED COMPONENTS http)
  target_link_libraries(zframework-http-consumer PRIVATE Z::http)
endif()

enable_testing()
add_test(NAME installed-http COMMAND zframework-http-consumer)
