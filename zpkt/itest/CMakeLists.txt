function(z_add_pkt_integration_test test)
  z_add_tap_test("${test}")
  target_include_directories("${test}" PRIVATE ../test)
  target_link_libraries("${test}" PRIVATE Zpkt)
endfunction()

if(TARGET Zpkt_afp)
  z_add_pkt_integration_test(zpktafp_test)
  target_compile_definitions(zpktafp_test PRIVATE
    ZPKT_AFP_MODULE="$<TARGET_FILE:Zpkt_afp>"
    ZPKT_AFP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/zpktafp_fixture.sh")
  add_dependencies(zpktafp_test Zpkt_afp)
  if(TARGET Zpkt_dpdk)
    target_compile_definitions(zpktafp_test PRIVATE HAVE_DPDK
      ZPKT_DPDK_MODULE="$<TARGET_FILE:Zpkt_dpdk>")
    add_dependencies(zpktafp_test Zpkt_dpdk)
  endif()
endif()

if(TARGET Zpkt_xdp)
  add_executable(zpktpacket EXCLUDE_FROM_ALL ../util/zpktpacket.cc)
  z_target_build_options(zpktpacket)
  target_link_libraries(zpktpacket PRIVATE Zpkt)
  target_compile_definitions(zpktpacket PRIVATE ZPKT_MODULE="$<TARGET_FILE:Zpkt_xdp>")
  add_dependencies(zpktpacket Zpkt_xdp)

  add_library(ZpktTestXdp MODULE EXCLUDE_FROM_ALL ../xdp/ZpktXdp.cc)
  z_target_build_options(ZpktTestXdp)
  target_compile_definitions(ZpktTestXdp PRIVATE ZPKT_XDP_TEST ZPKT_XDP_EXPORTS)
  target_link_options(ZpktTestXdp PRIVATE LINKER:-Bsymbolic-functions)
  target_link_libraries(ZpktTestXdp PRIVATE Zpkt "-Wl,--no-as-needed" Zpkt_xdp "-Wl,--as-needed")

  foreach(test IN ITEMS zpktpackettest zpktfiltertest zpktwaketest zpktlooptest zpktniftest)
    z_add_pkt_integration_test("${test}")
    target_compile_definitions("${test}" PRIVATE ZPKT_XDP_MODULE="$<TARGET_FILE:Zpkt_xdp>")
    add_dependencies("${test}" Zpkt_xdp)
  endforeach()
  foreach(test IN ITEMS zpktpackettest zpktfiltertest zpktwaketest)
    target_link_libraries("${test}" PRIVATE Zpkt_xdp)
  endforeach()
  target_compile_definitions(zpktpackettest PRIVATE ZPKT_XDP_TEST_MODULE="$<TARGET_FILE:ZpktTestXdp>")
  foreach(symbol IN ITEMS ZpktTestXdpDesc ZpktTestXdpPublish ZpktTestXdpCQ)
    target_link_options(zpktpackettest PRIVATE "LINKER:--export-dynamic-symbol=${symbol}")
  endforeach()
  add_dependencies(zpktpackettest ZpktTestXdp)
  target_compile_definitions(zpktlooptest PRIVATE
    ZPKT_PACKET="$<TARGET_FILE:zpktpacket>"
    ZPKT_FIXTURE="${PROJECT_SOURCE_DIR}/zpkt/util/zpktfixture.sh")
  add_dependencies(zpktlooptest zpktpacket)
endif()

if(TARGET Zpkt_dpdk)
  z_require_pkt_dpdk_fixture()

  add_library(ZpktTestDpdk MODULE EXCLUDE_FROM_ALL
    ../dpdk/ZpktDpdkPlugin.cc ../dpdk/ZpktDpdk.cc ../dpdk/ZpktDpdkNif.cc ../dpdk/ZpktDpdkPool.cc)
  z_target_build_options(ZpktTestDpdk)
  target_compile_definitions(ZpktTestDpdk PRIVATE ZPKT_DPDK_TEST ZPKT_DPDK_EXPORTS)
  target_link_libraries(ZpktTestDpdk PRIVATE Zpkt PkgConfig::ZDPDK)

  foreach(test IN ITEMS zpktdkpackettest zpktdkwaketest zpktdklooptest)
    z_add_pkt_integration_test("${test}")
    target_link_libraries("${test}" PRIVATE ZpktDpdkFixture)
  endforeach()
  foreach(test IN ITEMS zpktdkwaketest zpktdklooptest)
    target_link_libraries("${test}" PRIVATE "-Wl,--no-as-needed" Zpkt_dpdk "-Wl,--as-needed")
  endforeach()
  target_compile_definitions(zpktdkpackettest PRIVATE ZPKT_DPDK_TEST
    ZPKT_DPDK_TEST_MODULE="$<TARGET_FILE:ZpktTestDpdk>")
  target_link_options(zpktdkpackettest PRIVATE LINKER:--export-dynamic-symbol=ZpktTestDpdkReturns)
  add_dependencies(zpktdkpackettest ZpktTestDpdk)
  if(TARGET zpktniftest)
    target_compile_definitions(zpktniftest PRIVATE HAVE_DPDK)
    target_link_libraries(zpktniftest PRIVATE ZpktDpdkFixture
      "-Wl,--no-as-needed" Zpkt_dpdk "-Wl,--as-needed")
  endif()
endif()

if(TARGET Zpkt_sf)
  z_add_pkt_integration_test(zpktsf_test)
  target_compile_definitions(zpktsf_test PRIVATE ZPKT_SF_MODULE="$<TARGET_FILE:Zpkt_sf>")
  add_dependencies(zpktsf_test Zpkt_sf)
endif()

if(TARGET Zpkt_mlx)
  z_add_pkt_integration_test(zpktmlx_test)
  target_compile_definitions(zpktmlx_test PRIVATE ZPKT_MLX_MODULE="$<TARGET_FILE:Zpkt_mlx>")
  add_dependencies(zpktmlx_test Zpkt_mlx)
endif()
