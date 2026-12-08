//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details).

#include <arpa/inet.h>
#include <linux/if_ether.h>
#include <net/if.h>
#include <netpacket/packet.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static constexpr int Reserve = 4 << 20;
static constexpr unsigned WireMax = 1514;
static constexpr unsigned CaptureMax = 65535;

static bool privateFixture()
{
  struct stat local, host;
  const auto *enabled = getenv("ZPKT_RUN_FIXTURE");
  return enabled && !strcmp(enabled, "1") && !stat("/proc/self/ns/net", &local) &&
    !stat("/proc/1/ns/net", &host) && (local.st_dev != host.st_dev || local.st_ino != host.st_ino);
}

static int error(const char *message)
{
  fprintf(stderr, "%s\n", message);
  return 1;
}

// The unbound receive socket is scoped to these same bridge ports.
static int device(const char *name)
{
  if (strcmp(name, "zutcpca") && strcmp(name, "zutcpsa") &&
      strcmp(name, "zutcpmlpa") && strcmp(name, "zutcpmlpb")) return 0;
  return if_nametoindex(name);
}

class PacketSocket {
public:
  PacketSocket() : m_fd{socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL))} { }
  ~PacketSocket() { if (m_fd >= 0) close(m_fd); }
  int fd() const { return m_fd; }
  bool bindDevice(int index) const {
    sockaddr_ll addr{};
    addr.sll_family = AF_PACKET;
    addr.sll_ifindex = index;
    return !bind(m_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
  }
private:
  int m_fd;
};

static bool receive(int fd, int timeout, int bridgeClient, int bridgeServer)
{
  // Discard packets for other interfaces while respecting one monotonic timeout.
  timespec initial{};
  if (clock_gettime(CLOCK_MONOTONIC, &initial)) return false;
  const int allotted = timeout;
  unsigned char frame[CaptureMax];
  for (;;) {
    pollfd ready{fd, POLLIN, 0};
    const int events = poll(&ready, 1, timeout);
    if (!events) {
      puts("T");
      return true;
    }
    if (events < 0 || !(ready.revents & POLLIN)) return false;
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
    const auto count = recvmsg(fd, &msg, 0);
    if (count < 0 || (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC))) return false;
    if (!bridgeClient || address.sll_ifindex == bridgeClient ||
	address.sll_ifindex == bridgeServer) {
      int drops = -1;
      for (auto *cmsg = CMSG_FIRSTHDR(&msg); cmsg; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
	if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SO_RXQ_OVFL) continue;
	if (cmsg->cmsg_len != CMSG_LEN(sizeof(uint32_t))) return false;
	uint32_t count;
	memcpy(&count, CMSG_DATA(cmsg), sizeof(count));
	if (count > 0x7fffffffu) return false;
	drops = int(count);
      }
      static constexpr char Digits[] = "0123456789abcdef";
      char hex[2 * CaptureMax + 1];
      for (unsigned i = 0; i < unsigned(count); ++i) {
	hex[2 * i] = Digits[frame[i] >> 4];
	hex[2 * i + 1] = Digits[frame[i] & 15];
      }
      hex[count * 2] = 0;
      const char side = !bridgeClient ? '-' : address.sll_ifindex == bridgeClient ? 'c' : 's';
      printf("P %c %d %d %s\n", side, address.sll_pkttype == PACKET_OUTGOING, drops, hex);
      return !ferror(stdout);
    }
    timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now)) return false;
    const auto elapsed = (now.tv_sec - initial.tv_sec) * 1000 +
      (now.tv_nsec - initial.tv_nsec) / 1000000;
    timeout = allotted - int(elapsed);
    if (timeout <= 0) {
      puts("T");
      return true;
    }
  }
}

static int nibble(char value)
{
  if (value >= '0' && value <= '9') return value - '0';
  if (value >= 'a' && value <= 'f') return value - 'a' + 10;
  return -1;
}

static bool fixtureFrame(const unsigned char *data, unsigned length)
{
  if (length < 54) return false;
  unsigned offset;
  if (data[12] == 8 && data[13] == 0 && data[14] >> 4 == 4 && data[23] == 6)
    offset = 14 + (data[14] & 15) * 4;
  else if (data[12] == 0x86 && data[13] == 0xdd && data[14] >> 4 == 6 && data[20] == 6)
    offset = 54;
  else
    return false;
  if (offset < 34 || offset + 20 > length) return false;
  const unsigned source = (unsigned(data[offset]) << 8) | data[offset + 1];
  const unsigned target = (unsigned(data[offset + 2]) << 8) | data[offset + 3];
  return source == 18181 || target == 18181 || source == 18191 || target == 18191;
}

static bool transmit(int fd, const char *hex)
{
  const auto size = strlen(hex);
  if (size < 2 || size % 2 || size > 2 * WireMax || fd < 0) return false;
  unsigned char frame[WireMax];
  for (unsigned i = 0; i < size / 2; ++i) {
    const int high = nibble(hex[2 * i]), low = nibble(hex[2 * i + 1]);
    if (high < 0 || low < 0) return false;
    frame[i] = (high << 4) | low;
  }
  if (!fixtureFrame(frame, size / 2) || send(fd, frame, size / 2, 0) != ssize_t(size / 2))
    return false;
  puts("S");
  return !ferror(stdout);
}

int main(int argc, char **argv)
{
  if (argc != 6 || !privateFixture()) return error("requires a private TCP fixture");
  const auto parent = getppid();
  if (parent <= 1 || prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != parent)
    return error("fixture packet controller exited");
  const bool bridge = !strcmp(argv[1], "bridge");
  const int rxIndex = bridge ? 0 : device(argv[1]);
  const int client = bridge ? device("zutcpca") : 0;
  const int server = bridge ? device("zutcpsa") : 0;
  if (bridge ? !client || !server || !if_nametoindex("zutcpbr") : !rxIndex)
    return error("missing private fixture interface");
  const auto mark = strtoul(argv[4], nullptr, 16);
  if (mark && mark != 0x5a17 && mark != 0x5a18) return error("invalid fixture mark");
  const int target[] = {device(argv[2]), device(argv[3])};
  PacketSocket rx, first, second;
  if (rx.fd() < 0 || (!bridge && !rx.bindDevice(rxIndex))) return error("could not bind receiver");
  const int tx[] = {target[0] && first.bindDevice(target[0]) ? first.fd() : -1,
    target[1] && second.bindDevice(target[1]) ? second.fd() : -1};
  if ((strcmp(argv[2], "-") && tx[0] < 0) || (strcmp(argv[3], "-") && tx[1] < 0))
    return error("could not bind transmitter");
  const int selectedMark = mark;
  if (mark && (tx[0] < 0 || setsockopt(tx[0], SOL_SOCKET, SO_MARK, &selectedMark, sizeof(selectedMark))))
    return error("could not apply fixture mark");
  int actual = 0, forced = 0;
  if (!strcmp(argv[5], "reserve")) {
    socklen_t len = sizeof(actual);
    if (setsockopt(rx.fd(), SOL_SOCKET, SO_RCVBUF, &Reserve, sizeof(Reserve)) ||
	getsockopt(rx.fd(), SOL_SOCKET, SO_RCVBUF, &actual, &len))
      return error("receive reserve unavailable");
    forced = actual < Reserve;
    if (forced &&
	(setsockopt(rx.fd(), SOL_SOCKET, SO_RCVBUFFORCE, &Reserve, sizeof(Reserve)) ||
	 getsockopt(rx.fd(), SOL_SOCKET, SO_RCVBUF, &actual, &len) || actual < Reserve))
      return error("receive reserve unavailable");
    int enable = 1;
    if (setsockopt(rx.fd(), SOL_SOCKET, SO_RXQ_OVFL, &enable, sizeof(enable)) ||
	getsockopt(rx.fd(), SOL_SOCKET, SO_RXQ_OVFL, &enable, &len) || enable != 1)
      return error("could not enable capture drop counter");
  } else if (strcmp(argv[5], "-")) {
    return error("invalid reserve mode");
  }
  setvbuf(stdout, nullptr, _IOLBF, 0);
  printf("R %d %d\n", actual, forced);
  char command[2 * WireMax + 8];
  while (fgets(command, sizeof(command), stdin)) {
    const auto length = strlen(command);
    if (!length || command[length - 1] != '\n') return error("incomplete packet command");
    command[length - 1] = 0;
    int timeout;
    char extra;
    if (sscanf(command, "R %d %c", &timeout, &extra) == 1 && timeout > 0 && timeout <= 30000) {
      if (!receive(rx.fd(), timeout, client, server)) return error("packet receive failed");
    } else if (length > 5 && command[0] == 'S' && command[1] == ' ' && command[3] == ' ' &&
	(command[2] == '0' || command[2] == '1')) {
      if (!transmit(tx[command[2] - '0'], command + 4)) return error("private packet transmission failed");
    } else {
      return error("invalid packet command");
    }
  }
  return ferror(stdin) ? error("packet command input failed") : 0;
}
