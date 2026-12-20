z_add_test_executable(ZdfArrowInteropTest ../itest/zdfarrowinteroptest.cc)
target_link_libraries(ZdfArrowInteropTest PRIVATE Z::df_arrow)
add_dependencies(ZdfArrowInteropTest Zcomp_lz4 Zcomp_zstd)
z_register_tap_test(ZdfArrowInteropTest)
z_set_tap_properties(ZdfArrowInteropTest PROPERTIES TIMEOUT 45 ENVIRONMENT
  "ZDF_ARROW_LZ4_MODULE=$<TARGET_FILE:Zcomp_lz4>;ZDF_ARROW_ZSTD_MODULE=$<TARGET_FILE:Zcomp_zstd>")
