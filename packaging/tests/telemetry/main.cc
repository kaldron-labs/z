#include <zlib/ZumMgmt.hh>

int main()
{
  auto route = Zum::managementRoute(0);
  return route && Zum::managementOperation(route->method, route->path) == 0 ? 0 : 1;
}
