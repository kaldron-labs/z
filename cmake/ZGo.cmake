include_guard(GLOBAL)

function(z_require_go minimum)
  find_program(Z_GO_EXECUTABLE NAMES go REQUIRED)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env GOTOOLCHAIN=local
    "${Z_GO_EXECUTABLE}" env GOVERSION
    OUTPUT_VARIABLE go_version OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  if(NOT go_version MATCHES "^go([0-9]+\\.[0-9]+(\\.[0-9]+)?)" OR
      CMAKE_MATCH_1 VERSION_LESS minimum)
    message(FATAL_ERROR "This suite needs Go ${minimum} or newer, found ${go_version}")
  endif()
endfunction()
