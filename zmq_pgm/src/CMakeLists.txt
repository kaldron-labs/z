add_library(ZmqPGM MODULE
  ZmqPGM.cc
  ZmqPGMCPU.cc
  ZmqPGMChecksum.cc
  ZmqPGMEngine.cc
  ZmqPGMError.cc
  ZmqPGMGSI.cc
  ZmqPGMGaloisTables.cc
  ZmqPGMGetIfAddrs.cc
  ZmqPGMGetNetByName.cc
  ZmqPGMGetNodeAddr.cc
  ZmqPGMHistogram.cc
  ZmqPGMIF.cc
  ZmqPGMIndexToAddr.cc
  ZmqPGMIndexToName.cc
  ZmqPGMInetLnaOf.cc
  ZmqPGMInetNetwork.cc
  ZmqPGMMD5.cc
  ZmqPGMMem.cc
  ZmqPGMMessages.cc
  ZmqPGMNameToIndex.cc
  ZmqPGMNet.cc
  ZmqPGMPacketBuf.cc
  ZmqPGMPacketParse.cc
  ZmqPGMPacketTest.cc
  ZmqPGMRateControl.cc
  ZmqPGMReceiver.cc
  ZmqPGMRecv.cc
  ZmqPGMReedSolomon.cc
  ZmqPGMRx.cc
  ZmqPGMRxWindow.cc
  ZmqPGMSockaddr.cc
  ZmqPGMSocket.cc
  ZmqPGMSource.cc
  ZmqPGMTSI.cc
  ZmqPGMTimer.cc
  ZmqPGMTx.cc
  ZmqPGMTxWindow.cc
  ZmqPGMVersion.cc
  ZmqPGMWsaError.cc)
z_target_build_options(ZmqPGM)
target_link_libraries(ZmqPGM PRIVATE Z::mq)

include(CheckIncludeFileCXX)
include(CheckCXXSymbolExists)
include(CheckCXXSourceCompiles)
check_include_file_cxx(alloca.h HAVE_ALLOCA_H)
check_cxx_symbol_exists(getifaddrs ifaddrs.h HAVE_GETIFADDRS)
check_cxx_symbol_exists(getnetent netdb.h HAVE_GETNETENT)
check_cxx_source_compiles("#include <string.h>
int main() { char buf[80]; char *msg = strerror_r(0, buf, sizeof(buf)); return !msg; }"
  STRERROR_R_CHAR_P)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|i.86)$")
  set(HAVE_RDTSC 1)
endif()
configure_file(ZmqPGMConfig.hh.in ZmqPGMConfig.hh)
target_include_directories(ZmqPGM PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(ZmqPGM PRIVATE ZmqPGM_HAVE_CONFIG
  USE_BIND_INADDR_ANY
  USE_GALOIS_MUL_LUT DISABLE_REUSEPORT)

set_target_properties(ZmqPGM PROPERTIES INSTALL_RPATH "$ORIGIN")
install(TARGETS ZmqPGM LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT mq_pgm)
install(FILES ../COPYING ../LICENSE ../README.md ../PROVENANCE.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/zmq_pgm" COMPONENT mq_pgm)
