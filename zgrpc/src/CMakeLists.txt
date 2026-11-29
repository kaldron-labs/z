z_add_library(Zgrpc
  EXPORTS ZGRPC_EXPORTS
  SOURCES ZgrpcLib.cc Zgrpc.cc ZgrpcFrame.cc ZgrpcMeta.cc ZgrpcCall.cc ZgrpcIO.cc ZgrpcEndpoint.cc
  HEADERS ZgrpcLib.hh Zgrpc.hh ZgrpcFrame.hh ZgrpcMeta.hh ZgrpcCall.hh ZgrpcIO.hh ZgrpcHTTP.hh
    ZgrpcMulti.hh ZgrpcEndpoint.hh ZgrpcClient.hh ZgrpcServer.hh)
