include("${PROJECT_SOURCE_DIR}/zdbus/util/test-support.cmake")
z_require_dbus_test_bus()
z_require_zi_test_support()

foreach(test IN ITEMS ztlsvaultdbustest ztlstxpackettest ztlsrxpackettest)
  z_add_tap_test("${test}")
  target_link_libraries("${test}" PRIVATE ZiTest Ztls)
  set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE TIMEOUT 180)
endforeach()
target_link_libraries(ztlsvaultdbustest PRIVATE Zdbus)
add_dependencies(ztlsvaultdbustest zdbusbus)
set_target_properties(ztlsvaultdbustest PROPERTIES Z_TAP_DIRECTORY ztls/itest
  Z_TAP_FILES "$<TARGET_FILE:zdbusbus>;zdbus/util/zdbusbus")
find_program(Z_TLS_TEST_DBUS_DAEMON dbus-daemon)
if(Z_TLS_TEST_DBUS_DAEMON)
  get_filename_component(dbus_daemon_directory "${Z_TLS_TEST_DBUS_DAEMON}" DIRECTORY)
  set_property(TEST ztlsvaultdbustest APPEND PROPERTY ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:${dbus_daemon_directory}")
else()
  set_property(TEST ztlsvaultdbustest APPEND PROPERTY ENVIRONMENT
    "Z_TAP_REQUIRED_ENV=Z_TLS_TEST_DBUS_DAEMON" "Z_TLS_TEST_DBUS_DAEMON=")
endif()
