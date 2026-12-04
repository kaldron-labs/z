find_program(Z_UM_JWT_SHELL NAMES sh REQUIRED)
find_program(Z_UM_JWT_OPENSSL NAMES openssl REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

z_add_test_executable(zumjwtinterop zumjwtinterop.cc)
target_link_libraries(zumjwtinterop PRIVATE Zum Ztls)
set_target_properties(zumjwtinterop PROPERTIES Z_TAP_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/jwt-openssl.sh")
z_register_tap_test(zumjwtinterop)
set_property(TARGET "zumjwtinterop" PROPERTY Z_TAP_INTERPRETER "${Z_UM_JWT_SHELL}")
set_property(TEST zumjwtinterop APPEND PROPERTY ENVIRONMENT
  "ZUM_JWT_VERIFIER=$<TARGET_FILE:zumjwtinterop>"
  "ZUM_JWT_OPENSSL=${Z_UM_JWT_OPENSSL}" "ZUM_JWT_PYTHON=${Python3_EXECUTABLE}")
