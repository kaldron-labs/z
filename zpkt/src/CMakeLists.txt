check_cxx_source_compiles([=[
  #include <linux/netfilter/nf_tables.h>
  int main() { return NFT_TABLE_F_OWNER == 0; }
]=] Z_HAVE_NFT_TABLE_F_OWNER)
if(NOT Z_HAVE_NFT_TABLE_F_OWNER)
  message(FATAL_ERROR "Zpkt requires Linux nftables headers with NFT_TABLE_F_OWNER")
endif()

z_add_library(Zpkt
  EXPORTS ZPKT_EXPORTS
  SOURCES ZpktLib.cc Zpkt.cc ZpktNif.cc ZpktIngress.cc ZpktEnv.cc
  HEADERS ZpktLib.hh Zpkt.hh ZpktPlugin.hh ZpktEnv.hh
  PRIVATE_HEADERS ZpktNif.hh)

function(z_add_packet_backend target)
  cmake_parse_arguments(PARSE_ARGV 1 backend "" "" "SOURCES;HEADERS")
  # Tests can link a specific backend. The installed interface is the plugin entry point.
  add_library("${target}" SHARED ${backend_SOURCES})
  set_target_properties("${target}" PROPERTIES INSTALL_RPATH "$ORIGIN")
  z_target_build_options("${target}")
  target_link_libraries("${target}" PRIVATE Zpkt)
  foreach(header IN LISTS backend_HEADERS)
    configure_file("${header}" "${Z_BUILD_INCLUDE}/zlib/${header}" COPYONLY)
  endforeach()
  install(TARGETS "${target}" LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    COMPONENT "${Z_COMPONENT}")
endfunction()

function(z_require_pkt_test_plugin)
  if(NOT TARGET ZpktTestPlugin)
    add_library(ZpktTestPlugin MODULE EXCLUDE_FROM_ALL "${PROJECT_SOURCE_DIR}/zpkt/test/ZpktTestPlugin.cc")
    z_target_build_options(ZpktTestPlugin)
    target_link_libraries(ZpktTestPlugin PRIVATE Zpkt)
    set_target_properties(ZpktTestPlugin PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/zpkt/test/plugins")
  endif()
endfunction()
