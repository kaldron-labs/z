// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZePlatform.hh>

int main()
{
  return Ze::severity(Ze::Info) == "INFO" ? 0 : 1;
}
