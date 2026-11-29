z_add_test_executable(zdbpqbench zdbpqbench.cc)
target_link_libraries(zdbpqbench PRIVATE ZdbPQ)
add_dependencies("${Z_ROLE_TARGET}" zdbpqbench)
