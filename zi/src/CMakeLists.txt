if(WIN32)
  set(z_io_libs ws2_32 wsock32 iphlpapi dnsapi advapi32)
else()
  set(z_io_libs ${CMAKE_DL_LIBS})
endif()
set(z_io_pc_libs ${z_io_libs})
list(TRANSFORM z_io_pc_libs PREPEND -l)
z_add_library(Zi
  EXPORTS Zi_EXPORTS
  PC_REQUIRES libcares
  PC_LIBS ${z_io_pc_libs}
  SOURCES
    ZiLib.cc
    ZiPlatform.cc
    ZiDir.cc
    ZiFile.cc
    ZiGlob.cc
    ZiIOContext.hh
    ZiIf.cc
    ZiIP.cc
    ZiMxParams.cc
    ZiThreadParams.cc
    ZiRingParams.cc
    ZiStackParams.cc
    ZiModule.cc
    ZiMultiplex.cc
    ZiProgram.cc
    ZiRing.cc
    ZiLog.cc
    ZiEventLoop.cc
    ZiDaemon.cc
    ZiPIDFile.cc
    ZiResolver.cc
    ZtcHub.cc
    ZtcLink.cc
    ZtcPool.cc
  HEADERS
    ZiLib.hh
    ZiPlatform.hh
    ZiDir.hh
    ZiFile.hh
    ZiGlob.hh
    ZiIf.hh
    ZiIP.hh
    ZiModule.hh
    ZiMultiplex.hh
    ZiMxParams.hh
    ZiMxConfig.hh
    ZiProgram.hh
    ZiRing.hh
    ZiRingParams.hh
    ZiStackParams.hh
    ZiThreadParams.hh
    ZiDaemon.hh
    ZiPIDFile.hh
    ZiIOBuf.hh
    ZiIOContext.hh
    ZiRx.hh
    ZiTx.hh
    ZiLog.hh
    ZiAssert.hh
    ZiCSV.hh
    ZiTxStream.hh
    ZiFileTxStream.hh
    ZiRxStream.hh
    ZiEventLoop.hh
    ZiResolver.hh
    ZiHeapTune.hh
    ZiHashTune.hh
    ZtcHub.hh
    ZtcLink.hh
    ZtcMx.hh
    ZtcPool.hh
  PRIVATE_HEADERS
    ZiMxEpoll.hh
    ZiMxIOCP.hh
)
if(WIN32)
  target_sources(Zi PRIVATE ZiMxIOCP.cc)
else()
  target_sources(Zi PRIVATE ZiMxEpoll.cc)
endif()
target_link_libraries(Zi PUBLIC PkgConfig::ZCAres ${z_io_libs})
