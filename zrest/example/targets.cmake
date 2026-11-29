include_guard(GLOBAL)

foreach(program IN ITEMS zrest zrestd)
  add_executable("${program}" EXCLUDE_FROM_ALL "${CMAKE_CURRENT_LIST_DIR}/${program}.cc")
  z_target_build_options("${program}")
  target_link_libraries("${program}" PRIVATE Zrest)
endforeach()
