find_package(Intl REQUIRED)
z_add_library(ZGtk
  EXPORTS ZGTK_EXPORTS
  SOURCES ZGtkLib.cc ZGtkApp.cc
  HEADERS ZGtkLib.hh ZGtkApp.hh ZGtkCallback.hh ZGtkValue.hh ZGtkTreeModel.hh
  PC_REQUIRES "gtk+-3.0 >= 3.24.0")
target_link_libraries(ZGtk PUBLIC PkgConfig::ZGtk PRIVATE Intl::Intl)
