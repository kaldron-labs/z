option(Z_PB_CANONICAL_INTEROP "Build the canonical C++ Protobuf peer" ON)
option(Z_PB_GO_INTEROP "Build the Go Protobuf peer" OFF)

if(NOT Z_PB_CANONICAL_INTEROP AND NOT Z_PB_GO_INTEROP)
  message(FATAL_ERROR "Enable at least one Zpb interoperability peer")
endif()

if(Z_PB_GO_INTEROP)
  include("${PROJECT_SOURCE_DIR}/cmake/ZGo.cmake")
  z_require_go(1.23)
  z_require_zi_test_support()
  set(go_dir "${CMAKE_CURRENT_SOURCE_DIR}/go")
  set(peer "${CMAKE_CURRENT_BINARY_DIR}/zpbpeer${CMAKE_EXECUTABLE_SUFFIX}")
  add_custom_command(OUTPUT "${peer}"
    COMMAND "${CMAKE_COMMAND}" -E env GOPROXY=off GOTOOLCHAIN=local
      "${Z_GO_EXECUTABLE}" build -mod=readonly -o "${peer}" main.go
    WORKING_DIRECTORY "${go_dir}"
    DEPENDS "${go_dir}/main.go" "${go_dir}/go.mod" "${go_dir}/go.sum" VERBATIM)
  add_custom_target(zpb-go-peer DEPENDS "${peer}")
  z_add_test_executable(zpbgotest "${PROJECT_SOURCE_DIR}/zpb/itest/zpbgotest.cc")
  target_compile_definitions(zpbgotest PRIVATE "ZPB_GO_PEER=\"${peer}\"")
  target_link_libraries(zpbgotest PRIVATE Zpb ZiTest)
  add_dependencies(zpbgotest zpb-go-peer)
  z_register_tap_test(zpbgotest)
endif()

if(NOT Z_PB_CANONICAL_INTEROP)
  return()
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(ZProtobuf REQUIRED IMPORTED_TARGET protobuf>=25)
include("${PROJECT_SOURCE_DIR}/cmake/ZHostTools.cmake")
z_host_tool(zprotoc zpb/src protoc)

set(fixture "${PROJECT_SOURCE_DIR}/zpb/itest")
set(interop "${CMAKE_CURRENT_SOURCE_DIR}/zpbinterop_generated.proto")
set(values "${fixture}/zprotoc_values.proto")
set(address "${fixture}/zprotoc_address.proto")
set(row "${fixture}/zprotoc_values_row.proto")
set(generated "")
foreach(stem IN ITEMS interop zprotoc_values zprotoc_address zprotoc_values_row)
  if(stem STREQUAL "interop")
    set(input "${interop}")
  else()
    set(input "${fixture}/${stem}.proto")
  endif()
  set(output "${CMAKE_CURRENT_BINARY_DIR}/${stem}")
  add_custom_command(OUTPUT "${output}.hh" "${output}.cc"
    COMMAND ${Z_DEPENDENCY_COMMAND} "$<TARGET_FILE:${protoc}>" -I "${fixture}" "${input}" -o "${stem}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${protoc}" "${input}" "${values}" "${address}" VERBATIM)
  list(APPEND generated "${output}.hh" "${output}.cc")
endforeach()
z_add_tap_test(zpbinterop ${generated})
target_include_directories(zpbinterop PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(zpbinterop PRIVATE
  "ZPB_INTEROP_PROTO=\"${interop}\"" "ZPB_VALUES_PROTO=\"${values}\""
  "ZPB_ADDRESS_PROTO=\"${address}\"" "ZPB_VALUES_ROW_PROTO=\"${row}\"")
target_link_libraries(zpbinterop PRIVATE Zpb PkgConfig::ZProtobuf)
