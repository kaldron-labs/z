include("${PROJECT_SOURCE_DIR}/cmake/ZHostTools.cmake")
z_host_tool(zprotoc zpb/src protoc)
z_require_zi_test_support()

function(z_pb_generate result stem schema)
  cmake_parse_arguments(PARSE_ARGV 3 fixture "" "EXPORT" "IMPORTS")
  if(fixture_EXPORT)
    set(export_args --export "${fixture_EXPORT}")
  endif()
  set(inputs "${CMAKE_CURRENT_SOURCE_DIR}/${schema}")
  foreach(import IN LISTS fixture_IMPORTS)
    list(APPEND inputs "${CMAKE_CURRENT_SOURCE_DIR}/${import}")
  endforeach()
  set(output "${CMAKE_CURRENT_BINARY_DIR}/${stem}")
  add_custom_command(OUTPUT "${output}.hh" "${output}.cc"
    COMMAND ${Z_DEPENDENCY_COMMAND} "$<TARGET_FILE:${protoc}>" -I "${CMAKE_CURRENT_SOURCE_DIR}"
      "${CMAKE_CURRENT_SOURCE_DIR}/${schema}" -o "${stem}" ${export_args}
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${protoc}" ${inputs} VERBATIM)
  set("${result}" "${output}.hh;${output}.cc" PARENT_SCOPE)
endfunction()

z_pb_generate(simple simple zprotoc_simple.proto EXPORT ZpbAPI)
z_pb_generate(proto2 proto2 zprotoc_proto2.proto)
z_pb_generate(base zprotoc_base zprotoc_base.proto)
z_pb_generate(user zprotoc_user zprotoc_import/user.proto IMPORTS zprotoc_base.proto)
z_pb_generate(values zprotoc_values zprotoc_values.proto)
z_pb_generate(address zprotoc_address zprotoc_address.proto)
z_pb_generate(row zprotoc_values_row zprotoc_values_row.proto IMPORTS
  zprotoc_values.proto zprotoc_address.proto)

z_add_test_executable(zprotocconsumer zprotocconsumer.cc ${simple})
z_add_test_executable(zprotocimport zprotocimport.cc ${base} ${user})
z_add_tap_test(zprotocproto2 ${proto2})
z_add_tap_test(zprotocvalues ${values} ${address} ${row})
z_add_tap_test(zprotoctest)
add_dependencies(zprotoctest zprotoc zprotocconsumer zprotocimport)
target_compile_definitions(zprotoctest PRIVATE "Zprotoc_PROGRAM=\"$<TARGET_FILE:zprotoc>\"")
target_link_libraries(zprotoctest PRIVATE ZiTest)
foreach(target IN ITEMS zprotocconsumer zprotocimport zprotocproto2 zprotocvalues zprotoctest)
  target_include_directories("${target}" PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
  target_link_libraries("${target}" PRIVATE Zpb)
endforeach()
