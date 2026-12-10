if(Z_COMPONENT STREQUAL "um_cli")
  add_executable(zum zum.cc)
  z_target_build_options(zum)
  target_link_libraries(zum PRIVATE Zum Zrest Zv)
  z_install_programs(zum)
elseif(Z_COMPONENT STREQUAL "um_daemon")
  include(daemon-targets.cmake)
  add_executable(zumd zumd.cc)
  z_target_build_options(zumd)
  target_link_libraries(zumd PRIVATE ZumDaemonSupport ZtcApp)
  z_install_programs(zumd)
else()
  z_add_library(Zum
    EXPORTS Zum_EXPORTS
    SOURCES ZumLib.cc ZumJWTVerify.cc ZumService.cc ZumMgmt.cc
    HEADERS ZumLib.hh ZumTypes.hh ZumURI.hh ZumJWTVerify.hh ZumService.hh ZumMgmt.hh
    PRIVATE_HEADERS zum_cli.hh ZumVaultClient.hh ZumVaultService.hh ZumVaultUtil.hh)
endif()
