find_program(Z_SBE_INTEROP_SHELL NAMES sh REQUIRED)
find_package(Java 17 QUIET COMPONENTS Runtime Development)

if(NOT Z_AERON_SBE_JAR AND DEFINED ENV{Z_AERON_SBE_JAR})
  set(Z_AERON_SBE_JAR "$ENV{Z_AERON_SBE_JAR}" CACHE FILEPATH "Pinned Aeron SBE compiler JAR")
endif()
find_file(Z_AERON_SBE_JAR NAMES sbe-all-1.42.1.jar
  HINTS "${PROJECT_SOURCE_DIR}/deps/share/java" "${PROJECT_SOURCE_DIR}/deps/lib"
  DOC "Pinned Aeron SBE compiler JAR")

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/peers.lock")

function(z_sbe_pin key result)
  file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/peers.lock" pin REGEX "^${key}=")
  string(REPLACE "${key}=" "" pin "${pin}")
  set("${result}" "${pin}" PARENT_SCOPE)
endfunction()

function(z_sbe_check_pin path key)
  z_sbe_pin("${key}" pin)
  file(SHA256 "${path}" actual)
  if(NOT actual STREQUAL pin)
    message(FATAL_ERROR "${path} does not match ${key} in zfix/interop/sbe/peers.lock")
  endif()
endfunction()

set(codec_test zfix-sbe-aeron-codec)
set(codec_runner "${CMAKE_CURRENT_SOURCE_DIR}/run-codec.sh")
set(skip "")
if(NOT Java_FOUND)
  set(skip "Java 17 or newer with javac is required for the pinned Aeron fixture")
elseif(NOT Z_AERON_SBE_JAR OR NOT EXISTS "${Z_AERON_SBE_JAR}")
  set(skip "Set Z_AERON_SBE_JAR to the pinned Aeron SBE 1.42.1 jar")
endif()

if(NOT skip)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${Z_AERON_SBE_JAR}")
  z_sbe_check_pin("${Z_AERON_SBE_JAR}" AERON_SBE_JAR_SHA256)
  z_sbe_check_pin("${CMAKE_CURRENT_SOURCE_DIR}/quote.xml" QUOTE_SCHEMA_SHA256)
  z_sbe_check_pin("${CMAKE_CURRENT_SOURCE_DIR}/book.xml" BOOK_SCHEMA_SHA256)
  z_add_test_executable(zfix-sbe-codec codec.cc)
  target_link_libraries(zfix-sbe-codec PRIVATE ZfixFmt)

  set(peer_java "${CMAKE_CURRENT_SOURCE_DIR}/QuotePeer.java")
  foreach(order IN ITEMS little big)
    set(work "${CMAKE_CURRENT_BINARY_DIR}/aeron-${order}")
    set(schema_inputs "")
    set(schema_sources "")
    foreach(schema IN ITEMS quote book)
      set(source "${CMAKE_CURRENT_SOURCE_DIR}/${schema}.xml")
      list(APPEND schema_sources "${source}")
      if(order STREQUAL "big")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
        file(READ "${source}" xml)
        string(REPLACE "littleEndian" "bigEndian" xml "${xml}")
        file(CONFIGURE OUTPUT "${work}/${schema}.xml" CONTENT "${xml}" @ONLY)
        list(APPEND schema_inputs "${work}/${schema}.xml")
      else()
        list(APPEND schema_inputs "${source}")
      endif()
    endforeach()
    set(classes_${order} "${work}/classes")
    set(marker "${classes_${order}}/QuotePeer.class")
    add_custom_command(OUTPUT "${marker}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${work}/generated" "${classes_${order}}"
      COMMAND "${Java_JAVA_EXECUTABLE}" "-Dsbe.output.dir=${work}/generated"
        -Dsbe.target.language=Java -jar "${Z_AERON_SBE_JAR}" ${schema_inputs}
      COMMAND "${Java_JAVAC_EXECUTABLE}" -encoding UTF-8 -cp "${Z_AERON_SBE_JAR}"
        -sourcepath "${work}/generated" -d "${classes_${order}}" "${peer_java}"
      DEPENDS "${peer_java}" "${Z_AERON_SBE_JAR}" ${schema_sources} ${schema_inputs} VERBATIM)
    list(APPEND peer_classes "${marker}")
  endforeach()
  add_custom_target(zfix-sbe-aeron-bindings DEPENDS ${peer_classes})
endif()

add_custom_target("${codec_test}")
set_target_properties("${codec_test}" PROPERTIES
  Z_TAP_RUNNER "${codec_runner}" Z_TAP_INTERPRETER "${Z_SBE_INTEROP_SHELL}")
z_register_tap_test("${codec_test}")
set_tests_properties("${codec_test}" PROPERTIES RUN_SERIAL TRUE)
set_property(TEST "${codec_test}" APPEND PROPERTY ENVIRONMENT "Z_AERON_SKIP=${skip}")
if(NOT skip)
  add_dependencies("${codec_test}" zfix-sbe-aeron-bindings zfix-sbe-codec)
  set_property(TEST "${codec_test}" APPEND PROPERTY ENVIRONMENT
    "Z_AERON_JAVA=${Java_JAVA_EXECUTABLE}" "Z_AERON_JAR=${Z_AERON_SBE_JAR}"
    "Z_AERON_LITTLE_CLASSES=${classes_little}" "Z_AERON_BIG_CLASSES=${classes_big}"
    "Z_AERON_NATIVE=$<TARGET_FILE:zfix-sbe-codec>")
endif()

z_add_test_executable(zfix-sbe-session session.cc)
target_link_libraries(zfix-sbe-session PRIVATE Zfix)

find_package(Python3 QUIET COMPONENTS Interpreter)
find_program(Z_FIXP_GO NAMES go)
if(NOT Z_FIXP_FIX2_PEER AND DEFINED ENV{Z_FIXP_FIX2_PEER})
  set(Z_FIXP_FIX2_PEER "$ENV{Z_FIXP_FIX2_PEER}" CACHE FILEPATH "Pinned fix2 fixpecho executable")
endif()
find_program(Z_FIXP_FIX2_PEER NAMES fixpecho DOC "Pinned fix2 fixpecho executable")
set(fix2_skip "")
if(NOT Python3_Interpreter_FOUND)
  set(fix2_skip "Python 3 is required for the fix2 interoperability driver")
elseif(NOT Z_FIXP_FIX2_PEER OR NOT EXISTS "${Z_FIXP_FIX2_PEER}")
  set(fix2_skip "Set Z_FIXP_FIX2_PEER to fixpecho built from FIX2_COMMIT in peers.lock")
elseif(NOT Z_FIXP_GO)
  set(fix2_skip "Go is required to verify the fixpecho executable's pinned revision")
else()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${Z_FIXP_FIX2_PEER}")
  z_sbe_pin(FIX2_COMMIT fix2_commit)
  execute_process(COMMAND "${Z_FIXP_GO}" version -m "${Z_FIXP_FIX2_PEER}"
    RESULT_VARIABLE fix2_status OUTPUT_VARIABLE fix2_metadata)
  if(NOT fix2_status EQUAL 0 OR
      NOT fix2_metadata MATCHES "vcs.revision=${fix2_commit}[\r\n]" OR
      NOT fix2_metadata MATCHES "vcs.modified=false[\r\n]")
    message(FATAL_ERROR "${Z_FIXP_FIX2_PEER} must be built from unmodified fix2 ${fix2_commit}")
  endif()
endif()

set(session_test zfix-sbe-fix2-session)
add_custom_target("${session_test}")
set_target_properties("${session_test}" PROPERTIES
  Z_TAP_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/run-session.sh"
  Z_TAP_INTERPRETER "${Z_SBE_INTEROP_SHELL}")
z_register_tap_test("${session_test}")
set_tests_properties("${session_test}" PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)
set_property(TEST "${session_test}" APPEND PROPERTY ENVIRONMENT "Z_FIX2_SKIP=${fix2_skip}")
if(NOT fix2_skip)
  add_dependencies("${session_test}" zfix-sbe-session)
  set_property(TEST "${session_test}" APPEND PROPERTY ENVIRONMENT
    "Z_FIX2_PYTHON=${Python3_EXECUTABLE}" "Z_FIX2_PEER=${Z_FIXP_FIX2_PEER}"
    "Z_FIX2_DRIVER=${CMAKE_CURRENT_SOURCE_DIR}/session_peer.py"
    "Z_FIX2_NATIVE=$<TARGET_FILE:zfix-sbe-session>")
endif()
