z_add_library(Zdf
  EXPORTS ZDF_EXPORTS
  SOURCES ZdfLib.cc ZdfSeries.cc ZdfStore.cc
  HEADERS ZdfLib.hh ZdfTypes.hh ZdfCompress.hh ZdfSchema.hh ZdfBlk.hh ZdfStore.hh
    Zdf.hh ZdfSeries.hh ZdfStats.hh ZdfStatsTree.hh)
install(FILES LICENSE.GPL-3.0 LICENSE.GCC-exception-3.1 NOTICE.txt
  DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/libzframework-df"
  COMPONENT runtime-df)
