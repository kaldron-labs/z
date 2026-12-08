z_require_zi_test_support()
z_add_tap_test(zdffptest)
target_link_libraries(zdffptest PRIVATE Zdf ZiTest)
set_tests_properties(zdffptest PROPERTIES RUN_SERIAL TRUE)
