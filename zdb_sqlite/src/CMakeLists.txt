if(Z_COMPONENT STREQUAL "db_sqlite_inspect")
  z_add_library(ZdbSLInspect EXPORTS ZDB_SL_EXPORTS
    SOURCES ZdbSLCodec.cc ZdbSLInspect.cc PRIVATE_HEADERS ZdbSLCodec.hh)
  target_link_libraries(ZdbSLInspect PRIVATE PkgConfig::ZSQLite)
else()
  z_add_library(ZdbSL EXPORTS ZDB_SL_EXPORTS
    SOURCES ZdbSLLib.cc ZdbSLCodec.cc ZdbSL.cc
    HEADERS ZdbSLLib.hh ZdbSL.hh PRIVATE_HEADERS ZdbSLCodec.hh PC_REQUIRES sqlite3)
  target_link_libraries(ZdbSL PUBLIC PkgConfig::ZSQLite)
endif()
