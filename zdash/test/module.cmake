include_guard(GLOBAL)

add_library(zdash_test MODULE EXCLUDE_FROM_ALL "${CMAKE_CURRENT_LIST_DIR}/ZdashTest.cc")
z_target_build_options(zdash_test)
target_link_libraries(zdash_test PRIVATE ZGtk Ztc)
