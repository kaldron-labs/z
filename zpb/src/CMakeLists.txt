z_add_library(Zpb
  EXPORTS ZPB_EXPORTS
  SOURCES ZpbLib.cc Zpb.cc ZpbReflect.cc
  HEADERS ZpbLib.hh Zpb.hh ZpbReflect.hh)

add_executable(zprotoc zprotoc.cc)
z_target_build_options(zprotoc)
target_link_libraries(zprotoc PRIVATE Zpb)
z_install_programs(zprotoc)
