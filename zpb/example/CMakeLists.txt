include("${PROJECT_SOURCE_DIR}/cmake/ZHostTools.cmake")
z_host_tool(zprotoc zpb/src protoc)
set(schema "${CMAKE_CURRENT_SOURCE_DIR}/zpbexample.proto")
set(output "${CMAKE_CURRENT_BINARY_DIR}/note")
add_custom_command(OUTPUT "${output}.cc" "${output}.hh"
  COMMAND ${Z_DEPENDENCY_COMMAND} "$<TARGET_FILE:${protoc}>" "${schema}" -o note
  WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
  DEPENDS "${protoc}" "${schema}" VERBATIM)
add_executable(zpbexample EXCLUDE_FROM_ALL zpbexample.cc "${output}.cc" "${output}.hh")
z_target_build_options(zpbexample)
target_include_directories(zpbexample PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(zpbexample PRIVATE Zpb)
add_dependencies("${Z_ROLE_TARGET}" zpbexample)
