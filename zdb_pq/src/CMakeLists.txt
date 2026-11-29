z_add_library(ZdbPQ
  EXPORTS ZDB_PQ_EXPORTS
  SOURCES ZdbPQLib.cc ZdbPQ.cc
  HEADERS ZdbPQLib.hh ZdbPQ.hh
  PC_REQUIRES "libpq >= 16")
target_link_libraries(ZdbPQ PUBLIC PkgConfig::ZPostgres)
if(Z_PGXS_EXTENSIONS)
  add_subdirectory(../ext "${PROJECT_BINARY_DIR}/zdb_pq/ext")
endif()
