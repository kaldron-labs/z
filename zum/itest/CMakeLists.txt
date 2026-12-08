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

function(z_add_zum_node_fixture test tool destination)
  z_add_staged_tap_script("${test}" "${CMAKE_CURRENT_SOURCE_DIR}/${test}" "${Z_NODE_EXECUTABLE}")
  add_dependencies("${test}" "${tool}")
  set_target_properties("${test}" PROPERTIES Z_TAP_DIRECTORY zum/itest)
  set_property(TARGET "${test}" APPEND PROPERTY Z_TAP_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/${test}" "zum/itest/${test}"
    "${CMAKE_CURRENT_SOURCE_DIR}/fixture-io" zum/itest/fixture-io
    "${PROJECT_SOURCE_DIR}/zi/itest/line-process" zi/itest/line-process
    "$<TARGET_FILE:${tool}>" "${destination}${CMAKE_EXECUTABLE_SUFFIX}")
  set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE
    ENVIRONMENT "Z_ZI_RESIDUE_MODULE=${PROJECT_SOURCE_DIR}/zi/itest/residue/node-residue")
endfunction()

z_add_zum_node_fixture(zumdztcgctest zumdztcprobe zum/itest/zumdztcprobe)
z_add_zum_node_fixture(zumpingdiscoverytest zumping zum/example/zumping)

function(z_add_zum_http_fixture test script)
  z_add_staged_tap_script("${test}" "${CMAKE_CURRENT_SOURCE_DIR}/${script}" "${Z_NODE_EXECUTABLE}")
  set_target_properties("${test}" PROPERTIES Z_TAP_DIRECTORY zum/itest)
  z_stage_zum_binaries("${test}")
  foreach(entry IN ITEMS "${script}" zum-fixture fixture-auth fixture-io ${ARGN})
    set_property(TARGET "${test}" APPEND PROPERTY Z_TAP_FILES
      "${CMAKE_CURRENT_SOURCE_DIR}/${entry}" "zum/itest/${entry}")
  endforeach()
  set_property(TARGET "${test}" APPEND PROPERTY Z_TAP_FILES
    "${PROJECT_SOURCE_DIR}/zi/itest/line-process" zi/itest/line-process)
  set_property(TEST "${test}" APPEND PROPERTY ENVIRONMENT
    "Z_ZI_RESIDUE_MODULE=${PROJECT_SOURCE_DIR}/zi/itest/residue/node-residue" "ZUM_RESIDUE_DATABASES=1")
endfunction()

z_add_zum_http_fixture(zumclustertest zumcluster)
z_add_zum_http_fixture(zumdztctest zumdztctest)
add_dependencies(zumdztctest zumdztcprobe)
set_property(TARGET zumdztctest APPEND PROPERTY Z_TAP_FILES
  "$<TARGET_FILE:zumdztcprobe>" zum/itest/zumdztcprobe)

z_add_zum_http_fixture(zumdztccluster zumdztccluster zumdztctest)
add_dependencies(zumdztccluster zumdztcprobe)
set_property(TARGET zumdztccluster APPEND PROPERTY Z_TAP_FILES
  "$<TARGET_FILE:zumdztcprobe>" zum/itest/zumdztcprobe)
z_add_zum_http_fixture(zumdvault zumdvault)
z_add_zum_http_fixture(zumfederationtest zumfederation zumidp fixture-ping)
z_add_zum_http_fixture(zumssf zumssf zumidp fixture-ping)
z_add_zum_http_fixture(zumhttptest zumhttptest fixture-ping http-app-login http-management http-rotation zum-rekey)
z_add_zum_http_fixture(zumdrekey zumdrekey zum-rekey)
