z_require_zi_test_support()
z_add_test_executable(ZdfPersistenceTest zdfpersistencetest.cc)
z_register_tap_test(ZdfPersistenceTest)
target_link_libraries(ZdfPersistenceTest PRIVATE Zdf ZiTest)
add_dependencies(ZdfPersistenceTest ZdbSL)
z_set_tap_properties(ZdfPersistenceTest PROPERTIES RUN_SERIAL TRUE TIMEOUT 180
  ENVIRONMENT "ZDB_MODULE=$<TARGET_FILE:ZdbSL>")
