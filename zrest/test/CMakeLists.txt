z_add_unit_tests(LIBRARIES Zrest TESTS ZrestTest ZrestExampleTest)
target_include_directories(ZrestExampleTest PRIVATE "${PROJECT_SOURCE_DIR}/zrest/example")
