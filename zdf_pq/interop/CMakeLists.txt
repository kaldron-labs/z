z_require_zi_test_support()
find_package(PkgConfig REQUIRED)
pkg_check_modules(ZParquet REQUIRED IMPORTED_TARGET parquet)

z_add_test_executable(ZdfPqPeer zdfpqpeer.cc)
target_link_libraries(ZdfPqPeer PRIVATE PkgConfig::ZParquet)
target_compile_features(ZdfPqPeer PRIVATE cxx_std_23)

z_add_test_executable(ZdfPqInteropTest ../itest/zdfpqpersistencetest.cc)
z_register_tap_test(ZdfPqInteropTest)
target_link_libraries(ZdfPqInteropTest PRIVATE ZdfPq ZiTest)
add_dependencies(ZdfPqInteropTest ZdbSL ZdfPqPeer)
z_set_tap_properties(ZdfPqInteropTest PROPERTIES TIMEOUT 180 ENVIRONMENT
  "ZDB_MODULE=$<TARGET_FILE:ZdbSL>;ZDF_LIBDIR=$<TARGET_FILE_DIR:Zcomp_lz4>;ZDF_PQ_PEER=$<TARGET_FILE:ZdfPqPeer>")
