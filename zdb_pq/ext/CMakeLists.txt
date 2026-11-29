find_program(Z_PG_CONFIG NAMES pg_config REQUIRED)
find_program(Z_PGXS_MAKE NAMES gmake make REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
execute_process(COMMAND "${Z_PG_CONFIG}" --pgxs
  OUTPUT_VARIABLE pgxs OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT EXISTS "${pgxs}")
  message(FATAL_ERROR "PostgreSQL server development files are missing: ${pgxs}")
endif()
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/pguint128/Makefile")
  message(FATAL_ERROR "Initialize the pinned pguint128 submodule before building PostgreSQL extensions")
endif()

foreach(extension IN ITEMS pguint128 libz)
  set(source "${CMAKE_CURRENT_SOURCE_DIR}/${extension}")
  set(stage "${CMAKE_CURRENT_BINARY_DIR}/${extension}")
  file(GLOB input_files RELATIVE "${source}" CONFIGURE_DEPENDS
    "${source}/*.c" "${source}/*.h" "${source}/*.sql" "${source}/*.control"
    "${source}/test/expected/*.out" "${source}/test/sql/*.sql")
  list(FILTER input_files EXCLUDE REGEX "(^|/)(operators\\.(c|sql)|[^/]+--[0-9]+\\.sql)$")
  list(APPEND input_files Makefile)
  if(extension STREQUAL "pguint128")
    list(APPEND input_files generate.py)
  endif()
  foreach(input IN LISTS input_files)
    configure_file("${source}/${input}" "${stage}/${input}" COPYONLY)
  endforeach()
endforeach()

set(make "${Z_PGXS_MAKE}" "PG_CONFIG=${Z_PG_CONFIG}" "CC=${CMAKE_C_COMPILER}")
set(uint_stage "${CMAKE_CURRENT_BINARY_DIR}/pguint128")
set(libz_stage "${CMAKE_CURRENT_BINARY_DIR}/libz")
set(uint_make ${make} -C "${uint_stage}" "PYTHON=${Python3_EXECUTABLE}")
set(libz_make ${make} -C "${libz_stage}"
  "ZU_SRCDIR=${PROJECT_SOURCE_DIR}/zu/src" "ZU_LIBS=\"$<TARGET_FILE:Zu>\"")
add_custom_target(zdb-pgxs ALL
  COMMAND ${uint_make} operators.c
  COMMAND ${uint_make} all
  COMMAND ${libz_make} all
  DEPENDS ZdbPQ Zu
  VERBATIM)
add_custom_target(zdb-pgxs-installcheck
  COMMAND ${uint_make} installcheck
  COMMAND ${libz_make} installcheck
  DEPENDS zdb-pgxs
  VERBATIM)

configure_file(install-pgxs.cmake.in install-pgxs.cmake @ONLY)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/install-pgxs-$<CONFIG>.cmake"
  INPUT "${CMAKE_CURRENT_BINARY_DIR}/install-pgxs.cmake")
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/install-pgxs-$<CONFIG>.cmake"
  EXCLUDE_FROM_ALL COMPONENT zdb-pgxs)
