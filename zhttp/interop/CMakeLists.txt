if(NOT TARGET ZhttpFixtureServer)
  add_subdirectory(../util "${PROJECT_BINARY_DIR}/zhttp/util")
endif()
z_require_zi_test_support()

add_library(ZhttpQirFixture STATIC EXCLUDE_FROM_ALL zhttpqirimpl.cc)
z_target_build_options(ZhttpQirFixture)
target_include_directories(ZhttpQirFixture PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ZhttpQirFixture PUBLIC ZhttpFixtureServer)

add_executable(zhttpqir EXCLUDE_FROM_ALL zhttpqir.cc)
z_target_build_options(zhttpqir)
target_link_libraries(zhttpqir PRIVATE ZhttpQirFixture)
file(RELATIVE_PATH library_path "${CMAKE_INSTALL_FULL_BINDIR}" "${CMAKE_INSTALL_FULL_LIBDIR}")
set_target_properties(zhttpqir PROPERTIES INSTALL_RPATH "$ORIGIN/${library_path}")
install(TARGETS zhttpqir RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
  COMPONENT zhttp-qir EXCLUDE_FROM_ALL)
install(PROGRAMS qir_endpoint.sh DESTINATION "${CMAKE_INSTALL_BINDIR}"
  COMPONENT zhttp-qir EXCLUDE_FROM_ALL)

foreach(test IN ITEMS zhttpqirtest zhttpqirsmoketest)
  z_add_test_executable("${test}" "../itest/${test}.cc")
  z_register_tap_test("${test}")
  target_include_directories("${test}" PRIVATE ../test ../itest "${PROJECT_SOURCE_DIR}/zquic/test")
  target_link_libraries("${test}" PRIVATE ZiTest ZhttpQirFixture)
  set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
endforeach()
set_target_properties(zhttpqirsmoketest PROPERTIES Z_TAP_DIRECTORY zhttp/itest
  Z_TAP_FILES "$<TARGET_FILE:zhttpqir>;zhttp/interop/zhttpqir")
add_dependencies(zhttpqirsmoketest zhttpqir)

add_test(NAME zhttpqir-script-test COMMAND "${Z_NODE_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/run-zprove.mjs"
  "${ZPROVE_JS}" "${PROJECT_BINARY_DIR}/logs" "${PROJECT_SOURCE_DIR}/zhttp/itest/qir-script-tap.sh" ".")
z_set_test_dependency_path(zhttpqir-script-test)
set_tests_properties(zhttpqir-script-test PROPERTIES LABELS zhttp-interop
  ENVIRONMENT "ZHTTP_QIR_SOURCE=${PROJECT_SOURCE_DIR};ZHTTP_QIR_BUILD=${PROJECT_BINARY_DIR}")

find_program(Z_HTTP_INTEROP_CURL curl)
find_program(Z_HTTP_INTEROP_CADDY caddy)
find_program(Z_HTTP_INTEROP_DARKHTTPD darkhttpd)
find_program(Z_HTTP_INTEROP_OPENSSL openssl REQUIRED)
find_program(Z_HTTP_INTEROP_SHELL sh REQUIRED)
if(Z_HTTP_INTEROP_CURL)
  execute_process(COMMAND "${Z_HTTP_INTEROP_CURL}" --version
    OUTPUT_VARIABLE curl_version ERROR_QUIET)
endif()
set(curl_http2 FALSE)
if(curl_version MATCHES "Features:[^\n]* HTTP2([ \n]|$)")
  set(curl_http2 TRUE)
endif()

function(z_add_http_peer_executable target)
  z_add_test_executable("${target}" "../itest/${target}.cc")
  target_include_directories("${target}" PRIVATE ../test "${PROJECT_SOURCE_DIR}/zquic/test")
  target_link_libraries("${target}" PRIVATE ZiTest Zhttp)
endfunction()

function(z_register_http_peer_test target)
  z_register_tap_test("${target}")
  set_tests_properties("${target}" PROPERTIES RUN_SERIAL TRUE TIMEOUT 180)
  foreach(tool IN ITEMS OPENSSL DARKHTTPD CADDY CURL)
    if(Z_HTTP_INTEROP_${tool})
      get_filename_component(directory "${Z_HTTP_INTEROP_${tool}}" DIRECTORY)
      set_property(TEST "${target}" APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${directory}")
    endif()
  endforeach()
endfunction()

z_add_http_peer_executable(zhttpmatrix)
add_dependencies(zhttpmatrix zhttp zhttpd)
if(curl_http2)
  add_custom_target(zhttp-h2-interop)
  add_dependencies(zhttp-h2-interop zhttpmatrix)
  set_target_properties(zhttp-h2-interop PROPERTIES
    Z_TAP_RUNNER "${PROJECT_SOURCE_DIR}/zhttp/itest/zhttph2interoptest.sh")
  z_register_http_peer_test(zhttp-h2-interop)
  set_property(TEST zhttp-h2-interop APPEND PROPERTY ENVIRONMENT
    "Z_TAP_INTERPRETER=${Z_HTTP_INTEROP_SHELL}" "ZHTTP_MATRIX=$<TARGET_FILE:zhttpmatrix>"
    "ZHTTP_CLIENT=$<TARGET_FILE:zhttp>" "ZHTTP_SERVER=$<TARGET_FILE:zhttpd>")
else()
  message(STATUS "Skipping HTTP/2 peers: curl with HTTP2 is unavailable")
endif()

if(curl_version MATCHES "Features:[^\n]* HTTP3([ \n]|$)" AND
    curl_version MATCHES "ngtcp2" AND curl_version MATCHES "nghttp3")
  z_add_http_peer_executable(zhttpfallbacktest)
  z_register_http_peer_test(zhttpfallbacktest)
  if(Z_HTTP_INTEROP_CADDY)
    z_add_http_peer_executable(zhttp3interoptest)
    z_register_http_peer_test(zhttp3interoptest)
    if(curl_http2)
      z_register_http_peer_test(zhttpmatrix)
      set_tests_properties(zhttpmatrix PROPERTIES TIMEOUT 1800)
    else()
      message(STATUS "Skipping full HTTP matrix: curl with HTTP2 is unavailable")
    endif()
  else()
    message(STATUS "Skipping HTTP/3 Caddy peers and full matrix: Caddy is unavailable")
  endif()
else()
  message(STATUS "Skipping HTTP/3 peers: curl with ngtcp2 and nghttp3 is unavailable")
endif()

if(Z_HTTP_INTEROP_DARKHTTPD AND Z_HTTP_INTEROP_CURL)
  z_add_http_peer_executable(zhttpdarkhttpdcompattest)
  add_dependencies(zhttpdarkhttpdcompattest zhttpd)
  set_target_properties(zhttpdarkhttpdcompattest PROPERTIES Z_TAP_DIRECTORY zhttp/itest
    Z_TAP_FILES "$<TARGET_FILE:zhttpd>;zhttp/util/zhttpd")
  z_register_http_peer_test(zhttpdarkhttpdcompattest)
else()
  message(STATUS "Skipping darkhttpd compatibility: curl or darkhttpd is unavailable")
endif()
