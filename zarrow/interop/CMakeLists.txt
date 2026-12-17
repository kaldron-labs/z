z_add_test_executable(ZarrowInteropTest ../itest/zarrowinteroptest.cc)
target_link_libraries(ZarrowInteropTest PRIVATE Z::arrow)
add_dependencies(ZarrowInteropTest Zcomp_lz4 Zcomp_zstd)
z_register_tap_test(ZarrowInteropTest)
z_set_tap_properties(ZarrowInteropTest PROPERTIES TIMEOUT 45 ENVIRONMENT
  "ZARROW_LZ4_MODULE=$<TARGET_FILE:Zcomp_lz4>;ZARROW_ZSTD_MODULE=$<TARGET_FILE:Zcomp_zstd>")
