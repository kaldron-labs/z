z_add_library(Zdf
  EXPORTS Zdf_EXPORTS
  SOURCES ZdfLib.cc
  HEADERS ZdfLib.hh ZdfTypes.hh ZdfTable.hh)
target_compile_options(Zdf PUBLIC -fwrapv)
option(Z_DF_TEST "Enable Zdf save mocks and workload counters" OFF)
if(Z_DF_TEST)
  target_compile_definitions(Zdf PUBLIC "$<BUILD_INTERFACE:Zdf_TEST>")
endif()
