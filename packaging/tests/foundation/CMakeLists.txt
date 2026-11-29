cmake_minimum_required(VERSION 3.25)
project(ZFrameworkFoundationConsumer LANGUAGES CXX)

option(Z_CONSUMER_PKG_CONFIG "Use pkg-config instead of the CMake package" OFF)
add_executable(zframework-foundation-consumer main.cc)
set_target_properties(zframework-foundation-consumer PROPERTIES
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
if(Z_CONSUMER_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(ZFramework REQUIRED IMPORTED_TARGET Zv)
  target_link_libraries(zframework-foundation-consumer PRIVATE PkgConfig::ZFramework)
else()
  find_package(ZFramework CONFIG REQUIRED COMPONENTS u m t e f i v)
  target_link_libraries(zframework-foundation-consumer PRIVATE Z::v)
endif()

configure_file(sample.cf sample.cf COPYONLY)
enable_testing()
add_test(NAME installed-foundation COMMAND zframework-foundation-consumer)
