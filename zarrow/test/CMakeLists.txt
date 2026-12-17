z_add_unit_tests(LIBRARIES Z::arrow TESTS
  ZarrowBatchTest ZarrowConvertTest ZarrowStreamTest ZarrowDictionaryTest ZarrowFileTest)

target_link_libraries(ZarrowConvertTest PRIVATE Z::fb)
target_link_libraries(ZarrowDictionaryTest PRIVATE Z::fb)
