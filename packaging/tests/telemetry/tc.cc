// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZtcFB.hh>

int main()
{
  return ZuCSpan{Ztc::Group::name(Ztc::Group::App)} == "App" ? 0 : 1;
}
