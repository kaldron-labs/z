z_add_library(Zfb
  EXPORTS ZFB_EXPORTS
  SOURCES ZfbLib.cc Zfb.cc ZfbReflect.cc
  HEADERS ZfbLib.hh Zfb.hh ZfbReflect.hh)

add_executable(zflatc zflatc.cc)
z_target_build_options(zflatc)
target_link_libraries(zflatc PRIVATE Zfb)
z_install_programs(zflatc)
