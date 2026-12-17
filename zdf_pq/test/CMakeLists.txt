z_require_zi_test_support()
z_add_unit_tests(
  LIBRARIES Zdf ZiTest Zcomp
  TESTS ZdfPqWireTest)
target_sources(ZdfPqWireTest PRIVATE ../src/ZdfPqRead.cc)
add_dependencies(ZdfPqWireTest Zcomp_snappy Zcomp_lz4 Zcomp_zstd)
z_add_unit_tests(
  LIBRARIES ZdfPq ZdbMem ZiTest Zcomp
  TESTS ZdfPqLoadTest)
foreach(test IN ITEMS ZdfPqWireTest ZdfPqLoadTest)
  z_set_tap_properties("${test}" PROPERTIES ENVIRONMENT "ZDF_LIBDIR=$<TARGET_FILE_DIR:Zcomp_lz4>")
endforeach()
