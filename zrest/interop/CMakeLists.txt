include("${PROJECT_SOURCE_DIR}/cmake/ZGo.cmake")
z_require_go(1.22)

z_require_zi_test_support()
set(peer_dir "${CMAKE_CURRENT_SOURCE_DIR}/go")
set(driver_dir "${PROJECT_SOURCE_DIR}/zrest/itest")
foreach(peer IN ITEMS client server zrestprobe zrestua)
  set(input "${driver_dir}/${peer}.go")
  set(module_files "")
  if(peer MATCHES "^(client|server)$")
    set(input "${peer_dir}/${peer}.go")
    set(module_files "${peer_dir}/go.mod" "${peer_dir}/go.sum")
  endif()
  set(output "${CMAKE_CURRENT_BINARY_DIR}/go/${peer}")
  add_custom_command(OUTPUT "${output}"
    COMMAND "${CMAKE_COMMAND}" -E env GOPROXY=off GOTOOLCHAIN=local
      "${Z_GO_EXECUTABLE}" build -mod=readonly -o "${output}" "${input}"
    WORKING_DIRECTORY "${peer_dir}" DEPENDS "${input}" ${module_files} VERBATIM)
  list(APPEND peer_outputs "${output}")
endforeach()
add_custom_target(zrest-go-peers DEPENDS ${peer_outputs})

foreach(peer IN ITEMS zrestoauth zrestoauthd)
  z_add_test_executable("${peer}" "${driver_dir}/${peer}.cc")
  target_link_libraries("${peer}" PRIVATE Zrest)
endforeach()

z_add_test_executable(zrestmatrix "${driver_dir}/zrestmatrix.cc")
target_link_libraries(zrestmatrix PRIVATE Zrest ZiTest)
target_include_directories(zrestmatrix PRIVATE
  "${PROJECT_SOURCE_DIR}/zhttp/test" "${PROJECT_SOURCE_DIR}/zquic/test")
add_dependencies(zrestmatrix zrestoauth zrestoauthd zrest-go-peers)
set_target_properties(zrestmatrix PROPERTIES Z_TAP_DIRECTORY itest)
set_property(TARGET zrestmatrix PROPERTY Z_TAP_FILES
  "$<TARGET_FILE:zrestoauth>" itest/zrestoauth
  "$<TARGET_FILE:zrestoauthd>" itest/zrestoauthd
  "${CMAKE_CURRENT_BINARY_DIR}/go/client" interop/go/client
  "${CMAKE_CURRENT_BINARY_DIR}/go/server" interop/go/server
  "${CMAKE_CURRENT_BINARY_DIR}/go/zrestprobe" itest/zrestprobe
  "${CMAKE_CURRENT_BINARY_DIR}/go/zrestua" itest/zrestua)
z_register_tap_test(zrestmatrix)
z_set_tap_properties(zrestmatrix PROPERTIES RUN_SERIAL TRUE)
