include_guard(GLOBAL)

add_library(ZdbTest STATIC EXCLUDE_FROM_ALL
  "${CMAKE_CURRENT_LIST_DIR}/ZdbTestRepairSaga.cc"
  "${CMAKE_CURRENT_LIST_DIR}/ZdbTest.cc")
z_target_build_options(ZdbTest)
target_include_directories(ZdbTest PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(ZdbTest PUBLIC ZdbMem)
