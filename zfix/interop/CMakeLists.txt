find_package(quickfix CONFIG REQUIRED)
find_package(OpenSSL 3.5 REQUIRED COMPONENTS SSL Crypto)
find_program(Z_FIX_INTEROP_SHELL NAMES sh REQUIRED)
find_program(Z_FIX_INTEROP_OPENSSL NAMES openssl REQUIRED)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_program(Z_FIX_INTEROP_FLOCK NAMES flock REQUIRED)
  get_filename_component(flock_directory "${Z_FIX_INTEROP_FLOCK}" DIRECTORY)
endif()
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

set(peer_runner "${CMAKE_CURRENT_SOURCE_DIR}/run-peer-test.sh")
foreach(fixture IN ITEMS codec dependency process fault security duplicate lifecycle probe)
  set(test "zfix-quickfix-${fixture}-test")
  z_add_staged_tap_script("${test}" "${peer_runner}" "${Z_FIX_INTEROP_SHELL}")
  set_property(TARGET "${test}" PROPERTY Z_TAP_FILES "${peer_runner}" run-peer-test.sh)
  set_property(TEST "${test}" APPEND PROPERTY ENVIRONMENT
    "Z_FIX_FIXTURE=${fixture}" "Z_FIX_SCRIPTS=${CMAKE_CURRENT_SOURCE_DIR}"
    "Z_FIX_NODE=${Z_NODE_EXECUTABLE}" "ZPROVE_JS=${ZPROVE_JS}"
    "ZFIX_TEST_OPENSSL=${Z_FIX_INTEROP_OPENSSL}"
    "Z_FIX_DICTIONARY=${Z_QUICKFIX_DICTIONARY}"
    "Z_FIX_NATIVE_CLIENT=$<TARGET_FILE:zfix>" "Z_FIX_NATIVE_SERVER=$<TARGET_FILE:zfixd>"
    "Z_FIX_PEER_CLIENT=$<TARGET_FILE:zfix-quickfix-client>"
    "Z_FIX_PEER_SERVER=$<TARGET_FILE:zfix-quickfix-server>"
    "Z_FIX_NATIVE_CODEC=$<TARGET_FILE:zfix-interop-nativecodec>" "Z_FIX_PEER_CODEC=$<TARGET_FILE:codec_test>"
    "Z_FIX_PEER_PROBE=$<TARGET_FILE:quickfixprobe>")
  if(fixture STREQUAL "codec")
    add_dependencies("${test}" zfix-interop-nativecodec codec_test)
  elseif(fixture STREQUAL "dependency")
    add_dependencies("${test}" quickfixprobe)
    if(flock_directory)
      set_property(TEST "${test}" APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${flock_directory}")
    endif()
  else()
    add_dependencies("${test}" zfix zfixd zfix-quickfix-client zfix-quickfix-server)
  endif()
  set_property(TEST "${test}" APPEND PROPERTY ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:${node_directory}" "PATH=path_list_prepend:${openssl_directory}")
  set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
endforeach()
set_tests_properties(quickfixloadtest PROPERTIES RUN_SERIAL TRUE)

add_subdirectory(sbe)
