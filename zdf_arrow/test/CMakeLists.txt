z_add_unit_tests(LIBRARIES Z::df_arrow TESTS
  ZdfArrowBatchTest ZdfArrowConvertTest ZdfArrowStreamTest ZdfArrowDictionaryTest ZdfArrowFileTest)

target_link_libraries(ZdfArrowConvertTest PRIVATE Z::fb)
target_link_libraries(ZdfArrowDictionaryTest PRIVATE Z::fb)

z_require_zi_test_support()
z_add_unit_tests(LIBRARIES Z::df_arrow ZdbMem ZiTest TESTS ZdfArrowFrameTest)
z_set_tap_properties(ZdfArrowFrameTest PROPERTIES RUN_SERIAL TRUE)
