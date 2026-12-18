z_require_zi_test_support()
z_add_unit_tests(LIBRARIES Zdf Zcomp TESTS ZdfCompressTest)
z_add_unit_tests(LIBRARIES Zdf TESTS ZdfStatsTest)
z_add_unit_tests(LIBRARIES Zdf ZdbMem ZiTest TESTS
  ZdfFloatTest ZdfOpenFailureTest ZdfSeriesTest ZdfStoreTest ZdfTest
  ZdfWriteSeriesTest)
foreach(test IN ITEMS
    ZdfCompressTest ZdfFloatTest ZdfOpenFailureTest ZdfStatsTest ZdfSeriesTest ZdfStoreTest ZdfTest
    ZdfWriteSeriesTest)
  z_set_tap_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
endforeach()
foreach(test IN ITEMS ZdfCompressTest ZdfOpenFailureTest ZdfSeriesTest ZdfStoreTest)
  add_dependencies("${test}" Zcomp_snappy Zcomp_lz4 Zcomp_zstd)
  z_set_tap_properties("${test}" PROPERTIES ENVIRONMENT "ZDF_LIBDIR=$<TARGET_FILE_DIR:Zcomp_lz4>")
endforeach()
