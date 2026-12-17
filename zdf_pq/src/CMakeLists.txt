z_add_library(ZdfPq
  EXPORTS ZdfPq_EXPORTS
  SOURCES ZdfPq.cc ZdfPqRead.cc ZdfPqWrite.cc
  HEADERS ZdfPqLib.hh ZdfPq.hh
  PRIVATE_HEADERS ZdfPqWire.hh)
add_dependencies(ZdfPq Zcomp_snappy Zcomp_lz4 Zcomp_zstd)
