include_guard(GLOBAL)

function(z_require_canonical_flatbuffers)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(ZFlatBuffers REQUIRED IMPORTED_TARGET GLOBAL flatbuffers>=24)
  if(NOT Z_CANONICAL_FLATC AND DEFINED ENV{FLATC})
    set(Z_CANONICAL_FLATC "$ENV{FLATC}")
  endif()
  find_program(Z_CANONICAL_FLATC NAMES flatc REQUIRED NO_CMAKE_FIND_ROOT_PATH)
  execute_process(COMMAND "${Z_CANONICAL_FLATC}" --version
    OUTPUT_VARIABLE version OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  if(NOT version MATCHES "^flatc version ([0-9]+)\\." OR CMAKE_MATCH_1 LESS 24)
    message(FATAL_ERROR "FlatBuffers interop requires a host flatc version 24 or newer (found ${version})")
  endif()
  set(Z_CANONICAL_FLATC "${Z_CANONICAL_FLATC}" PARENT_SCOPE)
endfunction()

function(z_canonical_flatbuffers_header schema)
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${schema}_generated.h"
    COMMAND "${Z_CANONICAL_FLATC}" --cpp --cpp-std c++17 -o "${CMAKE_CURRENT_BINARY_DIR}"
      "${CMAKE_CURRENT_SOURCE_DIR}/${schema}.fbs"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${schema}.fbs" "${Z_CANONICAL_FLATC}"
    VERBATIM)
endfunction()
