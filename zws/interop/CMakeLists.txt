find_program(Z_WS_INTEROP_SHELL NAMES sh REQUIRED)
find_program(Z_WS_INTEROP_TIMEOUT NAMES timeout REQUIRED)

z_add_test_executable(zwsautobahnclient zwsautobahnclient.cc)
target_link_libraries(zwsautobahnclient PRIVATE Zws)
add_dependencies("${Z_ROLE_TARGET}" zwsautobahnclient)

add_custom_target(zws-binance)
add_dependencies(zws-binance zws)
set_target_properties(zws-binance PROPERTIES Z_TAP_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/zwsbinancetest.sh")
z_register_tap_test(zws-binance)
set_property(TARGET "zws-binance" PROPERTY Z_TAP_INTERPRETER "${Z_WS_INTEROP_SHELL}")
set_property(TEST zws-binance APPEND PROPERTY ENVIRONMENT
  "ZWS_CLIENT=$<TARGET_FILE:zws>"
  "ZWS_BINANCE_TAP=1" "ZWS_TIMEOUT=${Z_WS_INTEROP_TIMEOUT}")
