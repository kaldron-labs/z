include("../util/test-support.cmake")
z_require_dbus_test_bus()
find_package(PkgConfig REQUIRED)
pkg_check_modules(ZDbusReference REQUIRED IMPORTED_TARGET dbus-1)

z_add_test_executable(zdbuspeer ../util/zdbuspeer.cc)
target_link_libraries(zdbuspeer PRIVATE PkgConfig::ZDbusReference Z::u)

z_add_tap_test(zdbusinteroptest)
target_include_directories(zdbusinteroptest PRIVATE "${PROJECT_SOURCE_DIR}/zf/test")
target_link_libraries(zdbusinteroptest PRIVATE Zdbus)
add_dependencies(zdbusinteroptest zdbusbus zdbuspeer)
set_target_properties(zdbusinteroptest PROPERTIES Z_TAP_DIRECTORY zdbus/interop
  Z_TAP_FILES "$<TARGET_FILE:zdbusbus>;zdbus/util/zdbusbus;$<TARGET_FILE:zdbuspeer>;zdbus/util/zdbuspeer")
