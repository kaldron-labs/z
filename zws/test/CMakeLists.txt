z_require_zi_test_support()

z_add_unit_test(ZwsProtocolTest)
foreach(profile IN ITEMS H1 H2 H3)
  set(test "Zws${profile}HubTest")
  z_add_test_executable("${test}" ZwsH1HubTest.cc)
  z_register_tap_test("${test}")
  if(NOT profile STREQUAL "H1")
    target_compile_definitions("${test}" PRIVATE "Zws_${profile}_TEST")
  endif()
endforeach()
foreach(test IN ITEMS ZwsProtocolTest ZwsH1HubTest ZwsH2HubTest ZwsH3HubTest)
  target_link_libraries("${test}" PRIVATE Zws ZiTest)
  target_include_directories("${test}" PRIVATE
    "${PROJECT_SOURCE_DIR}/zhttp/test" "${PROJECT_SOURCE_DIR}/zquic/test")
  z_set_tap_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
endforeach()

z_test_workspace(ZwsSourceBoundaryTest work)
z_add_tap_command(ZwsSourceBoundaryTest "${work}" "${CMAKE_COMMAND}"
  "-DTEST_NAME=ZwsSourceBoundaryTest"
  "-DSOURCE=${PROJECT_SOURCE_DIR}/zws/src"
  -P "${CMAKE_CURRENT_SOURCE_DIR}/check-boundary.cmake")
