cmake_minimum_required(VERSION 3.25)
project(ZFrameworkZuConsumer LANGUAGES CXX)

option(Z_CONSUMER_PKG_CONFIG "Use pkg-config instead of the CMake package" OFF)
add_executable(zframework-zu-consumer main.cc)
set_target_properties(zframework-zu-consumer PROPERTIES
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
if(Z_CONSUMER_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(Zu REQUIRED IMPORTED_TARGET Zu)
  target_link_libraries(zframework-zu-consumer PRIVATE PkgConfig::Zu)
else()
  find_package(ZFramework CONFIG REQUIRED COMPONENTS u)
  target_link_libraries(zframework-zu-consumer PRIVATE Z::u)
endif()

enable_testing()
add_test(NAME installed-zu COMMAND zframework-zu-consumer)
