include("${PROJECT_SOURCE_DIR}/cmake/ZGo.cmake")
z_require_go(1.26)
find_program(Z_GRPC_PROTOC NAMES protoc REQUIRED)
find_program(Z_GRPC_PROTOC_GO NAMES protoc-gen-go REQUIRED)
find_program(Z_GRPC_PROTOC_GO_GRPC NAMES protoc-gen-go-grpc REQUIRED)
find_program(Z_GRPC_INTEROP_SHELL NAMES sh REQUIRED)
find_program(Z_GRPC_INTEROP_OPENSSL NAMES openssl REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
execute_process(COMMAND "${Z_GRPC_PROTOC_GO}" --version
  OUTPUT_VARIABLE go_generator_version OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${Z_GRPC_PROTOC_GO_GRPC}" --version
  OUTPUT_VARIABLE grpc_generator_version OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT go_generator_version STREQUAL "protoc-gen-go v1.36.12" OR
    NOT grpc_generator_version MATCHES "^protoc-gen-go-grpc v?1\\.6\\.2$")
  message(FATAL_ERROR "The zgrpc peer requires protoc-gen-go 1.36.12 and protoc-gen-go-grpc 1.6.2")
endif()

foreach(role IN ITEMS client server)
  z_add_test_executable("zgrpcgo${role}" "zgrpcgo${role}.cc")
  target_link_libraries("zgrpcgo${role}" PRIVATE Zgrpc)
endforeach()

set(go_directory "${CMAKE_CURRENT_BINARY_DIR}/go")
set(go_files go.mod go.sum main.go peer.go peer_test.go h3/main.go h3/main_test.go)
foreach(file IN LISTS go_files)
  configure_file("go/${file}" "${go_directory}/${file}" COPYONLY)
  list(APPEND go_inputs "${go_directory}/${file}")
endforeach()
set(proto "${CMAKE_CURRENT_SOURCE_DIR}/zgrpc.proto")
set(go_bindings "${go_directory}/pb/zgrpc.pb.go" "${go_directory}/pb/zgrpc_grpc.pb.go")
add_custom_command(OUTPUT ${go_bindings}
  COMMAND "${Z_GRPC_PROTOC}" "-I${CMAKE_CURRENT_SOURCE_DIR}"
    "--plugin=protoc-gen-go=${Z_GRPC_PROTOC_GO}"
    "--plugin=protoc-gen-go-grpc=${Z_GRPC_PROTOC_GO_GRPC}"
    "--go_out=${go_directory}" --go_opt=module=zgrpc-interop
    "--go-grpc_out=${go_directory}" --go-grpc_opt=module=zgrpc-interop "${proto}"
  DEPENDS "${proto}" "${Z_GRPC_PROTOC}" "${Z_GRPC_PROTOC_GO}" "${Z_GRPC_PROTOC_GO_GRPC}" VERBATIM)

set(go_environment "${CMAKE_COMMAND}" -E env GOPROXY=off GOSUMDB=off GOTOOLCHAIN=local)
foreach(peer IN ITEMS zgrpcpeer zgrpch3peer)
  set(package .)
  if(peer STREQUAL "zgrpch3peer")
    set(package ./h3)
  endif()
  set(output "${go_directory}/${peer}")
  add_custom_command(OUTPUT "${output}"
    COMMAND ${go_environment} "${Z_GO_EXECUTABLE}" build -mod=readonly -p 1 -o "${output}" "${package}"
    WORKING_DIRECTORY "${go_directory}" DEPENDS ${go_inputs} ${go_bindings} VERBATIM)
endforeach()
add_custom_target(zgrpc-go-peers DEPENDS "${go_directory}/zgrpcpeer" "${go_directory}/zgrpch3peer")

function(z_add_grpc_peer_test test runner peer dependency)
  add_custom_target("${test}")
  add_dependencies("${test}" zgrpcgoclient zgrpcgoserver "${dependency}")
  set_target_properties("${test}" PROPERTIES Z_TAP_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/run-peer.sh")
  z_register_tap_test("${test}")
  set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
  get_filename_component(openssl_dir "${Z_GRPC_INTEROP_OPENSSL}" DIRECTORY)
  set_property(TARGET "${test}" PROPERTY Z_TAP_INTERPRETER "${Z_GRPC_INTEROP_SHELL}")
  set_property(TEST "${test}" APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${openssl_dir}")
  set_property(TEST "${test}" APPEND PROPERTY ENVIRONMENT
    "Z_GRPC_PEER=${peer}"
    "Z_GRPC_PYTHON=${Python3_EXECUTABLE}" "Z_GRPC_RUNNER=${CMAKE_CURRENT_SOURCE_DIR}/${runner}"
    "Z_GRPC_CLIENT=$<TARGET_FILE:zgrpcgoclient>" "Z_GRPC_SERVER=$<TARGET_FILE:zgrpcgoserver>")
endfunction()

z_add_grpc_peer_test(zgrpc-go-h2 run-go.py "${go_directory}/zgrpcpeer" zgrpc-go-peers)
z_add_grpc_peer_test(zgrpc-go-h3 run-go.py "${go_directory}/zgrpch3peer" zgrpc-go-peers)
set_property(TEST zgrpc-go-h3 APPEND PROPERTY ENVIRONMENT "Z_GRPC_GO_H3=1")

option(Z_GRPC_DOTNET_INTEROP "Add the independent grpc-dotnet HTTP/3 peer" OFF)
if(Z_GRPC_DOTNET_INTEROP)
  find_program(Z_GRPC_DOTNET NAMES dotnet REQUIRED)
  set(dotnet_root "${CMAKE_CURRENT_BINARY_DIR}/dotnet-peer")
  set(dotnet_project "${dotnet_root}/dotnet/Peer.csproj")
  set(dotnet_lock "${dotnet_root}/packages.lock.toml")
  configure_file(dotnet/Peer.csproj "${dotnet_project}" COPYONLY)
  configure_file(dotnet/Program.cs "${dotnet_root}/dotnet/Program.cs" COPYONLY)
  configure_file(dotnet/packages.lock.toml "${dotnet_lock}" COPYONLY)
  configure_file(zgrpc.proto "${dotnet_root}/zgrpc.proto" COPYONLY)
  file(MAKE_DIRECTORY "${dotnet_root}/dotnet/obj" "${dotnet_root}/empty-feed")
  execute_process(COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/toml-to-json" "${dotnet_lock}"
    OUTPUT_FILE "${dotnet_root}/dotnet/obj/packages.lock.json" COMMAND_ERROR_IS_FATAL ANY)
  set(dotnet_environment "${CMAKE_COMMAND}" -E env DOTNET_CLI_TELEMETRY_OPTOUT=1)
  set(dotnet_binary "${dotnet_root}/dotnet/bin/Release/net10.0/Peer")
  add_custom_command(OUTPUT "${dotnet_binary}"
    COMMAND ${dotnet_environment} "${Z_GRPC_DOTNET}" restore --locked-mode
      --source "${dotnet_root}/empty-feed" -p:NuGetAudit=false "${dotnet_project}"
    COMMAND ${dotnet_environment} "${Z_GRPC_DOTNET}" build --no-restore -c Release -m:1 "${dotnet_project}"
    DEPENDS "${dotnet_project}" "${dotnet_lock}" "${dotnet_root}/dotnet/Program.cs" "${dotnet_root}/zgrpc.proto"
    VERBATIM)
  add_custom_target(zgrpc-dotnet-peer DEPENDS "${dotnet_binary}")
  z_add_grpc_peer_test(zgrpc-dotnet-h3 run-dotnet.py "${dotnet_binary}" zgrpc-dotnet-peer)
endif()
