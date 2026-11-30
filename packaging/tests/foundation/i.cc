// This code is licensed by the MIT license (see LICENSE for details)

#include <zof/ZiFile.hh>

int main()
{
  return ZiStat{"sample.cf"}.size() > 0 ? 0 : 1;
}
