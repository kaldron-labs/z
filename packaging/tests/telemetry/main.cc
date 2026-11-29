#include <zlib/ZtcApp.hh>
#include <zlib/ZumMgmt.hh>

int main()
{
  Ztc::App app;
  if (app.state() != ZmEngineState::Stopped ||
      ZuCSpan{Ztc::Group::name(Ztc::Group::App)} != "App")
    return 1;

  auto route = Zum::managementRoute(0);
  return route && Zum::managementOperation(route->method, route->path) == 0 ? 0 : 1;
}
