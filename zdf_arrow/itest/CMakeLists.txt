foreach(test IN ITEMS Codec Heap Live)
  string(TOLOWER "${test}" name)
  z_add_test_executable(ZdfArrow${test}Test "zdfarrow${name}test.cc")
  target_link_libraries(ZdfArrow${test}Test PRIVATE Z::df_arrow)
  z_register_tap_test(ZdfArrow${test}Test)
endforeach()

foreach(test IN ITEMS ZdfArrowCodecTest ZdfArrowHeapTest)
  add_dependencies(${test} Zcomp_lz4 Zcomp_zstd)
  z_set_tap_properties(${test} PROPERTIES ENVIRONMENT
    "ZDF_ARROW_LZ4_MODULE=$<TARGET_FILE:Zcomp_lz4>;ZDF_ARROW_ZSTD_MODULE=$<TARGET_FILE:Zcomp_zstd>")
endforeach()
z_set_tap_properties(ZdfArrowLiveTest PROPERTIES TIMEOUT 30)
