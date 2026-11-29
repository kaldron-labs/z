if(Z_COMPONENT STREQUAL "tc_app")
  z_add_library(ZtcApp EXPORTS ZTC_EXPORTS SOURCES ZtcApp.cc HEADERS ZtcApp.hh)
elseif(Z_COMPONENT STREQUAL "tc_tools")
  include(daemon-targets.cmake)
  foreach(program IN ITEMS ztcagent ztchub)
    add_executable("${program}" "${program}.cc")
    z_target_build_options("${program}")
    target_link_libraries("${program}" PRIVATE ZtcDaemonSupport)
  endforeach()
  z_install_programs(ztcagent ztchub)
else()
  z_add_library(Ztc
    EXPORTS ZTC_EXPORTS SOURCES ZtcLib.cc ZtcFB.cc
    HEADERS ZtcLib.hh ZtcRing.hh ZtcAppTypes.hh ZtcFB.hh ZtcMsg.hh
    PRIVATE_HEADERS ZtcAlert.hh ZtcFilter.hh ztcagent_config.hh
      ztcagent_daemon.hh ztchub_daemon.hh)
endif()
