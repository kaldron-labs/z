z_require_zi_test_support()
z_add_unit_tests(
  LIBRARIES Zdf ZiTest PkgConfig::ZZstd ZdfPqCSnappy
  TESTS ZdfPqWireTest)
target_sources(ZdfPqWireTest PRIVATE ../src/ZdfPqRead.cc)
z_add_unit_tests(
  LIBRARIES ZdfPq ZdbMem ZiTest PkgConfig::ZZstd ZdfPqCSnappy
  TESTS ZdfPqLoadTest)
