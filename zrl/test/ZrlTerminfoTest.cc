#include <zof/ZuTestUtil.hh>

using namespace ZuTestUtil;

#ifdef _WIN32
static void terminfo() {
  ZuTestScope(terminfo);
  ZuCHECK(true, "terminfo is not used on Windows");
}
#else

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>

#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <linux/unistd.h>

#include <zof/ZuArray.hh>

#include <zof/ZtPlatform.hh>

#include <zof/ZrlTerminfo.hh>

#define CHECK(x) ZuCHECK(x, #x)

static char *getCapStr(const char *cap) {
  char *s = ::tigetstr(cap);
  if (s == reinterpret_cast<char *>(static_cast<uintptr_t>(-1)))
    s = nullptr;
  return s;
}
static bool getCapFlag(const char *cap) {
  int i = ::tigetflag(cap);
  if (i < 0) i = 0;
  return i;
}
#if 0
static unsigned getCapNum(const char *cap) {
  int i = ::tigetnum(cap);
  if (i < 0) i = 0;
  return i;
}
#endif
template <typename ...Args>
static char *expandCap(const char *cap, Args &&...args) {
  return ::tiparm(cap, static_cast<int>(ZuFwd<Args>(args))...);
}

static void terminfo()
{
  ZuTestScope(terminfo);
  int fd = ::open("/dev/tty", O_RDWR, 0);
  if (fd < 0) {
    ZuCHECK(true, "/dev/tty unavailable; terminfo environment skipped");
    return;
  }

  {
    Zt::setenv("TERM", "hz1500");
    setupterm(nullptr, fd, nullptr);
    CHECK(getCapFlag("hz"));
    CHECK(getCapFlag("am"));
    CHECK(!getCapFlag("xenl"));
    del_curterm(cur_term);
  }
  {
    Zt::setenv("TERM", "vt100");
    setupterm(nullptr, fd, nullptr);
    CHECK(!getCapFlag("hz"));
    CHECK(getCapFlag("am"));
    CHECK(getCapFlag("xenl"));
    const char *cuu = getCapStr("cuu");
    CHECK(cuu);
    if (cuu) {
      CHECK(!strcmp(expandCap(cuu, 1), "\x1b[1A"));
    }
    del_curterm(cur_term);
  }
  ::close(fd);
}

#endif /* !_WIN32 */

int main(int argc, char **argv)
{
  parse(argc, argv);
  ZuTestMain();
  ZuTestCall(terminfo);
  return 0;
}
