z_require_zi_test_support()

function(z_http_test target source)
  add_executable("${target}" EXCLUDE_FROM_ALL "${source}")
  z_target_build_options("${target}")
  target_link_libraries("${target}" PRIVATE Zhttp ZiTest)
  target_include_directories("${target}" PRIVATE "${PROJECT_SOURCE_DIR}/zquic/test")
  target_compile_definitions("${target}" PRIVATE ${ARGN})
  z_register_tap_test("${target}")
  set_tests_properties("${target}" PROPERTIES RUN_SERIAL TRUE)
endfunction()

set(z_http_regular_tests
  ZhttpParserTest ZhttpCompressionTest ZhttpFieldsTest ZhttpH2FrameTest ZhttpH2StreamTest
  ZhttpH2MessageTest ZhttpH2HubTest ZhttpHPackTest ZhttpQPackTest ZhttpQPackDynamicTest
  ZhttpTransportContractTest ZhttpHeaderLifeTest ZhttpH1HubTest ZhttpH3PushTest
  ZhttpHubLifecycleTest ZhttpURLTest ZhttpAltSvcTest ZhttpDiscoveryTest
  ZhttpClientCancelTest ZhttpServerIdleTest)
foreach(test IN LISTS z_http_regular_tests)
  z_http_test("${test}" "${test}.cc")
endforeach()
z_http_test(ZhttpMessageH1TCPTest ZhttpMessageHubTest.cc ZHTTP_TEST_H1TCP)
z_http_test(ZhttpMessageH1TLSTest ZhttpMessageHubTest.cc ZHTTP_TEST_H1TLS)
z_http_test(ZhttpMessageH2Test ZhttpMessageHubTest.cc ZHTTP_TEST_H2)
z_http_test(ZhttpMessageH3Test ZhttpMessageHubTest.cc ZHTTP_TEST_H3)
z_http_test(ZhttpH3HubTest ZhttpH3HubTest.cc ZHTTP_H3_HUB_TEST)
z_http_test(ZhttpClientPoolTest ZhttpClientCancelTest.cc ZHTTP_CLIENT_POOL_TEST)

if(NOT WIN32)
  z_http_test(ZhttpBoundaryTest ZhttpBoundaryTest.cc
    ZHTTP_CMAKE_BOUNDARY
    "ZHTTP_TEST_SRCDIR=\"${CMAKE_CURRENT_SOURCE_DIR}\""
    "ZHTTP_UTIL_SRCDIR=\"${PROJECT_SOURCE_DIR}/zhttp/util\""
    "ZHTTP_LIB_SRCDIR=\"${PROJECT_SOURCE_DIR}/zhttp/src\"")
endif()
