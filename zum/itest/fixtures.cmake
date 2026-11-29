include("${PROJECT_SOURCE_DIR}/zum/example/targets.cmake")

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(Z_FIXTURE_OPENSSL NAMES openssl REQUIRED)
execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import cryptography"
  RESULT_VARIABLE result ERROR_QUIET)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "Zum process fixtures need Python cryptography in ${Python3_EXECUTABLE}")
endif()

function(z_stage_zum_fixtures target)
  set(source "${PROJECT_SOURCE_DIR}/zum/itest")
  add_dependencies("${target}" zum zumd zumping zumpingd ZdbSL)
  set_property(TARGET "${target}" APPEND PROPERTY Z_TAP_FILES
    "$<TARGET_FILE:zum>" zum/src/zum
    "$<TARGET_FILE:zumd>" zum/src/zumd
    "$<TARGET_FILE:zumping>" zum/example/zumping
    "$<TARGET_FILE:zumpingd>" zum/example/zumpingd
    "${source}/zumd.cf" zum/itest/zumd.cf
    "${source}/zumhttp.py" zum/itest/zumhttp.py
    "${source}/zumidp.py" zum/itest/zumidp.py)
  set_tests_properties("${target}" PROPERTIES RUN_SERIAL TRUE)
  set_property(TEST "${target}" APPEND PROPERTY ENVIRONMENT
    "PYTHONPATH=${PROJECT_SOURCE_DIR}/zi/itest:../../zum/itest"
    "PYTHONDONTWRITEBYTECODE=1" "ZDB_MODULE=$<TARGET_FILE:ZdbSL>"
    "ZDB_CONNECT=fixture.db" "ZUM_CLUSTER_PEER_CONNECT=peer.db")
  get_filename_component(openssl_directory "${Z_FIXTURE_OPENSSL}" DIRECTORY)
  get_filename_component(python_directory "${Python3_EXECUTABLE}" DIRECTORY)
  set_property(TEST "${target}" APPEND PROPERTY ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:${openssl_directory}"
    "PATH=path_list_prepend:${python_directory}")
endfunction()
