// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZtcFB.hh>

int main()
{
  return ZuCSpan{Ztc::Group::name(Ztc::Group::App)} == "App" ? 0 : 1;
}
