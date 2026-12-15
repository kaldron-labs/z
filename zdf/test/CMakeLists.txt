z_require_zi_test_support()
z_add_unit_tests(LIBRARIES Zdf TESTS ZdfCompressTest ZdfStatsTest)
z_add_unit_tests(LIBRARIES Zdf ZdbMem ZiTest TESTS
  ZdfFloatTest ZdfOpenFailureTest ZdfSeriesTest ZdfStoreTest ZdfTest)
foreach(test IN ITEMS
    ZdfCompressTest ZdfFloatTest ZdfOpenFailureTest ZdfStatsTest ZdfSeriesTest ZdfStoreTest ZdfTest)
  z_set_tap_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
endforeach()
