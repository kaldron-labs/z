cmake_minimum_required(VERSION 3.25)
project(zofGtkConsumer LANGUAGES CXX)

option(Z_CONSUMER_PKG_CONFIG "Use pkg-config instead of the CMake package" OFF)
add_executable(zof-gtk-consumer main.cc)
set_target_properties(zof-gtk-consumer PROPERTIES
  CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
if(Z_CONSUMER_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(ZGtk REQUIRED IMPORTED_TARGET ZGtk)
  target_link_libraries(zof-gtk-consumer PRIVATE PkgConfig::ZGtk)
else()
  find_package(zof CONFIG REQUIRED COMPONENTS gtk)
  target_link_libraries(zof-gtk-consumer PRIVATE Z::gtk)
endif()

enable_testing()
add_test(NAME installed-gtk COMMAND zof-gtk-consumer)
