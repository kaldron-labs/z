if(Z_COMPONENT STREQUAL "db_mem")
  z_add_library(ZdbMem
    EXPORTS ZDB_EXPORTS
    SOURCES ZdbMemStore.cc
    HEADERS ZdbMemStore.hh)
else()
  z_add_library(Zdb
    EXPORTS ZDB_EXPORTS
    SOURCES ZdbLib.cc ZdbTypes.cc ZdbSaga.cc Zdb.cc ZtcDB.cc ZtcDBHost.cc ZtcDBTable.cc
    HEADERS ZdbLib.hh ZdbTypes.hh ZdbBuf.hh ZdbMsg.hh ZdbStore.hh ZdbSaga.hh Zdb.hh
      ZtcDBTable.hh ZtcDBHost.hh ZtcDB.hh)
endif()
