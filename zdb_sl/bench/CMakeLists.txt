z_add_test_executable(zdbslbench zdbslbench.cc)
target_link_libraries(zdbslbench PRIVATE Zt PkgConfig::ZSQLite)
add_dependencies("${Z_ROLE_TARGET}" zdbslbench)
