# The production port is private to the module. See README.md for provenance.
set(sources
  ZmqPGMCPU.cc
  ZmqPGMMem.cc
  ZmqPGMMessages.cc
  ZmqPGMError.cc
  ZmqPGMPacketParse.cc
  ZmqPGMPacketTest.cc
  ZmqPGMSockaddr.cc
  ZmqPGMIF.cc
  ZmqPGMInetLnaOf.cc
  ZmqPGMGetIfAddrs.cc
  ZmqPGMGetNetByName.cc
  ZmqPGMGetNodeAddr.cc
  ZmqPGMIndexToAddr.cc
  ZmqPGMIndexToName.cc
  ZmqPGMNameToIndex.cc
  ZmqPGMInetNetwork.cc
  ZmqPGMMD5.cc
  ZmqPGMGSI.cc
  ZmqPGMTSI.cc
  ZmqPGMTxWindow.cc
  ZmqPGMRxWindow.cc
  ZmqPGMPacketBuf.cc
  ZmqPGMSocket.cc
  ZmqPGMSource.cc
  ZmqPGMReceiver.cc
  ZmqPGMRecv.cc
  ZmqPGMEngine.cc
  ZmqPGMTimer.cc
  ZmqPGMNet.cc
  ZmqPGMRateControl.cc
  ZmqPGMChecksum.cc
  ZmqPGMReedSolomon.cc
  ZmqPGMGaloisTables.cc
  ZmqPGMWsaError.cc
  ZmqPGMHistogram.cc
  ZmqPGMVersion.cc)
list(TRANSFORM sources PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
target_sources(ZmqPGM PRIVATE ${sources})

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
target_include_directories(ZmqPGM PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(ZmqPGM PRIVATE ZmqPGM_HAVE_CONFIG
  USE_BIND_INADDR_ANY
  USE_GALOIS_MUL_LUT DISABLE_REUSEPORT)
install(FILES COPYING LICENSE README.md DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/zmq_pgm"
  COMPONENT mq_pgm)
