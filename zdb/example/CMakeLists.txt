add_executable(zdbsaga EXCLUDE_FROM_ALL zdbsaga.cc zdbsaga_transfer.cc zdbsaga_tables.cc)
z_target_build_options(zdbsaga)
target_link_libraries(zdbsaga PRIVATE ZdbMem)
add_dependencies("${Z_ROLE_TARGET}" zdbsaga)
