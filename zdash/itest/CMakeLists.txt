include("${PROJECT_SOURCE_DIR}/zum/itest/fixtures.cmake")
include("${PROJECT_SOURCE_DIR}/ztc/itest/hub-fixtures.cmake")
include("${PROJECT_SOURCE_DIR}/ztc/src/daemon-targets.cmake")
include("${PROJECT_SOURCE_DIR}/ztc/example/targets.cmake")
include("${PROJECT_SOURCE_DIR}/zdash/test/module.cmake")
z_require_zi_test_support()

z_add_test_executable(zdashoauthpeer zdashoauthpeer.cc)
target_link_libraries(zdashoauthpeer PRIVATE Zum Zrest Zws Ztc)
z_add_staged_tap_script(zdashoauthtest "${CMAKE_CURRENT_SOURCE_DIR}/zdashoauthtest" "${Z_NODE_EXECUTABLE}")
add_dependencies(zdashoauthtest zdashoauthpeer)
set_target_properties(zdashoauthtest PROPERTIES Z_TAP_DIRECTORY zdash/itest)
set_property(TARGET zdashoauthtest APPEND PROPERTY Z_TAP_FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/zdashoauthtest" zdash/itest/zdashoauthtest
  "${PROJECT_SOURCE_DIR}/zum/itest/fixture-io" zum/itest/fixture-io
  "${PROJECT_SOURCE_DIR}/zi/itest/line-process" zi/itest/line-process)
set_property(TEST zdashoauthtest APPEND PROPERTY ENVIRONMENT
  "ZDASH_OAUTH_BIN=$<TARGET_FILE:zdashoauthpeer>"
  "Z_ZI_RESIDUE_MODULE=${PROJECT_SOURCE_DIR}/zi/itest/residue/node-residue")

foreach(peer IN ITEMS ztchubwiretest ztchubloadtest)
  z_add_test_executable("zdash-${peer}" "${PROJECT_SOURCE_DIR}/ztc/itest/${peer}.cc")
  target_link_libraries("zdash-${peer}" PRIVATE ZtcDaemonSupport ZtcApp ZiTest)
endforeach()

z_add_staged_tap_script(zdashlivetest "${CMAKE_CURRENT_SOURCE_DIR}/zdashlivetest" "${Z_NODE_EXECUTABLE}")
add_dependencies(zdashlivetest zdash zdash_test ztcagent ztchub ztchub_client
  zdash-ztchubwiretest zdash-ztchubloadtest)
set_target_properties(zdashlivetest PROPERTIES Z_TAP_DIRECTORY zdash/itest)
z_stage_hub_fixtures(zdashlivetest)
set_property(TARGET zdashlivetest APPEND PROPERTY Z_TAP_FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/zdashlivetest" zdash/itest/zdashlivetest
  "${PROJECT_SOURCE_DIR}/zdash/src/zdash.glade" zdash/src/zdash.glade
  "$<TARGET_FILE:zdash>" zdash/src/zdash
  "$<TARGET_FILE:zdash_test>" zdash/test/.libs/zdash_test.so
  "$<TARGET_FILE:ztcagent>" ztc/src/ztcagent
  "$<TARGET_FILE:ztchub>" ztc/src/ztchub
  "$<TARGET_FILE:ztchub_client>" ztc/example/ztchub_client
  "$<TARGET_FILE:zdash-ztchubwiretest>" ztc/itest/ztchubwiretest
  "$<TARGET_FILE:zdash-ztchubloadtest>" ztc/itest/ztchubloadtest)
