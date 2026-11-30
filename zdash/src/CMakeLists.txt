find_package(Intl REQUIRED)

add_executable(zdash zdash.cc)
z_target_build_options(zdash)
target_compile_definitions(zdash PRIVATE "ZDASH_DATADIR=\"${CMAKE_INSTALL_FULL_DATADIR}\"")
target_link_libraries(zdash PRIVATE ZGtk Ztc Zum Zrest Zws Intl::Intl)
if(WIN32)
  get_target_property(zu_binary_dir Zu BINARY_DIR)
  add_dependencies(zdash zu-utf8-manifest)
  target_link_options(zdash PRIVATE -mwindows)
  target_link_libraries(zdash PRIVATE "${zu_binary_dir}/ZuUTF8.o")
endif()
z_install_programs(zdash)

install(FILES zdash.glade DESTINATION "${CMAKE_INSTALL_DATADIR}/zof"
  COMPONENT tools-dash)
