z_add_library(Zutcp
  EXPORTS ZUTCP_EXPORTS
  PC_REQUIRES_PRIVATE "libcrypto >= 3.5"
  SOURCES ZutcpISN.cc ZutcpOptions.cc ZutcpTFO.cc ZutcpLib.cc ZutcpTypes.cc ZutcpCxn.cc
    ZutcpAlloc.cc ZutcpChecksum.cc Zutcp.cc ZutcpIP.cc ZutcpUDP.cc ZutcpDiag.cc
  HEADERS ZutcpLib.hh Zutcp.hh ZutcpAlloc.hh ZutcpChecksum.hh ZutcpIP.hh
    ZutcpISN.hh ZutcpOptions.hh ZutcpTFO.hh
  PRIVATE_HEADERS ZutcpTypes.hh ZutcpBuf.hh ZutcpPQueue.hh Zutcp_.hh ZutcpCxn.hh
    ZutcpCliCxn.hh ZutcpSrvCxn.hh ZutcpPath.hh ZutcpSock.hh ZutcpConnectionUtil.hh
    ZutcpSched.hh ZutcpRecovery.hh ZutcpDiag.hh ZutcpUDP.hh)
target_link_libraries(Zutcp PRIVATE OpenSSL::Crypto)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(zutcprecoveryio EXCLUDE_FROM_ALL ../bench/zutcprecoveryio.cc)
  z_target_build_options(zutcprecoveryio)
endif()
