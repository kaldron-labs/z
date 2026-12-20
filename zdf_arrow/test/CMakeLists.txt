z_add_unit_tests(LIBRARIES Z::df_arrow TESTS
  ZdfArrowBatchTest ZdfArrowConvertTest ZdfArrowStreamTest ZdfArrowDictionaryTest ZdfArrowFileTest)

target_link_libraries(ZdfArrowConvertTest PRIVATE Z::fb)
target_link_libraries(ZdfArrowDictionaryTest PRIVATE Z::fb)
