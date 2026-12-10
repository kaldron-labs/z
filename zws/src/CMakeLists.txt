z_add_library(Zws
  EXPORTS Zws_EXPORTS
  SOURCES ZwsLib.cc ZwsProtocol.cc ZwsURI.cc ZwsHandshake.cc
  HEADERS ZwsLib.hh Zws.hh ZwsProtocol.hh ZwsURI.hh ZwsHandshake.hh ZwsTx.hh ZwsCodec.hh
    ZwsH1.hh ZwsExtended.hh ZwsHub.hh)

foreach(program IN ITEMS zws zwsd)
  add_executable("${program}" "${program}.cc")
  z_target_build_options("${program}")
  target_link_libraries("${program}" PRIVATE Zws)
endforeach()
z_install_programs(zws zwsd)
