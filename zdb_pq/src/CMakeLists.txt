z_add_library(ZdbPQ
  EXPORTS ZdbPQ_EXPORTS
  SOURCES ZdbPQLib.cc ZdbPQ.cc
  HEADERS ZdbPQLib.hh ZdbPQ.hh
  PC_REQUIRES "libpq >= 16")
target_link_libraries(ZdbPQ PUBLIC PkgConfig::ZPostgres)
install(FILES ../sql/display-v1.sql
  DESTINATION "${CMAKE_INSTALL_DATADIR}/zof/zdb_pq" COMPONENT runtime-db_pq)
if(Z_PGXS_EXTENSIONS)
  add_subdirectory(../ext "${PROJECT_BINARY_DIR}/zdb_pq/ext")
endif()
