add_library(ZfixLoad STATIC load.cc load_run.cc)
z_target_build_options(ZfixLoad)
target_link_libraries(ZfixLoad PUBLIC Zf)
target_include_directories(ZfixLoad PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

add_library(ZfixLoadFIX STATIC load_fix.cc)
z_target_build_options(ZfixLoadFIX)
target_link_libraries(ZfixLoadFIX PUBLIC Zfix ZfixLoad)

add_library(ZfixLoadNative STATIC load_native.cc)
z_target_build_options(ZfixLoadNative)
target_link_libraries(ZfixLoadNative PUBLIC ZfixLoadFIX)

foreach(program IN ITEMS zfix zfixd)
  add_executable("${program}" "${program}.cc")
  z_target_build_options("${program}")
  target_link_libraries("${program}" PRIVATE ZfixLoadNative)
endforeach()
z_install_programs(zfix zfixd)
