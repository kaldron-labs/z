include("${PROJECT_SOURCE_DIR}/zum/example/targets.cmake")

find_program(Z_FIXTURE_OPENSSL NAMES openssl REQUIRED)

function(z_stage_zum_binaries target)
  set(source "${PROJECT_SOURCE_DIR}/zum/itest")
  add_dependencies("${target}" zum zumd zumping zumpingd ZdbSL)
  set_property(TARGET "${target}" APPEND PROPERTY Z_TAP_FILES
    "$<TARGET_FILE:zum>" zum/src/zum
    "$<TARGET_FILE:zumd>" zum/src/zumd
    "$<TARGET_FILE:zumping>" zum/example/zumping
    "$<TARGET_FILE:zumpingd>" zum/example/zumpingd
    "${source}/zumd.cf" zum/itest/zumd.cf)
  set_tests_properties("${target}" PROPERTIES RUN_SERIAL TRUE)
  set_property(TEST "${target}" APPEND PROPERTY ENVIRONMENT
    "ZDB_MODULE=$<TARGET_FILE:ZdbSL>" "ZDB_CONNECT=fixture.db" "ZUM_CLUSTER_PEER_CONNECT=peer.db")
  get_filename_component(openssl_directory "${Z_FIXTURE_OPENSSL}" DIRECTORY)
  set_property(TEST "${target}" APPEND PROPERTY ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:${openssl_directory}")
endfunction()
