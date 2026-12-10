z_require_zi_test_support()
z_add_tap_test(zrestendpoint)
target_link_libraries(zrestendpoint PRIVATE Zrest ZiTest)
target_include_directories(zrestendpoint PRIVATE
  "${PROJECT_SOURCE_DIR}/zhttp/test" "${PROJECT_SOURCE_DIR}/zquic/test")
z_set_tap_properties(zrestendpoint PROPERTIES RUN_SERIAL TRUE)
