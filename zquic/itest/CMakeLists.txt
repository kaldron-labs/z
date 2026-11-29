z_add_tap_test(zquictxqueuetest)
target_link_libraries(zquictxqueuetest PRIVATE Zquic)

if(TARGET Zutcp AND TARGET Zpkt_xdp)
  include("${PROJECT_SOURCE_DIR}/zutcp/fixtures.cmake")
  z_add_tap_test(zquicnativeudpqueuetest)
  target_link_libraries(zquicnativeudpqueuetest PRIVATE Zquic)
  z_configure_utcp_fixture(zquicnativeudpqueuetest)
endif()
