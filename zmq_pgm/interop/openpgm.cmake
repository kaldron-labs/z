if(TARGET openpgmpeer)
  return()
endif()

set(pin cd3456a5c437bb542d9af2a37778ec7941dc05a5)
set(repo "${CMAKE_CURRENT_LIST_DIR}/../ext/openpgm")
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
find_program(automake automake REQUIRED)
find_program(libtoolize libtoolize REQUIRED)
find_program(perl perl REQUIRED)
find_program(python3 python3 REQUIRED)
find_program(make NAMES gmake make REQUIRED)
find_program(pkgconfig pkg-config REQUIRED)
set(stage "${PROJECT_BINARY_DIR}/zmq_pgm/interop/${CMAKE_SYSTEM_PROCESSOR}-${CMAKE_BUILD_TYPE}")
set(headers atomic engine error gsi if in list macros mem messages msgv packet
  pgm skbuff socket time tsi types version winint wininttypes zinttypes)
set(prefix "${stage}/install")
set(lib "${prefix}/lib/libpgm.so")
set(inc "${prefix}/include/pgm-5.3")
file(MAKE_DIRECTORY "${inc}")
list(TRANSFORM headers PREPEND "${inc}/pgm/")
list(TRANSFORM headers APPEND ".h")
string(TOUPPER "${CMAKE_BUILD_TYPE}" config)
set(peer_cflags "${CMAKE_C_FLAGS} ${CMAKE_C_FLAGS_${config}}")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|i.86)$")
  # The pinned SIMD copy routines require alignment unavailable to some APDUs.
  # Select the upstream portable checksum path for the unpatched C peer.
  string(APPEND peer_cflags " -U__AVX2__ -U__SSE4_1__ -U__SSE3__ -U__SSE2__ -U__MMX__")
endif()
add_custom_command(OUTPUT "${stage}/done"
  BYPRODUCTS "${lib}" "${prefix}/lib/libpgm-5.3.so.0" "${prefix}/lib/libpgm-5.3.so.0.0.128" ${headers}
  COMMAND "${CMAKE_COMMAND}" "-Dsrc=${src}" "-Dstage=${stage}" "-Dprefix=${prefix}"
    "-Dpin=${pin}" "-Dgit=${GIT_EXECUTABLE}" "-Dcc=${CMAKE_C_COMPILER}" "-Dcflags=${peer_cflags}"
    "-Dautoreconf=${autoreconf}" "-Dmake=${make}" "-Dpkgconfig=${pkgconfig}"
    -P "${CMAKE_CURRENT_LIST_DIR}/build-openpgm.cmake"
  DEPENDS "${CMAKE_CURRENT_LIST_FILE}" "${CMAKE_CURRENT_LIST_DIR}/build-openpgm.cmake"
    "${src}/configure.ac" "${CMAKE_C_COMPILER}"
  COMMENT "Building canonical OpenPGM ${pin}" VERBATIM)
add_custom_target(openpgm-peer-build DEPENDS "${stage}/done")
add_library(OpenPGMPeer SHARED IMPORTED GLOBAL)
set_target_properties(OpenPGMPeer PROPERTIES IMPORTED_LOCATION "${lib}"
  INTERFACE_INCLUDE_DIRECTORIES "${inc}")
add_dependencies(OpenPGMPeer openpgm-peer-build)
add_executable(openpgmpeer EXCLUDE_FROM_ALL "${CMAKE_CURRENT_LIST_DIR}/openpgmpeer.c")
target_link_libraries(openpgmpeer PRIVATE OpenPGMPeer "${CMAKE_DL_LIBS}")
