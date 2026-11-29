// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZtcApp.hh>

int main()
{
  Ztc::App app;
  return app.state() == ZmEngineState::Stopped ? 0 : 1;
}
