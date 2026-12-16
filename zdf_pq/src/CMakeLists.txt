z_add_library(ZdfPq
  EXPORTS ZdfPq_EXPORTS
  SOURCES ZdfPq.cc ZdfPqRead.cc ZdfPqWrite.cc
  HEADERS ZdfPqLib.hh ZdfPq.hh
  PRIVATE_HEADERS ZdfPqWire.hh
  PC_REQUIRES_PRIVATE libzstd snappy)
target_link_libraries(ZdfPq PRIVATE PkgConfig::ZZstd PkgConfig::ZSnappy)
