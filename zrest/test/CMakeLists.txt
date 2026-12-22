z_add_unit_tests(LIBRARIES Zrest TESTS ZrestTest ZrestOAuthTest)
target_include_directories(ZrestOAuthTest PRIVATE "${PROJECT_SOURCE_DIR}/zrest/itest")
