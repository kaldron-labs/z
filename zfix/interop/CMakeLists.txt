find_package(quickfix CONFIG REQUIRED)
find_package(OpenSSL 3.5 REQUIRED COMPONENTS SSL Crypto)
find_program(Z_FIX_INTEROP_SHELL NAMES sh REQUIRED)
find_program(Z_FIX_INTEROP_OPENSSL NAMES openssl REQUIRED)
get_filename_component(node_directory "${Z_NODE_EXECUTABLE}" DIRECTORY)
get_filename_component(openssl_directory "${Z_FIX_INTEROP_OPENSSL}" DIRECTORY)

find_file(Z_QUICKFIX_DICTIONARY NAMES FIX44.xml
  PATHS "${quickfix_DIR}/../../quickfix" NO_DEFAULT_PATH)
if(NOT EXISTS "${Z_QUICKFIX_DICTIONARY}")
  message(FATAL_ERROR "Install the pinned QuickFIX SDK with its FIX44.xml, or set Z_QUICKFIX_DICTIONARY")
endif()
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/quickfix.lock" quickfix_dictionary_pin
  REGEX "^QUICKFIX_FIX44_SHA256=")
string(REPLACE "QUICKFIX_FIX44_SHA256=" "" quickfix_dictionary_pin "${quickfix_dictionary_pin}")
file(SHA256 "${Z_QUICKFIX_DICTIONARY}" quickfix_dictionary_hash)
if(NOT quickfix_dictionary_hash STREQUAL quickfix_dictionary_pin)
  message(FATAL_ERROR "QuickFIX FIX44.xml does not match the pinned dictionary")
endif()

add_library(ZfixQuickFIXPeer STATIC EXCLUDE_FROM_ALL quickfixapp.cc quickfixwire.cc)
z_target_build_options(ZfixQuickFIXPeer)
target_compile_definitions(ZfixQuickFIXPeer PRIVATE "QUICKFIX_DICT_PATH=\"${Z_QUICKFIX_DICTIONARY}\"")
target_link_libraries(ZfixQuickFIXPeer PUBLIC quickfix ZfixLoad Zi)
z_add_test_executable(zfix-quickfix-client quickfix.cc)
z_add_test_executable(zfix-quickfix-server quickfixd.cc)
foreach(target IN ITEMS zfix-quickfix-client zfix-quickfix-server)
  target_link_libraries("${target}" PRIVATE ZfixQuickFIXPeer)
endforeach()

z_require_zi_test_support()
z_add_tap_test(quickfixloadtest)
target_compile_definitions(quickfixloadtest PRIVATE "QUICKFIX_DICT_PATH=\"${Z_QUICKFIX_DICTIONARY}\"")
target_link_libraries(quickfixloadtest PRIVATE ZfixQuickFIXPeer ZiTest)
z_add_test_executable(zfix-interop-nativecodec nativecodec.cc)
target_link_libraries(zfix-interop-nativecodec PRIVATE ZfixLoadFIX)
z_add_test_executable(codec_test codec_test.cc)
target_link_libraries(codec_test PRIVATE quickfix ZfixLoad)
z_add_test_executable(quickfixprobe quickfixprobe.cc)
target_link_libraries(quickfixprobe PRIVATE quickfix Zf OpenSSL::SSL OpenSSL::Crypto)

# Keep the source-relative imports and peer helpers together in the build tree.
set(fixtures
  zfix/interop/codec-test.sh zfix/interop/dependency-test
  zfix/interop/process-test zfix/interop/fault-test zfix/interop/security-test
  zfix/interop/duplicate-test zfix/interop/lifecycle-test zfix/interop/probe-test
  zfix/interop/matrix zfix/interop/fixture-config zfix/interop/fault-proxy
  zfix/interop/quickfix.lock zfix/util/pair-test)
set(fixture_files "")
foreach(path IN LISTS fixtures)
  list(APPEND fixture_files "${PROJECT_SOURCE_DIR}/${path}" "${path}")
endforeach()
z_test_workspace(quickfix-programs fixture_root)
add_custom_target(quickfix-programs)
z_stage_tap_files("${Z_ROLE_TARGET}" quickfix-programs "${fixture_root}" "zfix/interop" "${fixture_files}")
set(staged "${fixture_root}/zfix/interop")

set(fixture_peers
  --native-client "$<TARGET_FILE:zfix>" --native-server "$<TARGET_FILE:zfixd>"
  --quickfix-client "$<TARGET_FILE:zfix-quickfix-client>"
  --quickfix-server "$<TARGET_FILE:zfix-quickfix-server>")
foreach(fixture IN ITEMS codec dependency process fault security duplicate lifecycle probe)
  set(test "zfix-quickfix-${fixture}-test")
  add_custom_target("${test}")
  add_dependencies("${Z_ROLE_TARGET}" "${test}")
  add_dependencies("${test}" quickfix-programs-stage)
  z_test_workspace("${test}" work)
  if(fixture STREQUAL "codec")
    z_add_tap_command("${test}" "${work}" "${Z_FIX_INTEROP_SHELL}" "${staged}/codec-test.sh"
      "$<TARGET_FILE:zfix-interop-nativecodec>" "$<TARGET_FILE:codec_test>" "${Z_QUICKFIX_DICTIONARY}")
    add_dependencies("${test}" zfix-interop-nativecodec codec_test)
  elseif(fixture STREQUAL "dependency")
    z_add_tap_command("${test}" "${work}" "${Z_NODE_EXECUTABLE}" "${staged}/dependency-test"
      "$<TARGET_FILE:quickfixprobe>" "${Z_QUICKFIX_DICTIONARY}")
    add_dependencies("${test}" quickfixprobe)
  else()
    set(args ${fixture_peers})
    if(fixture STREQUAL "duplicate")
      list(REMOVE_ITEM args --native-server "$<TARGET_FILE:zfixd>")
    endif()
    if(NOT fixture MATCHES "^(process|fault)$")
      list(APPEND args --dictionary "${Z_QUICKFIX_DICTIONARY}")
    endif()
    z_add_tap_command("${test}" "${work}" "${Z_NODE_EXECUTABLE}"
      "${staged}/${fixture}-test" ${args})
    add_dependencies("${test}" zfix zfixd zfix-quickfix-client zfix-quickfix-server)
  endif()
  z_append_tap_property("${test}" ENVIRONMENT "Zfix_TEST_OPENSSL=${Z_FIX_INTEROP_OPENSSL}")
  z_append_tap_property("${test}" ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:${node_directory}" "PATH=path_list_prepend:${openssl_directory}")
  z_set_tap_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
endforeach()
z_set_tap_properties(quickfixloadtest PROPERTIES RUN_SERIAL TRUE)

add_subdirectory(sbe)
