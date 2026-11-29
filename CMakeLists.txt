cmake_minimum_required(VERSION 3.25)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" Z_VERSION LIMIT_COUNT 1)
project(ZFramework VERSION "${Z_VERSION}" LANGUAGES C CXX)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS VERSION)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_CURRENT_BINARY_DIR)
  message(FATAL_ERROR "Configure Z in a separate build directory")
endif()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT MINGW)
  message(FATAL_ERROR "Z requires Linux or MinGW-w64")
endif()
if(Z_CONFIG_TARGET AND NOT Z_CONFIG_TARGET STREQUAL CMAKE_SYSTEM_NAME)
  message(FATAL_ERROR "The toolchain targets ${CMAKE_SYSTEM_NAME}; zconfig selected ${Z_CONFIG_TARGET}")
endif()
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
  message(FATAL_ERROR "Z requires GCC or Clang with the GNU driver")
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CheckCXXSourceCompiles)
include(cmake/ZComponents.cmake)
include(cmake/ZDependencies.cmake)
include(cmake/ZTargets.cmake)
include(cmake/ZTests.cmake)

set(Z_CMAKE_MAKE_MODE "$ENV{Z_CMAKE_MAKE_MODE}")
if(Z_CMAKE_MAKE_MODE AND (CMAKE_CROSSCOMPILING OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux"))
  message(FATAL_ERROR "The GNU Make entry points require a native Linux build")
endif()

set(Z_COMPONENTS foundation CACHE STRING "Z components or bundles (semicolon-separated)")
set(Z_DISABLED_COMPONENTS "" CACHE STRING "Components that must remain disabled")
set(Z_TEST_MODULES "" CACHE STRING "Modules whose unit tests are available")
set(Z_INTEGRATION_MODULES "" CACHE STRING "Modules whose integration suites are available")
set(Z_INTEROP_MODULES "" CACHE STRING "Modules whose interoperability suites are available")
set(Z_EXAMPLE_MODULES "" CACHE STRING "Modules whose examples are available")
set(Z_BENCHMARK_MODULES "" CACHE STRING "Modules whose benchmarks are available")
set(Z_BUILD_PROFILE consumer CACHE STRING "Available roles for selected Z components")
set_property(CACHE Z_BUILD_PROFILE PROPERTY STRINGS consumer contributor integration interoperability benchmark)
set(Z_CPU_BASELINE "" CACHE STRING "CPU architecture passed to -march")
option(Z_TLS_BROTLI "Enable Brotli TLS certificate compression" OFF)
option(Z_PGXS_EXTENSIONS "Build the native PostgreSQL server extensions" OFF)
option(Z_ASAN "Instrument Z libraries and tests with AddressSanitizer" OFF)
option(Z_DEBIAN_PACKAGES "Generate split Debian packages with CPack" OFF)
set(Z_BUILD_TOOLS_DIR "" CACHE PATH "Host build tree with runnable Z code generators for cross builds")
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)

check_cxx_source_compiles([=[
  #include <bit>
  static_assert(std::bit_width(16u) == 5);
  struct Probe { int f(this const Probe &) { return 0; } };
  int main() { __int128 value = 0; return int(value) + Probe{}.f(); }
]=] Z_HAVE_REQUIRED_CXX23)
if(NOT Z_HAVE_REQUIRED_CXX23)
  message(FATAL_ERROR "Z requires GNU C++23, explicit object parameters and __int128")
endif()

if(NOT Z_CPU_BASELINE)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$")
    set(Z_CPU_BASELINE x86-64)
  elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    set(Z_CPU_BASELINE armv8-a)
  endif()
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(ZBuildDebug 1)
else()
  set(ZBuildDebug 0)
endif()
option(Z_NET_FILTER "Enable Zi network filtering" "${ZBuildDebug}")
option(Z_QUIC_QLOG "Enable QUIC qlog" "${ZBuildDebug}")
if(Z_NET_FILTER)
  set(ZiMultiplexFilter 1)
else()
  set(ZiMultiplexFilter 0)
endif()
if(Z_QUIC_QLOG)
  set(ZquicQlog 1)
else()
  set(ZquicQlog 0)
endif()

z_resolve_components(Z_RESOLVED_COMPONENTS)
if(Z_PGXS_EXTENSIONS AND (NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_CROSSCOMPILING OR
    NOT "db_pq" IN_LIST Z_RESOLVED_COMPONENTS))
  message(FATAL_ERROR "Z_PGXS_EXTENSIONS requires a native Linux build with the db_pq component")
endif()
message(STATUS "Z components: ${Z_COMPONENTS} -> ${Z_RESOLVED_COMPONENTS}")
configure_file(packaging/build-info.tsv.in "${PROJECT_BINARY_DIR}/ZBuildInfo.tsv" @ONLY)
z_find_dependencies("${Z_RESOLVED_COMPONENTS}" "${Z_TLS_BROTLI}")
if("tls" IN_LIST Z_RESOLVED_COMPONENTS)
  z_check_crypto_provider()
endif()

set(Z_BUILD_INCLUDE "${PROJECT_BINARY_DIR}/include")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
configure_file(zu/src/ZBuildConfig.hh.in "${Z_BUILD_INCLUDE}/zlib/ZBuildConfig.hh" @ONLY)
set(Z_VMAJOR "${PROJECT_VERSION_MAJOR}")
set(Z_VMINOR "${PROJECT_VERSION_MINOR}")
set(Z_VPATCH "${PROJECT_VERSION_PATCH}")
configure_file(zu/src/ZVersion.hh.in "${Z_BUILD_INCLUDE}/zlib/ZVersion.hh" @ONLY)
install(FILES "${Z_BUILD_INCLUDE}/zlib/ZBuildConfig.hh" "${Z_BUILD_INCLUDE}/zlib/ZVersion.hh"
  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/zlib" COMPONENT development)

foreach(Z_COMPONENT IN LISTS Z_RESOLVED_COMPONENTS)
  if(DEFINED Z_BINARY_${Z_COMPONENT})
    add_subdirectory("${Z_SOURCE_${Z_COMPONENT}}" "${Z_BINARY_${Z_COMPONENT}}")
  elseif(DEFINED Z_SOURCE_${Z_COMPONENT})
    add_subdirectory("${Z_SOURCE_${Z_COMPONENT}}")
  else()
    add_subdirectory(z${Z_COMPONENT}/src)
  endif()
endforeach()
enable_testing()
z_add_selected_roles()

set(Z_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/ZFramework")
if(NOT WIN32 AND CMAKE_INSTALL_LIBDIR STREQUAL "lib64")
  # CMake's prefix search uses lib64 only on platforms that enable it.
  set(Z_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_DATADIR}/cmake/ZFramework")
endif()
configure_package_config_file(cmake/ZFrameworkConfig.cmake.in
  "${PROJECT_BINARY_DIR}/ZFrameworkConfig.cmake"
  INSTALL_DESTINATION "${Z_CMAKE_INSTALL_DIR}"
  PATH_VARS CMAKE_INSTALL_LIBDIR)
write_basic_package_version_file("${PROJECT_BINARY_DIR}/ZFrameworkConfigVersion.cmake"
  COMPATIBILITY ExactVersion)
get_property(libraries GLOBAL PROPERTY Z_PACKAGE_LIBRARIES)
list(JOIN libraries "" libraries)
file(GENERATE OUTPUT "${PROJECT_BINARY_DIR}/ZFrameworkLibraries.tsv" CONTENT "${libraries}")
install(EXPORT ZFrameworkTargets NAMESPACE Z:: DESTINATION "${Z_CMAKE_INSTALL_DIR}"
  COMPONENT development)
install(FILES cmake/ZDependencies.cmake
  "${PROJECT_BINARY_DIR}/ZFrameworkConfig.cmake"
  "${PROJECT_BINARY_DIR}/ZFrameworkConfigVersion.cmake"
  "${PROJECT_BINARY_DIR}/ZFrameworkLibraries.tsv"
  DESTINATION "${Z_CMAKE_INSTALL_DIR}" COMPONENT development)
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/zframework"
  COMPONENT development)
if(Z_DEBIAN_PACKAGES)
  include(packaging/debian/Debian.cmake)
endif()
