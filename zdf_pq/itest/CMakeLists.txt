z_require_zi_test_support()
z_add_test_executable(ZdfPqPersistenceTest zdfpqpersistencetest.cc)
z_register_tap_test(ZdfPqPersistenceTest)
target_link_libraries(ZdfPqPersistenceTest PRIVATE ZdfPq ZiTest)
add_dependencies(ZdfPqPersistenceTest ZdbSL)
z_set_tap_properties(ZdfPqPersistenceTest PROPERTIES TIMEOUT 180
  ENVIRONMENT "ZDB_MODULE=$<TARGET_FILE:ZdbSL>;ZDF_LIBDIR=$<TARGET_FILE_DIR:Zcomp_lz4>")
