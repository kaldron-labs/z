z_require_zi_test_support()

z_add_unit_tests(LIBRARIES Zv ZiTest TESTS
  ZvCfTest ZvYAMLTest ZvTOMLTest)

target_include_directories(ZvTOMLTest PRIVATE "${PROJECT_SOURCE_DIR}/zf/test")
target_compile_definitions(ZvTOMLTest PRIVATE ZV_TOML_TEST_SRCDIR="${CMAKE_CURRENT_SOURCE_DIR}")
