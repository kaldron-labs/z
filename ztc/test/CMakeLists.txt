include("${PROJECT_SOURCE_DIR}/ztc/src/daemon-targets.cmake")
z_require_zi_test_support()
z_add_unit_tests(LIBRARIES Ztc TESTS ZtcMgrTest ZtcSchemaTest ZtcFilterTest)
z_add_unit_tests(LIBRARIES ZtcApp ZiTest TESTS ZtcAppTest ZtcAlertTest)
z_add_unit_tests(LIBRARIES ZtcDaemonSupport ZiTest
  TESTS ZtcAgentTest ZtcHubTest ZtcHubRxTest ZtcHubRoleTest)
foreach(test IN ITEMS ZtcMgrTest ZtcAppTest ZtcAlertTest ZtcAgentTest ZtcHubTest
    ZtcHubRxTest ZtcHubRoleTest)
  set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
endforeach()
