z_add_library(ZdfDB
  EXPORTS ZdfDB_EXPORTS
  SOURCES ZdfDBTable.cc ZdfDBLib.cc ZdfDBRead.cc ZdfDBColumn.cc ZdfDBStore.cc ZdfDBString.cc
  HEADERS ZdfDBLib.hh ZdfDBTypes.hh ZdfDBCompress.hh ZdfDBScale.hh ZdfDBSchema.hh ZdfDBBlk.hh ZdfDBStore.hh
    ZdfDBTable.hh ZdfDBRead.hh ZdfDBColumn.hh ZdfDBString.hh ZdfDBBytes.hh ZdfDBStats.hh ZdfDBStatsTree.hh
  PRIVATE_HEADERS ZdfDBTest.hh)
install(FILES LICENSE.GPL-3.0 LICENSE.GCC-exception-3.1 NOTICE.txt
  DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/libzof-df-db"
  COMPONENT runtime-df_db)
