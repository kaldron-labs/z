z_add_library(Zdf
  EXPORTS Zdf_EXPORTS
  SOURCES Zdf.cc ZdfLib.cc ZdfRead.cc ZdfSeries.cc ZdfStore.cc ZdfString.cc
  HEADERS ZdfLib.hh ZdfTypes.hh ZdfCompress.hh ZdfScale.hh ZdfSchema.hh ZdfBlk.hh ZdfStore.hh
    Zdf.hh ZdfRead.hh ZdfSeries.hh ZdfString.hh ZdfStats.hh ZdfStatsTree.hh)
target_compile_options(Zdf PUBLIC -fwrapv)
install(FILES LICENSE.GPL-3.0 LICENSE.GCC-exception-3.1 NOTICE.txt
  DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/libzof-df"
  COMPONENT runtime-df)
