set(pin cd3456a5c437bb542d9af2a37778ec7941dc05a5)
set(repo "${CMAKE_CURRENT_SOURCE_DIR}/openpgm")
set(src "${repo}/openpgm/pgm")
if(NOT EXISTS "${src}/configure.ac")
  message(FATAL_ERROR "Run git submodule update --init -- zmq_pgm/ext/openpgm")
endif()
find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${repo}" rev-parse HEAD
  OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT head STREQUAL pin)
  message(FATAL_ERROR "Expected OpenPGM ${pin}. Run git submodule update --init -- zmq_pgm/ext/openpgm")
endif()
find_program(autoreconf autoreconf REQUIRED)
find_program(make NAMES gmake make REQUIRED)
find_program(pkgconfig pkg-config REQUIRED)
set(stage "${CMAKE_CURRENT_BINARY_DIR}/${CMAKE_SYSTEM_PROCESSOR}-${CMAKE_BUILD_TYPE}")
set(headers atomic engine error gsi if in list macros mem messages msgv packet
  pgm skbuff socket time tsi types version winint wininttypes zinttypes)
set(prefix "${stage}/install")
set(lib "${prefix}/lib/libpgm.so")
set(inc "${prefix}/include/pgm-5.3")
file(MAKE_DIRECTORY "${inc}")
list(TRANSFORM headers PREPEND "${inc}/pgm/")
list(TRANSFORM headers APPEND ".h")
string(TOUPPER "${CMAKE_BUILD_TYPE}" config)
add_custom_command(OUTPUT "${stage}/done"
  BYPRODUCTS "${lib}" "${prefix}/lib/libpgm-5.3.so.0" "${prefix}/lib/libpgm-5.3.so.0.0.128" ${headers}
  COMMAND "${CMAKE_COMMAND}" "-Dsrc=${src}" "-Dstage=${stage}" "-Dprefix=${prefix}"
    "-Dpin=${pin}" "-Dgit=${GIT_EXECUTABLE}" "-Dcc=${CMAKE_C_COMPILER}" "-Dcflags=${CMAKE_C_FLAGS} ${CMAKE_C_FLAGS_${config}}"
    "-Dautoreconf=${autoreconf}" "-Dmake=${make}" "-Dpkgconfig=${pkgconfig}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/build-openpgm.cmake"
  DEPENDS openpgm.patch CMakeLists.txt build-openpgm.cmake "${src}/configure.ac" "${CMAKE_C_COMPILER}"
  COMMENT "Building OpenPGM ${pin}" VERBATIM)
add_custom_target(openpgm-build DEPENDS "${stage}/done")
add_library(OpenPGM SHARED IMPORTED GLOBAL)
set_target_properties(OpenPGM PROPERTIES IMPORTED_LOCATION "${lib}"
  INTERFACE_INCLUDE_DIRECTORIES "${inc}")
add_dependencies(OpenPGM openpgm-build)
install(FILES "${prefix}/lib/libpgm-5.3.so.0" "${prefix}/lib/libpgm-5.3.so.0.0.128"
  DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT mq_pgm)
install(FILES openpgm.patch "${src}/COPYING" "${src}/LICENSE"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/zof/zmq_pgm" COMPONENT mq_pgm)
