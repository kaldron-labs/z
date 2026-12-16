cmake_minimum_required(VERSION 3.25)
project(zofZuConsumer LANGUAGES C CXX)

option(Z_CONSUMER_PKG_CONFIG "Use pkg-config instead of the CMake package" OFF)
add_executable(zof-zu-consumer main.c)
set_target_properties(zof-zu-consumer PROPERTIES
  C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS ON)
if(Z_CONSUMER_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(Zu REQUIRED IMPORTED_TARGET Zu)
  target_link_libraries(zof-zu-consumer PRIVATE PkgConfig::Zu)
else()
  find_package(zof CONFIG REQUIRED COMPONENTS u)
  target_link_libraries(zof-zu-consumer PRIVATE Z::u)
endif()

enable_testing()
add_test(NAME installed-zu COMMAND zof-zu-consumer)
