// This code is licensed by the MIT license (see LICENSE for details)

#include <zlib/ZmDemangle.hh>
#include <zlib/ZmTopology.hh>

int main(int argc, char **argv)
{
  if (argc != 2 || ZuCSpan{ZmDemangle_{argv[1]}} != "foo()") return 1;
  return ZmTopology::hwloc() ? 0 : 1;
}
