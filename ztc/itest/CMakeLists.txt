include("${PROJECT_SOURCE_DIR}/ztc/src/daemon-targets.cmake")
z_require_zi_test_support()
z_add_tap_test(ztcagenttest)
target_link_libraries(ztcagenttest PRIVATE Ztc Zws ZiTest)
z_add_tap_test(ztchubitest)
target_link_libraries(ztchubitest PRIVATE ZtcDaemonSupport ZiTest)
foreach(peer IN ITEMS ztchubwiretest ztchubloadtest)
  z_add_test_executable("${peer}" "${peer}.cc")
  target_link_libraries("${peer}" PRIVATE ZtcDaemonSupport ZtcApp ZiTest)
  add_dependencies("${Z_ROLE_TARGET}" "${peer}")
endforeach()
set_tests_properties(ztcagenttest ztchubitest PROPERTIES RUN_SERIAL TRUE)

include("${PROJECT_SOURCE_DIR}/zum/itest/fixtures.cmake")
include("${PROJECT_SOURCE_DIR}/ztc/example/targets.cmake")
foreach(test IN ITEMS ztchub-agent ztchub-routing ztchub-cluster)
  z_add_staged_tap_script("${test}" "${CMAKE_CURRENT_SOURCE_DIR}/ztchubtest.py" "${Python3_EXECUTABLE}")
  add_dependencies("${test}" ztcagent ztchub ztchub_client ztchubwiretest ztchubloadtest)
  set_target_properties("${test}" PROPERTIES Z_TAP_DIRECTORY ztc/itest)
  z_stage_zum_fixtures("${test}")
  set_property(TARGET "${test}" APPEND PROPERTY Z_TAP_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/ztchubtest.py" ztc/itest/ztchubtest.py
    "$<TARGET_FILE:ztcagent>" ztc/src/ztcagent "$<TARGET_FILE:ztchub>" ztc/src/ztchub
    "$<TARGET_FILE:ztchub_client>" ztc/example/ztchub_client
    "$<TARGET_FILE:ztchubwiretest>" ztc/itest/ztchubwiretest
    "$<TARGET_FILE:ztchubloadtest>" ztc/itest/ztchubloadtest)
endforeach()
set_property(TEST ztchub-agent APPEND PROPERTY ENVIRONMENT "ZTC_AGENT_ONLY=1")
set_property(TEST ztchub-cluster APPEND PROPERTY ENVIRONMENT "ZTC_CLUSTER=1")
