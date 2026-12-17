z_add_library(Zdf
  EXPORTS Zdf_EXPORTS
  SOURCES Zdf.cc ZdfLib.cc ZdfRead.cc ZdfSeries.cc ZdfStore.cc ZdfString.cc
  HEADERS ZdfLib.hh ZdfTypes.hh ZdfCompress.hh ZdfScale.hh ZdfSchema.hh ZdfBlk.hh ZdfStore.hh
    Zdf.hh ZdfRead.hh ZdfSeries.hh ZdfString.hh ZdfBytes.hh ZdfStats.hh ZdfStatsTree.hh
  PRIVATE_HEADERS ZdfTest.hh)
target_compile_options(Zdf PUBLIC -fwrapv)
option(Z_DF_TEST "Enable Zdf save mocks and workload counters" OFF)
if(Z_DF_TEST)
  target_compile_definitions(Zdf PUBLIC "$<BUILD_INTERFACE:Zdf_TEST>")
endif()
install(FILES LICENSE.GPL-3.0 LICENSE.GCC-exception-3.1 NOTICE.txt
  DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/libzof-df"
  COMPONENT runtime-df)
