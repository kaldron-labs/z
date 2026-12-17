foreach(test IN ITEMS Codec Heap Live)
  string(TOLOWER "${test}" name)
  z_add_test_executable(Zarrow${test}Test "zarrow${name}test.cc")
  target_link_libraries(Zarrow${test}Test PRIVATE Z::arrow)
  z_register_tap_test(Zarrow${test}Test)
endforeach()

foreach(test IN ITEMS ZarrowCodecTest ZarrowHeapTest)
  add_dependencies(${test} Zcomp_lz4 Zcomp_zstd)
  z_set_tap_properties(${test} PROPERTIES ENVIRONMENT
    "ZARROW_LZ4_MODULE=$<TARGET_FILE:Zcomp_lz4>;ZARROW_ZSTD_MODULE=$<TARGET_FILE:Zcomp_zstd>")
endforeach()
z_set_tap_properties(ZarrowLiveTest PROPERTIES TIMEOUT 30)
