cmake_minimum_required(VERSION 3.25)
project(ZFrameworkTelemetryConsumer LANGUAGES CXX)

option(Z_CONSUMER_PKG_CONFIG "Use pkg-config instead of the CMake package" OFF)
add_executable(zframework-telemetry-consumer main.cc)
set_target_properties(zframework-telemetry-consumer PROPERTIES
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
if(Z_CONSUMER_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(ZFramework REQUIRED IMPORTED_TARGET ZtcApp Zum)
  target_link_libraries(zframework-telemetry-consumer PRIVATE PkgConfig::ZFramework)
else()
  find_package(ZFramework CONFIG REQUIRED COMPONENTS tc_app um)
  target_link_libraries(zframework-telemetry-consumer PRIVATE Z::tc_app Z::um)
endif()

enable_testing()
add_test(NAME installed-telemetry COMMAND zframework-telemetry-consumer)
