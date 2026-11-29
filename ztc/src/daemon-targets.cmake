include_guard(GLOBAL)

add_library(ZtcDaemonSupport STATIC EXCLUDE_FROM_ALL
  "${CMAKE_CURRENT_LIST_DIR}/ztcagent_daemon.cc"
  "${CMAKE_CURRENT_LIST_DIR}/ztchub_daemon.cc"
  "${PROJECT_SOURCE_DIR}/zum/example/pinghttp.cc")
z_target_build_options(ZtcDaemonSupport)
target_link_libraries(ZtcDaemonSupport PUBLIC Ztc Zum Zrest Zws ZdbMem)
