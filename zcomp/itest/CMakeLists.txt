z_add_test_executable(ZcompLoadTest zcomploadtest.cc)
target_link_libraries(ZcompLoadTest PRIVATE Zcomp)
add_dependencies(ZcompLoadTest Zcomp_snappy Zcomp_lz4 Zcomp_zstd)
z_register_tap_test(ZcompLoadTest)
z_set_tap_properties(ZcompLoadTest PROPERTIES ENVIRONMENT
  "ZCOMP_SNAPPY_MODULE=$<TARGET_FILE:Zcomp_snappy>;ZCOMP_LZ4_MODULE=$<TARGET_FILE:Zcomp_lz4>;ZCOMP_ZSTD_MODULE=$<TARGET_FILE:Zcomp_zstd>")
