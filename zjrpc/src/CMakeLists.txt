z_add_library(Zjrpc
  EXPORTS Zjrpc_EXPORTS
  SOURCES ZjrpcLib.cc
  HEADERS ZjrpcLib.hh Zjrpc.hh ZjrpcPending.hh ZjrpcCompletion.hh ZjrpcInbound.hh
    ZjrpcIO.hh ZjrpcStdio.hh ZjrpcHTTP.hh ZjrpcDispatch.hh ZjrpcWS.hh
    ZjrpcClient.hh ZjrpcServer.hh)
