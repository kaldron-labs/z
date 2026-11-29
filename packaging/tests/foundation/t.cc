// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZtRegex.hh>

int main()
{
  ZtRegexCaptures(captures, 1);
  return ZtREGEX("^Z$").m("Z", captures) > 0 ? 0 : 1;
}
