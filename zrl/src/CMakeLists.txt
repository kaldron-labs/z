if(NOT WIN32)
  set(z_rl_pc_requires ncurses)
endif()
z_add_library(Zrl
  EXPORTS ZRL_EXPORTS
  PC_REQUIRES ${z_rl_pc_requires}
  SOURCES ZrlLib.cc Zrl.cc ZrlCLI.cc ZrlLine.cc ZrlTerminal.cc ZrlEditor.cc ZrlHistory.cc ZrlGlobber.cc
  HEADERS ZrlLib.hh ZrlTypes.hh Zrl.hh ZrlCLI.hh ZrlLine.hh ZrlTerminal.hh ZrlApp.hh ZrlEditor.hh
    ZrlGlobber.hh ZrlHistory.hh ZrlConfig.hh ZrlTerminfo.hh)
if(NOT WIN32)
  target_link_libraries(Zrl PUBLIC PkgConfig::ZCurses)
endif()
install(FILES ZrlEmacs.map ZrlVi.map DESTINATION "${CMAKE_INSTALL_DATADIR}/zlib"
  COMPONENT runtime-rl)
