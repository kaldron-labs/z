// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZfCf.hh>

int main()
{
  auto parsed = ZfCf::scan("name: Z");
  return parsed.p<0>() == 7 && parsed.p<1>() ? 0 : 1;
}
