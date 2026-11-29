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

add_test(NAME zhttpqir-script-test COMMAND "${Z_NODE_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/run-tap.mjs"
  "${ZPROVE_JS}" "${PROJECT_BINARY_DIR}/logs" "${PROJECT_SOURCE_DIR}/zhttp/itest/qir-script-tap.sh" ".")
set_tests_properties(zhttpqir-script-test PROPERTIES LABELS zhttp-interop
  ENVIRONMENT "ZHTTP_QIR_SOURCE=${PROJECT_SOURCE_DIR};ZHTTP_QIR_BUILD=${PROJECT_BINARY_DIR}")
