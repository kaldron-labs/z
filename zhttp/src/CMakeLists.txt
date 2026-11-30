z_add_library(Zhttp
  EXPORTS ZHTTP_EXPORTS
  SOURCES
    ZhttpLib.cc
    ZhttpCore.cc
    ZhttpURL.cc
    ZhttpAltSvc.cc
    ZhttpDiscovery.cc
    ZhttpTransport.cc
    ZhttpCompression.cc
    ZhttpFields.cc
    ZhttpH1.cc
    ZhttpH2.cc
    ZhttpH3.cc
    ZhttpHPack.cc
    ZhttpQPack.cc
    ZhttpClient.cc
    ZhttpServer.cc
    ZhttpTCP.cc
    ZhttpTLS.cc
    ZhttpQUIC.cc
    ZhttpSSE.cc
  HEADERS
    ZhttpLib.hh
    ZhttpCore.hh
    ZhttpURL.hh
    ZhttpFields.hh
    ZhttpTransport.hh
    ZhttpProfiles.hh
    ZhttpConfig.hh
    ZhttpDiscovery.hh
    Zhttp.hh
    ZhttpClient.hh
    ZhttpServer.hh
    ZhttpSSE.hh
  PRIVATE_HEADERS
    ZhttpCompression.hh
    ZhttpHPack.hh
    ZhttpQPack.hh
    ZhttpH1.hh
    ZhttpH2.hh
    ZhttpH2Hub.hh
    ZhttpH3.hh
    ZhttpNative.hh
    ZhttpWire.hh
    ZhttpFieldImpl.hh
    ZhttpStreamState.hh
    ZhttpClientImpl.hh
    ZhttpServerImpl.hh
    ZhttpTLSImpl.hh
)

if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  # GNU ld cannot relocate Clang's large HTTP template objects on MinGW.
  target_link_options(Zhttp PRIVATE -fuse-ld=lld)
endif()
