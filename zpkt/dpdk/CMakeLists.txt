find_package(PkgConfig REQUIRED)
pkg_check_modules(ZDPDK REQUIRED IMPORTED_TARGET GLOBAL libdpdk>=25.11)

z_add_packet_backend(Zpkt_dpdk SOURCES ZpktDpdkPlugin.cc ZpktDpdk.cc ZpktDpdkNif.cc ZpktDpdkPool.cc
  HEADERS ZpktDpdkLib.hh ZpktDpdkCf.hh ZpktDpdk.hh ZpktDpdkNif.hh ZpktDpdkPool.hh)
target_compile_definitions(Zpkt_dpdk PRIVATE Zpkt_DPDK_EXPORTS)
target_link_libraries(Zpkt_dpdk PRIVATE PkgConfig::ZDPDK)

function(z_require_pkt_dpdk_fixture)
  if(NOT TARGET ZpktDpdkFixture)
    find_library(Z_DPDK_RING_LIBRARY NAMES rte_net_ring HINTS ${ZDPDK_LIBRARY_DIRS} REQUIRED)
    add_library(ZpktDpdkFixture STATIC EXCLUDE_FROM_ALL "${PROJECT_SOURCE_DIR}/zpkt/itest/zpktdkfixture.cc")
    z_target_build_options(ZpktDpdkFixture)
    target_include_directories(ZpktDpdkFixture PUBLIC "${PROJECT_SOURCE_DIR}/zpkt/itest"
      "${PROJECT_SOURCE_DIR}/zpkt/dpdk" PRIVATE "${PROJECT_SOURCE_DIR}/zpkt/test")
    target_link_libraries(ZpktDpdkFixture PUBLIC
      Zpkt PkgConfig::ZDPDK "${Z_DPDK_RING_LIBRARY}")
    target_compile_definitions(ZpktDpdkFixture PUBLIC Zpkt_DPDK_MODULE="$<TARGET_FILE:Zpkt_dpdk>")
    add_dependencies(ZpktDpdkFixture Zpkt_dpdk)
  endif()
endfunction()
