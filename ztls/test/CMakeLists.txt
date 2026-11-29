z_require_zi_test_support()
z_add_unit_tests(LIBRARIES Ztls ZiTest TESTS
  ZtlsCryptoTest ZtlsCryptoFailTest ZtlsInitTest ZtlsKDFTest ZtlsAEADTest
  ZtlsPKTest ZtlsX25519Test ZtlsKEMTest ZtlsHybridTest ZtlsHPKETest ZtlsAgeTest
  ZtlsVaultTest ZtlsBufferTest ZtlsAsyncTest ZtlsSecTest ZtlsTxPacketTest
  ZtlsRxPacketTest ZtlsRxStubTest ZtlsRawHandshakeTest ZtlsEngineObjectTest)

if(NOT WIN32)
  z_add_unit_tests(LIBRARIES Ztls ZiTest TESTS ZtlsVaultSSTest)
endif()

add_library(ZtlsVaultFixture MODULE EXCLUDE_FROM_ALL ZtlsVaultFixture.cc)
z_target_build_options(ZtlsVaultFixture)
target_compile_definitions(ZtlsVaultFixture PRIVATE ZtlsExports=1)
target_link_libraries(ZtlsVaultFixture PRIVATE Ztls)
target_compile_definitions(ZtlsVaultTest PRIVATE ZtlsVaultFixturePath="$<TARGET_FILE:ZtlsVaultFixture>")
add_dependencies(ZtlsVaultTest ZtlsVaultFixture)

find_program(Z_GO_EXECUTABLE NAMES go REQUIRED)
add_executable(ZtlsTestKeygen EXCLUDE_FROM_ALL ZtlsTestKeygen.cc)
z_target_build_options(ZtlsTestKeygen)
target_link_libraries(ZtlsTestKeygen PRIVATE Ztls ZiTest)
foreach(test IN ITEMS ZtlsAgeTest ZtlsX25519Test ZtlsHybridTest ZtlsHPKETest)
  add_dependencies("${test}" ZtlsTestKeygen)
  target_compile_definitions("${test}" PRIVATE
    ZtlsFixtureGo="${Z_GO_EXECUTABLE}"
    ZtlsFixtureDir=".ztls-test-keys-v1"
    ZtlsFixtureSource="${CMAKE_CURRENT_SOURCE_DIR}/keyfixture"
    ZtlsFixtureKeygen="$<TARGET_FILE:ZtlsTestKeygen>")
  set_property(TEST "${test}" APPEND PROPERTY ENVIRONMENT GOPROXY=off GOSUMDB=off)
endforeach()
