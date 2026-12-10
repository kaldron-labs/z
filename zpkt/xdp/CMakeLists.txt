check_cxx_source_compiles([=[
  #include <linux/bpf.h>
  #include <linux/if_xdp.h>
  #include <linux/netdev.h>
  #include <sys/socket.h>
  int main() {
    xdp_umem_reg reg{};
    reg.tx_metadata_len = XDP_PACKET_HEADROOM;
    return reg.tx_metadata_len + NETDEV_XSK_FLAGS_TX_CHECKSUM + SO_NETNS_COOKIE;
  }
]=] Z_HAVE_XDP_UAPI)
if(NOT Z_HAVE_XDP_UAPI)
  message(FATAL_ERROR "Zpkt AF_XDP requires Linux XDP Tx metadata and netdev XSK capability headers")
endif()

z_add_packet_backend(Zpkt_xdp SOURCES ZpktXdp.cc ZpktPool.cc ZpktUMem.cc ZpktBPF.cc ZpktTx.cc
  HEADERS ZpktXdpLib.hh ZpktXdpCf.hh ZpktPool.hh ZpktRing.hh ZpktUMem.hh ZpktBPF.hh ZpktTx.hh)
target_compile_definitions(Zpkt_xdp PRIVATE Zpkt_XDP_EXPORTS)
