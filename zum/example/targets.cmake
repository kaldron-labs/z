include_guard(GLOBAL)

add_executable(zumpingd EXCLUDE_FROM_ALL
  "${CMAKE_CURRENT_LIST_DIR}/zumpingd.cc" "${CMAKE_CURRENT_LIST_DIR}/pinghttp.cc")
add_executable(zumping EXCLUDE_FROM_ALL "${CMAKE_CURRENT_LIST_DIR}/zumping.cc")
foreach(program IN ITEMS zumpingd zumping)
  z_target_build_options("${program}")
  target_link_libraries("${program}" PRIVATE Zum Zrest)
endforeach()
