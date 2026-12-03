include("${PROJECT_SOURCE_DIR}/zdb/test/support.cmake")
foreach(test IN ITEMS zdbsltest zdbsagatest zdbslrepltest)
  z_add_tap_test("${test}")
  target_link_libraries("${test}" PRIVATE ZdbTest ZdbSL)
  set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE ENVIRONMENT
    "ZDB_MODULE=$<TARGET_FILE:ZdbSL>;ZDB_CONNECT=sqlite.db")
endforeach()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_program(Z_SQLITE3_EXECUTABLE sqlite3 REQUIRED)
  add_dependencies("${Z_ROLE_TARGET}" ZdbSLInspect)
  foreach(test IN ITEMS zdbslconfigtest zdbslinspecttest zdbslschematest zdbslplantest)
    add_test(NAME "${test}" COMMAND "${Z_NODE_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/scripts/run-zprove.mjs" "${ZPROVE_JS}" "${PROJECT_BINARY_DIR}/logs"
      "${CMAKE_CURRENT_SOURCE_DIR}/${test}" ".")
    z_set_test_dependency_path("${test}")
    set_tests_properties("${test}" PROPERTIES
      LABELS zdb_sqlite-integration RUN_SERIAL TRUE SKIP_RETURN_CODE 77
      ENVIRONMENT "ZDB_MODULE=$<TARGET_FILE:ZdbSL>;ZDBSL_INSPECT=$<TARGET_FILE:ZdbSLInspect>;ZDBSL_TEST_PROGRAM=$<TARGET_FILE:zdbsltest>;Z_SQLITE3=${Z_SQLITE3_EXECUTABLE}")
  endforeach()
endif()
