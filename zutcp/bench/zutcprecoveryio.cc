//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details).

#include <arpa/inet.h>
#include <linux/if_ether.h>
#include <net/if.h>
#include <netpacket/packet.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static constexpr int Reserve = 4 << 20;
static constexpr unsigned Slots = 16;
static constexpr unsigned FrameMax = 256;
static constexpr unsigned Port = 18187;

struct PacketSlot {
  unsigned id = 0, length = 0;
  unsigned char frame[FrameMax];
};

class Socket {
public:
  Socket() : m_fd{socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL))} { }
  ~Socket() { if (m_fd >= 0) close(m_fd); }
  int fd() const { return m_fd; }
private:
  int m_fd;
};

static bool privateNet()
{
  struct stat local, host;
  return !stat("/proc/self/ns/net", &local) && !stat("/proc/1/ns/net", &host) &&
    (local.st_dev != host.st_dev || local.st_ino != host.st_ino);
}

static int error(const char *text)
{
  fprintf(stderr, "%s\n", text);
  return 1;
}

// The only eligible transmission is an actual unmodified inbound SYNACK from
// the private fixture's server. The Node observer identifies the matching flow.
static bool synAck(const unsigned char *data, unsigned length)
{
  if (length < 54 || length > FrameMax) return false;
  unsigned off;
  if (data[12] == 8 && data[13] == 0 && data[23] == 6)
    off = 14 + (data[14] & 15) * 4;
  else if (data[12] == 0x86 && data[13] == 0xdd && data[20] == 6)
    off = 54;
  else
    return false;
  return off >= 34 && off + 20 <= length &&
    ((unsigned(data[off]) << 8) | data[off + 1]) == Port &&
    (data[off + 13] & 0x17) == 0x12;
}

static int observe(int rx, int tx, int client, int server)
{
  PacketSlot slots[Slots];
  unsigned serial = 0, overflow = 0;
  bool sent = false;
  unsigned char frame[65535];
  char hex[2 * sizeof(frame) + 1];
  static constexpr char Digits[] = "0123456789abcdef";
  for (;;) {
    pollfd ready[] = {{STDIN_FILENO, POLLIN, 0}, {rx, POLLIN, 0}};
    if (poll(ready, 2, 30000) <= 0) return error("fault observer poll failed or timed out");
    if (ready[0].revents) {
      char line[64];
      if (!fgets(line, sizeof(line), stdin)) return 0;
      unsigned id;
      char trailing;
      if (sent || sscanf(line, "R %u %c", &id, &trailing) != 1 || !id)
	return error("invalid one-shot replay request");
      const auto &packet = slots[id % Slots];
      if (packet.id != id) return error("requested SYNACK is absent from the capture window");
      timespec when;
      if (clock_gettime(CLOCK_REALTIME, &when) < 0 ||
	  send(tx, packet.frame, packet.length, 0) != packet.length)
	return error("unchanged SYNACK forwarding failed");
      sent = true;
      printf("S %lld %ld\n", static_cast<long long>(when.tv_sec), when.tv_nsec);
    }
    if (!ready[1].revents) continue;
    sockaddr_ll address{};
    iovec data{frame, sizeof(frame)};
    alignas(cmsghdr) unsigned char storage[CMSG_SPACE(sizeof(uint32_t))];
    msghdr msg{};
    msg.msg_name = &address;
    msg.msg_namelen = sizeof(address);
    msg.msg_iov = &data;
    msg.msg_iovlen = 1;
    msg.msg_control = storage;
    msg.msg_controllen = sizeof(storage);
    const auto count = recvmsg(rx, &msg, 0);
    if (count < 0 || (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)))
      return error("observer receive failed or truncated");
    for (auto *cmsg = CMSG_FIRSTHDR(&msg); cmsg; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
      if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SO_RXQ_OVFL) continue;
      if (cmsg->cmsg_len != CMSG_LEN(sizeof(uint32_t))) return error("invalid drop counter");
      uint32_t dropped;
      memcpy(&dropped, CMSG_DATA(cmsg), sizeof(dropped));
      overflow = dropped;
    }
    const char side = address.sll_ifindex == client ? 'c' :
      address.sll_ifindex == server ? 's' : '-';
    const bool outgoing = address.sll_pkttype == PACKET_OUTGOING;
    const unsigned size = side != '-' ? count : 0;
    unsigned id = 0;
    if (side == 's' && !outgoing && !sent && synAck(frame, size)) {
      id = ++serial;
      auto &saved = slots[id % Slots];
      saved.id = id;
      saved.length = size;
      memcpy(saved.frame, frame, size);
    }
    for (unsigned i = 0; i < size; ++i) {
      hex[2 * i] = Digits[frame[i] >> 4];
      hex[2 * i + 1] = Digits[frame[i] & 15];
    }
    hex[2 * size] = 0;
    printf("P %c %d %u %u %s\n", side, outgoing, overflow, id, hex);
    if (ferror(stdout)) return error("fault observer output failed");
  }
}

int main()
{
  if (!privateNet()) return error("fault observer requires a private namespace");
  const int client = if_nametoindex("zbenchca"), server = if_nametoindex("zbenchsa");
  if (!client || !server || !if_nametoindex("zbenchbr")) return error("missing private bridge");
  Socket rx, tx;
  if (rx.fd() < 0 || tx.fd() < 0) return error("could not open private packet sockets");
  int actual = 0;
  socklen_t len = sizeof(actual);
  if (setsockopt(rx.fd(), SOL_SOCKET, SO_RCVBUF, &Reserve, sizeof(Reserve)) ||
      getsockopt(rx.fd(), SOL_SOCKET, SO_RCVBUF, &actual, &len))
    return error("fault observer reserve unavailable");
  if (actual < Reserve &&
      (setsockopt(rx.fd(), SOL_SOCKET, SO_RCVBUFFORCE, &Reserve, sizeof(Reserve)) ||
       getsockopt(rx.fd(), SOL_SOCKET, SO_RCVBUF, &actual, &len) || actual < Reserve))
    return error("fault observer reserve unavailable");
  const int enable = 1;
  if (setsockopt(rx.fd(), SOL_SOCKET, SO_RXQ_OVFL, &enable, sizeof(enable)))
    return error("could not enable the receive drop counter");
  sockaddr_ll output{};
  output.sll_family = AF_PACKET;
  output.sll_ifindex = client;
  if (bind(tx.fd(), reinterpret_cast<sockaddr *>(&output), sizeof(output)))
    return error("could not bind the private client-side socket");
  setvbuf(stdout, nullptr, _IOLBF, 0);
  printf("R %d %d\n", Reserve, actual);
  return observe(rx.fd(), tx.fd(), client, server);
}
