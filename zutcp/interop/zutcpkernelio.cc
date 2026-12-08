//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details).

#include <arpa/inet.h>
#include <errno.h>
#include <linux/if_ether.h>
#include <net/if.h>
#include <netpacket/packet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

class PacketSocket {
public:
  PacketSocket() : m_fd{socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL))} { }
  ~PacketSocket() { if (m_fd >= 0) close(m_fd); }
  int fd() const { return m_fd; }
private:
  int m_fd;
};

static bool privateNet()
{
  const char *enabled = getenv("ZPKT_RUN_FIXTURE");
  struct stat local, host;
  return enabled && !strcmp(enabled, "1") &&
    !stat("/proc/self/ns/net", &local) && !stat("/proc/1/ns/net", &host) &&
    (local.st_dev != host.st_dev || local.st_ino != host.st_ino);
}

static int error(const char *text)
{
  fprintf(stderr, "%s\n", text);
  return 1;
}

static int observe(int rx, int cli, int srv)
{
  unsigned char frame[65535];
  char hex[2 * sizeof(frame) + 1];
  static constexpr char Digits[] = "0123456789abcdef";
  for (;;) {
    pollfd ready[] = {{STDIN_FILENO, POLLIN, 0}, {rx, POLLIN, 0}};
    int events;
    do { events = poll(ready, 2, 25000); } while (events < 0 && errno == EINTR);
    if (events <= 0) return error("kernel fixture packet socket timed out or failed");
    if (ready[0].revents) return 0;
    if (!(ready[1].revents & POLLIN)) return error("kernel fixture packet socket closed");
    sockaddr_ll address{};
    socklen_t addressLen = sizeof(address);
    const auto length = recvfrom(rx, frame, sizeof(frame), 0,
      reinterpret_cast<sockaddr *>(&address), &addressLen);
    if (length < 0) return error("kernel fixture packet receive failed");
    const char side = address.sll_ifindex == cli ? 'c' :
      address.sll_ifindex == srv ? 's' : '-';
    if (side == '-') continue;
    timespec when;
    if (clock_gettime(CLOCK_REALTIME, &when) < 0) return error("kernel fixture clock failed");
    for (unsigned i = 0; i < unsigned(length); ++i) {
      hex[2 * i] = Digits[frame[i] >> 4];
      hex[2 * i + 1] = Digits[frame[i] & 15];
    }
    hex[2 * length] = 0;
    printf("%c %d %lld %ld %s\n", side, address.sll_pkttype == PACKET_OUTGOING,
      static_cast<long long>(when.tv_sec), when.tv_nsec, hex);
    if (ferror(stdout)) return error("kernel fixture observer output failed");
  }
}

int main(int argc, char **argv)
{
  if (argc != 2 || (strcmp(argv[1], "client") && strcmp(argv[1], "bridge")))
    return error("usage: zutcpkernelio client|bridge");
  if (!privateNet()) return error("kernel fixture observer requires a private namespace");
  const int cli = if_nametoindex("ztcpkca"), srv = if_nametoindex("ztcpksa");
  if (!cli || !srv || !if_nametoindex("ztcpkbr")) return error("missing kernel fixture bridge");
  PacketSocket rx;
  if (rx.fd() < 0) return error("could not open kernel fixture packet socket");
  if (!strcmp(argv[1], "client")) {
    sockaddr_ll address{};
    address.sll_family = AF_PACKET;
    address.sll_ifindex = cli;
    if (bind(rx.fd(), reinterpret_cast<sockaddr *>(&address), sizeof(address)))
      return error("could not bind kernel fixture packet socket");
  }
  setvbuf(stdout, nullptr, _IOLBF, 0);
  puts("ready");
  return observe(rx.fd(), cli, srv);
}
