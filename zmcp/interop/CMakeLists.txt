include("${PROJECT_SOURCE_DIR}/cmake/ZGo.cmake")
include("${PROJECT_SOURCE_DIR}/zmcp/example/targets.cmake")
z_require_go(1.26.0)

set(peer "${CMAKE_CURRENT_BINARY_DIR}/zmcp-go-suite")
add_custom_command(OUTPUT "${peer}"
  COMMAND "${CMAKE_COMMAND}" -E env GOPROXY=off GOTOOLCHAIN=local
    "${Z_GO_EXECUTABLE}" test -mod=readonly -c -o "${peer}"
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  DEPENDS go.mod go.sum interop_test.go VERBATIM)
add_custom_target(zmcp-go-interop DEPENDS "${peer}")
add_dependencies(zmcp-go-interop zmcp zmcpd)
set_target_properties(zmcp-go-interop PROPERTIES
  Z_TAP_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/run-go-tap.sh"
  Z_TAP_DIRECTORY interop)
set_property(TARGET zmcp-go-interop PROPERTY Z_TAP_FILES
  "${peer}" interop/zmcp-go-suite
  "$<TARGET_FILE:zmcp>" example/zmcp
  "$<TARGET_FILE:zmcpd>" example/zmcpd)
z_register_tap_test(zmcp-go-interop)
set_tests_properties(zmcp-go-interop PROPERTIES RUN_SERIAL TRUE)
