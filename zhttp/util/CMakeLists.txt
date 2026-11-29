add_library(ZhttpFixtureServer STATIC EXCLUDE_FROM_ALL zhttpd.cc zhttpdutil.cc)
z_target_build_options(ZhttpFixtureServer)
target_compile_definitions(ZhttpFixtureServer PRIVATE ZHTTPD_LIBRARY)
target_include_directories(ZhttpFixtureServer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ZhttpFixtureServer PUBLIC Zhttp)

add_executable(zhttp EXCLUDE_FROM_ALL zhttp.cc)
z_target_build_options(zhttp)
target_link_libraries(zhttp PRIVATE Zhttp)

add_executable(zhttpd EXCLUDE_FROM_ALL zhttpd.cc)
z_target_build_options(zhttpd)
target_link_libraries(zhttpd PRIVATE ZhttpFixtureServer)
