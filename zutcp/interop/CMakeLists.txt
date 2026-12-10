include(../fixtures.cmake)
z_require_utcp_pair_test()
z_require_zi_test_support()

add_executable(zutcppair EXCLUDE_FROM_ALL ../util/zutcppair.cc)
z_target_build_options(zutcppair)
target_link_libraries(zutcppair PRIVATE Zutcp Ztcp)
target_compile_definitions(zutcppair PRIVATE Zutcp_XDP_MODULE="$<TARGET_FILE:Zpkt_xdp>")
add_dependencies(zutcppair Zpkt_xdp)

add_executable(zutcpkernelpeer EXCLUDE_FROM_ALL ../util/zutcpkernelpeer.cc)
z_target_build_options(zutcpkernelpeer)
target_link_libraries(zutcpkernelpeer PRIVATE Zi)

add_executable(zutcpkernelio EXCLUDE_FROM_ALL zutcpkernelio.cc)
z_target_build_options(zutcpkernelio)

z_add_tap_test(zutcpkerneltest)
target_link_libraries(zutcpkerneltest PRIVATE ZiTest)
z_set_tap_properties(zutcpkerneltest PROPERTIES ENVIRONMENT "ZUTCP_KERNEL_NODE=${Z_NODE_EXECUTABLE}")
z_stage_utcp_fixture(zutcpkerneltest zutcp/interop zutcp/interop/zutcpkernelfixture.sh
  zutcp/interop/zutcptcp zutcp/interop/kernel-evidence zutcp/interop/kernel-monitor
  zutcp/interop/pcap-tcp)
z_stage_utcp_program(zutcpkerneltest zutcpkernelio zutcp/interop/zutcpkernelio)
z_stage_utcp_program(zutcpkerneltest zutcppairtest zutcp/itest/zutcppairtest)
z_stage_utcp_program(zutcpkerneltest zutcppair zutcp/util/zutcppair)
z_stage_utcp_program(zutcpkerneltest zutcpkernelpeer zutcp/util/zutcpkernelpeer)
