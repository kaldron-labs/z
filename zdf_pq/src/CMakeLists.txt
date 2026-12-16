# zeevt/csnappy 21b8430e9b22bba68c2e2bb882d45fd80cfe4328
add_library(ZdfPqCSnappy OBJECT csnappy/csnappy_compress.c csnappy/csnappy_decompress.c)
set_target_properties(ZdfPqCSnappy PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
install(FILES csnappy/LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/zof"
  RENAME LICENSE.csnappy COMPONENT runtime-df_pq)

z_add_library(ZdfPq
  EXPORTS ZdfPq_EXPORTS
  SOURCES ZdfPq.cc ZdfPqRead.cc ZdfPqWrite.cc
  HEADERS ZdfPqLib.hh ZdfPq.hh
  PRIVATE_HEADERS ZdfPqWire.hh
  PC_REQUIRES_PRIVATE libzstd)
target_link_libraries(ZdfPq PRIVATE PkgConfig::ZZstd ZdfPqCSnappy)
