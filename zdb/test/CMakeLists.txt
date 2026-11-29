include(support.cmake)
z_add_tap_test(ZdbSagaTest ZdbTestSagaA.cc ZdbTestSagaB.cc ZdbTestRepeatSaga.cc
  ZdbTestLiveSaga.cc ZdbTestRepeatLiveSaga.cc ZdbTestShortSaga.cc ZdbTestChangedSaga.cc
  ZdbTestPayloadSaga.cc ZdbTestRequiredSaga.cc)
z_add_tap_test(ZdbSagaRepeatTest ZdbTestRepeatLiveSaga.cc)
z_add_tap_test(ZdbTelTest)
foreach(test IN ITEMS ZdbSagaTest ZdbSagaRepeatTest ZdbTelTest)
  target_link_libraries("${test}" PRIVATE ZdbTest)
endforeach()
z_add_unit_tests(LIBRARIES ZdbMem TESTS ZtcDBTest ZdbFBTest)
