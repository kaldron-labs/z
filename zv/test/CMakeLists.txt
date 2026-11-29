z_require_zi_test_support()

z_add_unit_tests(LIBRARIES Zv ZiTest TESTS
  ZvCfTest ZvYAMLTest)

include(toml-support.cmake)
z_require_zv_toml_test()
z_register_tap_test(ZvTOMLTest)
