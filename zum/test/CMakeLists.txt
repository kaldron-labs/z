include("${PROJECT_SOURCE_DIR}/zum/src/daemon-targets.cmake")
z_require_zi_test_support()
add_library(ZumTestSupport STATIC EXCLUDE_FROM_ALL
  ZumTestSupport.cc ZumTestSupportIdentity.cc ZumTestSupportOIDC.cc
  ZumTestSupportToken.cc ZumTestSupportKeys.cc)
z_target_build_options(ZumTestSupport)
target_link_libraries(ZumTestSupport PUBLIC ZumDaemonSupport ZdbMem)

z_add_unit_tests(LIBRARIES Zum TESTS ZumClientTest)
set(tests
  ZumRecordsTest ZumMgmtTest ZumHTTPTest ZumOAuthTest ZumAuthTest ZumDiscoveryTest
  ZumJWTTest ZumWebAuthnTest ZumSagaCatalogTest ZumSagaIdentityTest ZumSagaOrganizationTest
  ZumSagaAdminTest ZumSagaSessionTest ZumSagaKeysTest ZumRuntimeIdentityTest
  ZumRuntimeOIDCTest ZumRuntimeTokenTest ZumRuntimeRecoveryTest ZumRuntimeKeysTest
  ZumRuntimeManagementTest ZumRuntimeRoleTest ZumRuntimeConsentTest ZumRuntimeRevocationTest
  ZumOIDCHTTPTest ZumSecretTest ZumScopeTest ZumDaemonTest)
z_add_unit_tests(LIBRARIES ZumTestSupport TESTS ${tests})
target_link_libraries(ZumOIDCHTTPTest PRIVATE ZiTest)
set_tests_properties(${tests} ZumClientTest PROPERTIES RUN_SERIAL TRUE)
