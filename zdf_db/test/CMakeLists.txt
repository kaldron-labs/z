z_require_zi_test_support()
z_add_unit_tests(LIBRARIES ZdfDB Zcomp TESTS ZdfCompressTest)
z_add_unit_tests(LIBRARIES ZdfDB TESTS ZdfStatsTest)
z_add_unit_tests(LIBRARIES ZdfDB ZdbMem ZiTest TESTS
  ZdfFloatTest ZdfOpenFailureTest ZdfColumnTest ZdfDBStoreTest ZdfTest
  ZdfWriteColumnTest)
foreach(test IN ITEMS
    ZdfCompressTest ZdfFloatTest ZdfOpenFailureTest ZdfStatsTest ZdfColumnTest ZdfDBStoreTest ZdfTest
    ZdfWriteColumnTest)
  z_set_tap_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
endforeach()
foreach(test IN ITEMS ZdfCompressTest ZdfOpenFailureTest ZdfColumnTest ZdfDBStoreTest)
  add_dependencies("${test}" Zcomp_snappy Zcomp_lz4 Zcomp_zstd)
  z_set_tap_properties("${test}" PROPERTIES ENVIRONMENT "ZDF_LIBDIR=$<TARGET_FILE_DIR:Zcomp_lz4>")
endforeach()
z_add_unit_tests(LIBRARIES Z::df_arrow ZdfDB ZdbMem ZiTest TESTS ZdfArrowTableTest)
z_set_tap_properties(ZdfArrowTableTest PROPERTIES RUN_SERIAL TRUE)
