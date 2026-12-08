if(NOT TARGET ZhttpFixtureServer)
  add_subdirectory(../util "${PROJECT_BINARY_DIR}/zhttp/util")
endif()
z_require_zi_test_support()
find_program(Z_HTTP_INTEGRATION_OPENSSL NAMES openssl REQUIRED)
get_filename_component(openssl_directory "${Z_HTTP_INTEGRATION_OPENSSL}" DIRECTORY)

foreach(test IN ITEMS zhttpapptest zhttpmultirequesttest zhttpdtest
    zhttplifecycletest zhttpclientfallbacktest zhttpserverstreamtest zhttpclientstreamtest)
  z_add_tap_test("${test}")
  target_include_directories("${test}" PRIVATE ../test "${PROJECT_SOURCE_DIR}/zquic/test")
  target_link_libraries("${test}" PRIVATE ZiTest ZhttpFixtureServer)
  set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE TIMEOUT 180)
  set_property(TEST "${test}" APPEND PROPERTY ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:${openssl_directory}")
endforeach()
target_sources(zhttpdtest PRIVATE zhttpdtestopts.cc)

foreach(test IN ITEMS zhttpapptest zhttpmultirequesttest)
  add_dependencies("${test}" zhttp zhttpd)
  set_target_properties("${test}" PROPERTIES Z_TAP_DIRECTORY zhttp/itest
    Z_TAP_FILES "$<TARGET_FILE:zhttp>;zhttp/util/zhttp;$<TARGET_FILE:zhttpd>;zhttp/util/zhttpd")
endforeach()
set_property(TARGET zhttpapptest APPEND PROPERTY Z_TAP_FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/http-app-probe" zhttp/itest/http-app-probe)
set_property(TEST zhttpapptest APPEND PROPERTY ENVIRONMENT "Z_HTTP_APP_NODE=${Z_NODE_EXECUTABLE}")
add_dependencies(zhttpclientfallbacktest zhttpd)
set_target_properties(zhttpclientfallbacktest PROPERTIES Z_TAP_DIRECTORY zhttp/itest
  Z_TAP_FILES "$<TARGET_FILE:zhttpd>;zhttp/util/zhttpd")
