include(../interop/ZcompReference.cmake)

z_add_test_executable(zcompbench zcompbench.cc)
target_link_libraries(zcompbench PRIVATE Zcomp ZcompReference)
target_compile_definitions(zcompbench PRIVATE
  Zcomp_SNAPPY_MODULE="$<TARGET_FILE:Zcomp_snappy>"
  Zcomp_LZ4_MODULE="$<TARGET_FILE:Zcomp_lz4>"
  Zcomp_ZSTD_MODULE="$<TARGET_FILE:Zcomp_zstd>")
add_dependencies(zcompbench Zcomp_snappy Zcomp_lz4 Zcomp_zstd)
add_dependencies("${Z_ROLE_TARGET}" zcompbench)
