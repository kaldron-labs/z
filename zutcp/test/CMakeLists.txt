include(../fixtures.cmake)

function(z_add_utcp_tests)
  foreach(test IN LISTS ARGN)
    z_add_tap_test("${test}")
    z_configure_utcp_fixture("${test}")
  endforeach()
endfunction()

z_add_utcp_tests(ZutcpChecksumTest ZutcpTFOTest ZutcpISNTest ZutcpOptionsTest ZutcpConnectionTest
  ZutcpIPTest ZutcpAPITest ZutcpSockTest ZutcpRecoveryTest ZutcpRttLossTest ZutcpConnectionStateTest
  ZutcpPMTUDTest ZutcpFlowTest ZutcpBufferTest ZutcpCongestionTest ZutcpPQueueTest ZutcpLoopTest
  ZutcpRuntimeTest ZutcpTimerTest ZutcpRxAccountingTest ZutcpRxAdmissionTest)
if(TARGET Zpkt_xdp)
  z_add_utcp_tests(ZutcpDataTest ZutcpHandshakeTest)
  target_link_libraries(ZutcpDataTest PRIVATE Zpkt_xdp)
  target_link_libraries(ZutcpHandshakeTest PRIVATE Zpkt_xdp)
endif()
