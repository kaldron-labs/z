find_program(Z_FIX_TEST_SHELL NAMES sh REQUIRED)
find_program(Z_FIX_TEST_OPENSSL NAMES openssl REQUIRED)
z_require_zi_test_support()

function(z_add_fix_transport_test target source transport afxdp)
  if(afxdp)
    set(Z_ROLE_TARGET zfix-afxdp-tests)
  endif()
  z_add_test_executable("${target}" "${source}")
  target_link_libraries("${target}" PRIVATE Zfix ZiTest)
  if(transport STREQUAL "tls")
    target_compile_definitions("${target}" PRIVATE Zfix_TEST_TLS)
  endif()
  if(afxdp)
    target_link_libraries("${target}" PRIVATE Zutcp Zpkt)
    target_include_directories("${target}" PRIVATE "${PROJECT_SOURCE_DIR}/zpkt/test")
    target_compile_definitions("${target}" PRIVATE Zfix_TEST_AFXDP
      "Zfix_XDP_MODULE=\"$<TARGET_FILE:Zpkt_xdp>\"")
    add_dependencies("${target}" Zpkt_xdp)
  endif()
  if(transport STREQUAL "tls" OR afxdp)
    set_target_properties("${target}" PROPERTIES
      Z_TAP_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/run-transport-test.sh"
      Z_TAP_INTERPRETER "${Z_FIX_TEST_SHELL}")
  endif()
  z_register_tap_test("${target}")
  set_tests_properties("${target}" PROPERTIES RUN_SERIAL TRUE)
  if(transport STREQUAL "tls" OR afxdp)
    set_property(TEST "${target}" APPEND PROPERTY ENVIRONMENT
      "Z_FIX_TEST_SHELL=${Z_FIX_TEST_SHELL}" "Z_FIX_TEST_BINARY=$<TARGET_FILE:${target}>"
      "Z_FIX_TEST_TRANSPORT=${transport}" "Z_FIX_TEST_AFXDP=${afxdp}"
      "Zfix_TEST_OPENSSL=${Z_FIX_TEST_OPENSSL}")
  endif()
  if(afxdp)
    set_tests_properties("${target}" PROPERTIES LABELS zfix-afxdp)
    set_property(TEST "${target}" APPEND PROPERTY ENVIRONMENT
      "Z_FIX_TEST_BASH=${Z_FIX_TEST_BASH}")
  endif()
endfunction()

set(fix_transport_suites ingress raw recovery reset session transport)
if(TARGET Zutcp AND TARGET Zpkt_xdp)
  find_program(Z_FIX_TEST_BASH NAMES bash REQUIRED)
  add_custom_target(zfix-afxdp-tests)
endif()
foreach(suite IN LISTS fix_transport_suites)
  if(suite STREQUAL "transport")
    set(source transport_test.cc)
  else()
    set(source "${suite}_io_test.cc")
  endif()
  foreach(transport IN ITEMS tcp tls)
    z_add_fix_transport_test("zfix-${suite}-${transport}" "${source}" "${transport}" OFF)
    if(TARGET zfix-afxdp-tests)
      z_add_fix_transport_test("zfix-afxdp-${suite}-${transport}" "${source}" "${transport}" ON)
    endif()
  endforeach()
endforeach()

z_add_fix_transport_test(zfix-fixp-tcp fixp_io_test.cc tcp OFF)
z_add_fix_transport_test(zfix-fixp-tls fixp_io_test.cc tls OFF)

z_add_test_executable(zfix_demo zfix_demo.cc ../test/ZfixDemo.cc)
target_link_libraries(zfix_demo PRIVATE Zfix)
z_add_tap_test(zfix_demo_test)
target_link_libraries(zfix_demo_test PRIVATE Zu)
add_dependencies(zfix_demo_test zfix_demo)
set_tests_properties(zfix_demo_test PROPERTIES RUN_SERIAL TRUE ENVIRONMENT
  "ZFIX_DEMO_DIR=${CMAKE_CURRENT_SOURCE_DIR};ZFIX_DEMO_PROGRAM=$<TARGET_FILE:zfix_demo>;Zfix_TEST_OPENSSL=${Z_FIX_TEST_OPENSSL}")

add_custom_target(native_io_test)
set_target_properties(native_io_test PROPERTIES
  Z_TAP_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/native-io-test"
  Z_TAP_INTERPRETER "${Z_NODE_EXECUTABLE}")
z_register_tap_test(native_io_test)
add_dependencies(native_io_test zfix zfixd)
set_tests_properties(native_io_test PROPERTIES RUN_SERIAL TRUE ENVIRONMENT
  "ZFIX_IO_TAP=1;ZFIX_IO_CLIENT=$<TARGET_FILE:zfix>;ZFIX_IO_SERVER=$<TARGET_FILE:zfixd>;Zfix_TEST_OPENSSL=${Z_FIX_TEST_OPENSSL}")
