include("${PROJECT_SOURCE_DIR}/zdbus/util/test-support.cmake")
z_require_dbus_test_bus()
z_require_zi_test_support()

z_add_tap_test(ztlsvaultinterop)
target_link_libraries(ztlsvaultinterop PRIVATE ZiTest Ztls Zdbus)
add_dependencies(ztlsvaultinterop zdbusbus)
set_target_properties(ztlsvaultinterop PROPERTIES Z_TAP_DIRECTORY ztls/interop
  Z_TAP_FILES "$<TARGET_FILE:zdbusbus>;zdbus/util/zdbusbus")

z_add_test_executable(ztlsageinterop ztlsageinterop.cc)
target_link_libraries(ztlsageinterop PRIVATE Ztls)
