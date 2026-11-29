include(fixtures.cmake)
z_require_zi_test_support()

foreach(test IN ITEMS zumvaulttest zumrestarttest zumoidchttptest)
  z_add_tap_test("${test}")
  target_link_libraries("${test}" PRIVATE ZumDaemonSupport ZiTest)
  set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
endforeach()
add_dependencies(zumrestarttest ZdbSL)
set_tests_properties(zumrestarttest PROPERTIES
  ENVIRONMENT "ZDB_MODULE=$<TARGET_FILE:ZdbSL>;ZDB_CONNECT=restart.db")

z_add_test_executable(zumdztcprobe zumdztcprobe.cc)
target_link_libraries(zumdztcprobe PRIVATE ZtcApp)

foreach(test IN ITEMS zumhttptest zumfederationtest zumclustertest)
  z_add_tap_test("${test}")
  target_link_libraries("${test}" PRIVATE Zu)
  set_target_properties("${test}" PROPERTIES Z_TAP_DIRECTORY zum/itest)
  z_stage_zum_fixtures("${test}")
endforeach()
set_property(TARGET zumfederationtest APPEND PROPERTY Z_TAP_FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/zumfederation.py" zum/itest/zumfederation.py)
set_property(TARGET zumclustertest APPEND PROPERTY Z_TAP_FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/zumcluster.py" zum/itest/zumcluster.py)

foreach(test IN ITEMS zumdztcgctest zumdztctest zumdztccluster zumpingdiscoverytest
    zumdvault zumdrekey zumssf)
  z_add_staged_tap_script("${test}" "${CMAKE_CURRENT_SOURCE_DIR}/${test}.py" "${Python3_EXECUTABLE}")
  set_target_properties("${test}" PROPERTIES Z_TAP_DIRECTORY zum/itest)
  z_stage_zum_fixtures("${test}")
  set_property(TARGET "${test}" APPEND PROPERTY Z_TAP_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/${test}.py" "zum/itest/${test}.py")
  if(test MATCHES "^zumdztc")
    add_dependencies("${test}" zumdztcprobe)
    set_property(TARGET "${test}" APPEND PROPERTY Z_TAP_FILES
      "$<TARGET_FILE:zumdztcprobe>" zum/itest/zumdztcprobe)
  endif()
endforeach()
set_property(TARGET zumdztccluster APPEND PROPERTY Z_TAP_FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/zumdztctest.py" zum/itest/zumdztctest.py)
