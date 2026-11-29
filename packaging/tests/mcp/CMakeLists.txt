cmake_minimum_required(VERSION 3.25)
project(ZFrameworkMcpConsumer LANGUAGES CXX)

option(Z_CONSUMER_PKG_CONFIG "Use pkg-config instead of the CMake package" OFF)
add_executable(zframework-mcp-consumer main.cc)
set_target_properties(zframework-mcp-consumer PROPERTIES
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
if(Z_CONSUMER_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(ZFramework REQUIRED IMPORTED_TARGET Zmcp)
  target_link_libraries(zframework-mcp-consumer PRIVATE PkgConfig::ZFramework)
else()
  find_package(ZFramework CONFIG REQUIRED COMPONENTS mcp)
  target_link_libraries(zframework-mcp-consumer PRIVATE Z::mcp)
endif()

enable_testing()
add_test(NAME installed-mcp COMMAND zframework-mcp-consumer)
