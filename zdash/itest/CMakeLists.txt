include("${PROJECT_SOURCE_DIR}/zum/itest/fixtures.cmake")
include("${PROJECT_SOURCE_DIR}/ztc/src/daemon-targets.cmake")
include("${PROJECT_SOURCE_DIR}/ztc/example/targets.cmake")
include("${PROJECT_SOURCE_DIR}/zdash/test/module.cmake")
z_require_zi_test_support()

z_add_tap_test(zdashoauthtest)
target_link_libraries(zdashoauthtest PRIVATE Zum Zrest Zws Ztc)
set_target_properties(zdashoauthtest PROPERTIES Z_TAP_DIRECTORY zdash/itest)
set_property(TARGET zdashoauthtest APPEND PROPERTY Z_TAP_FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/zdashoauthtest.py" zdash/itest/zdashoauthtest.py)
get_filename_component(python_directory "${Python3_EXECUTABLE}" DIRECTORY)
set_property(TEST zdashoauthtest APPEND PROPERTY ENVIRONMENT
  "ZDASH_OAUTH_BIN=$<TARGET_FILE:zdashoauthtest>"
  "PYTHONPATH=${PROJECT_SOURCE_DIR}/zi/itest" "PYTHONDONTWRITEBYTECODE=1")
set_property(TEST zdashoauthtest APPEND PROPERTY ENVIRONMENT_MODIFICATION
  "PATH=path_list_prepend:${python_directory}")

foreach(peer IN ITEMS ztchubwiretest ztchubloadtest)
  z_add_test_executable("zdash-${peer}" "${PROJECT_SOURCE_DIR}/ztc/itest/${peer}.cc")
  target_link_libraries("zdash-${peer}" PRIVATE ZtcDaemonSupport ZtcApp ZiTest)
endforeach()

z_add_staged_tap_script(zdashlivetest "${CMAKE_CURRENT_SOURCE_DIR}/zdashlivetest.py" "${Python3_EXECUTABLE}")
add_dependencies(zdashlivetest zdash zdash_test ztcagent ztchub ztchub_client
  zdash-ztchubwiretest zdash-ztchubloadtest)
set_target_properties(zdashlivetest PROPERTIES Z_TAP_DIRECTORY zdash/itest)
z_stage_zum_fixtures(zdashlivetest)
set_property(TARGET zdashlivetest APPEND PROPERTY Z_TAP_FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/zdashlivetest.py" zdash/itest/zdashlivetest.py
  "${PROJECT_SOURCE_DIR}/ztc/itest/ztchubtest.py" ztc/itest/ztchubtest.py
  "${PROJECT_SOURCE_DIR}/zdash/src/zdash.glade" zdash/src/zdash.glade
  "$<TARGET_FILE:zdash>" zdash/src/zdash
  "$<TARGET_FILE:zdash_test>" zdash/test/.libs/zdash_test.so
  "$<TARGET_FILE:ztcagent>" ztc/src/ztcagent
  "$<TARGET_FILE:ztchub>" ztc/src/ztchub
  "$<TARGET_FILE:ztchub_client>" ztc/example/ztchub_client
  "$<TARGET_FILE:zdash-ztchubwiretest>" ztc/itest/ztchubwiretest
  "$<TARGET_FILE:zdash-ztchubloadtest>" ztc/itest/ztchubloadtest)
