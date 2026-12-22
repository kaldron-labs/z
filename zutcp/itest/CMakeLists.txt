include(../fixtures.cmake)

function(z_add_utcp_integration_test target)
  z_add_tap_test("${target}" ${ARGN})
  z_configure_utcp_fixture("${target}")
endfunction()

if(TARGET Zpkt_xdp)
  add_executable(zutcppacketio EXCLUDE_FROM_ALL zutcppacketio.cc)
  z_target_build_options(zutcppacketio)
  foreach(test IN ITEMS zutcppooltest zutcpstacktest zutcpiptest zutcpmxtest)
    z_add_utcp_integration_test("${test}")
  endforeach()
  z_stage_utcp_fixture(zutcpmxtest zutcp/itest zutcp/util/zutcpfixture.sh
    zutcp/itest/zutcpmxfixture.sh zutcp/itest/zutcpmxlossfixture.sh zutcp/itest/zutcptap.sh
    zutcp/itest/test-wire zutcp/itest/test-live zutcp/itest/test-mapped zutcp/itest/test-recovery zutcp/itest/packet-io zutcp/interop/pcap-tcp
    zi/itest/line-process)
  z_stage_utcp_program(zutcpmxtest zutcpmxtest zutcp/itest/zutcpmxtest)
  z_stage_utcp_program(zutcpmxtest zutcppacketio zutcp/itest/zutcppacketio)

  z_add_test_executable(zutcpudptest zutcpudptest.cc)
  z_configure_utcp_fixture(zutcpudptest)
  if(TARGET Zpkt_afp)
    target_compile_definitions(zutcpudptest PRIVATE Zutcp_AFP_MODULE="$<TARGET_FILE:Zpkt_afp>")
    add_dependencies(zutcpudptest Zpkt_afp)
  endif()
  set_target_properties(zutcpudptest PROPERTIES Z_TAP_RUNNER "${CMAKE_CURRENT_SOURCE_DIR}/zutcpudpdriver.sh")
  z_register_tap_test(zutcpudptest)
  if(TARGET Zpkt_afp)
    z_append_tap_property(zutcpudptest ENVIRONMENT "ZUTCP_TEST_RAW_AFP=1")
  endif()
  z_stage_utcp_fixture(zutcpudptest zutcp/itest zutcp/itest/zutcpudpfixture.sh
    zutcp/itest/zutcp-udp-peers zi/itest/line-process)
  z_stage_utcp_program(zutcpudptest zutcpudptest zutcp/itest/zutcpudptest)

  if(TARGET Ztcp)
    z_require_utcp_examples()
    z_require_utcp_pair_test()
    z_register_tap_test(zutcppairtest)
    z_stage_utcp_fixture(zutcppairtest zutcp/itest
      zutcp/itest/zutcppairfixture.sh
      zutcp/itest/test-options zutcp/itest/capture-evidence
      zutcp/itest/zutcptfo zutcp/itest/test-wire zutcp/itest/test-live zutcp/itest/test-mapped zutcp/itest/test-recovery zutcp/itest/packet-io
      zutcp/interop/pcap-tcp zi/itest/line-process)
    z_stage_utcp_program(zutcppairtest zutcppairtest zutcp/itest/zutcppairtest)
    z_stage_utcp_program(zutcppairtest zutcppacketio zutcp/itest/zutcppacketio)
    z_stage_utcp_program(zutcppairtest zutcp zutcp/example/zutcp)
    z_stage_utcp_program(zutcppairtest zutcpd zutcp/example/zutcpd)

    z_add_utcp_integration_test(zutcpapptest)
    target_link_libraries(zutcpapptest PRIVATE Ztcp)
    z_stage_utcp_fixture(zutcpapptest zutcp/itest zutcp/itest/zutcpappfixture.sh zutcp/itest/zutcptap.sh)
    z_stage_utcp_program(zutcpapptest zutcpapptest zutcp/itest/zutcpapptest)
  endif()
  if(TARGET Ztls)
    z_add_test_executable(zutcptlsapptest zutcpapptest.cc)
    z_configure_utcp_fixture(zutcptlsapptest)
    z_register_tap_test(zutcptlsapptest)
    target_compile_definitions(zutcptlsapptest PRIVATE Zutcp_APP_TLS)
    target_link_libraries(zutcptlsapptest PRIVATE Ztls)
    z_stage_utcp_fixture(zutcptlsapptest zutcp/itest zutcp/itest/zutcpappfixture.sh zutcp/itest/zutcptap.sh)
    z_stage_utcp_program(zutcptlsapptest zutcptlsapptest zutcp/itest/zutcptlsapptest)
  endif()
endif()

if(TARGET Zpkt_afp AND TARGET Ztcp)
  z_add_utcp_integration_test(zutcpafptest)
  target_link_libraries(zutcpafptest PRIVATE Ztcp)
  target_compile_definitions(zutcpafptest PRIVATE
    Zutcp_AFP_MODULE="$<TARGET_FILE:Zpkt_afp>"
    Zutcp_AFP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/zutcpafpfixture.sh"
    Zutcp_AFP_PROGRAM="$<TARGET_FILE:zutcpafptest>")
  add_dependencies(zutcpafptest Zpkt_afp)
endif()

if(TARGET Zpkt_dpdk AND TARGET Ztcp)
  z_require_pkt_dpdk_fixture()
  z_add_utcp_integration_test(zutcpdpdktest zutcpdpdkfixture.cc)
  target_link_libraries(zutcpdpdktest PRIVATE Ztcp ZpktDpdkFixture
    "-Wl,--no-as-needed" Zpkt_dpdk "-Wl,--as-needed")
endif()

foreach(backend IN ITEMS sf mlx)
  if(TARGET "Zpkt_${backend}")
    set(test "zutcp${backend}test")
    string(TOUPPER "${backend}" module)
    z_add_utcp_integration_test("${test}")
    target_compile_definitions("${test}" PRIVATE "Zutcp_${module}_MODULE=\"$<TARGET_FILE:Zpkt_${backend}>\"")
    add_dependencies("${test}" "Zpkt_${backend}")
  endif()
endforeach()
