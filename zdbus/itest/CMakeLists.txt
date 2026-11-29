include("../util/test-support.cmake")
z_require_dbus_test_bus()

foreach(test IN ITEMS zdbusconnectiontest zdbusclienttest)
  z_add_tap_test("${test}")
  target_link_libraries("${test}" PRIVATE Zdbus)
endforeach()
add_dependencies(zdbusclienttest zdbusbus)
set_target_properties(zdbusclienttest PROPERTIES Z_TAP_DIRECTORY zdbus/itest
  Z_TAP_FILES "$<TARGET_FILE:zdbusbus>;zdbus/util/zdbusbus")
