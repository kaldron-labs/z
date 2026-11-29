include_guard(GLOBAL)

add_executable(ztchub_client EXCLUDE_FROM_ALL "${CMAKE_CURRENT_LIST_DIR}/ztchub_client.cc")
z_target_build_options(ztchub_client)
target_link_libraries(ztchub_client PRIVATE Ztc Zrest Zws)
