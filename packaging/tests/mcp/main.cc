#include <zlib/Zjrpc.hh>
#include <zlib/Zmcp.hh>

int main()
{
  ZtString<> wire;
  Zjrpc::saveRequest(wire, Zjrpc::ID{int64_t{7}}, "tools/list", Zjrpc::EmptyObject{});
  return wire.find("\"jsonrpc\":\"2.0\"") >= 0 &&
    wire.find("\"method\":\"tools/list\"") >= 0 &&
    Zmcp::serverMethod("tools/list") >= 0 && Zmcp::serverMethod("unknown") < 0 ? 0 : 1;
}
