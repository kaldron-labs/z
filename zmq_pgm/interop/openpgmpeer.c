//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2026 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

#include <dlfcn.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pgm/pgm.h>

static pgm_sock_t *sock;
static int shared_port;

static void log_message(int level, const char *message, void *context)
{
  (void)level;
  (void)context;
  fprintf(stderr, "%s\n", message);
}

// Exercise the same-host UDP unicast demux with matching socket options.
int setsockopt(int fd, int level, int name, const void *value, socklen_t size)
{
  typedef int (*SetOpt)(int, int, int, const void *, socklen_t);
  static SetOpt set;
  if (!set) set = (SetOpt)dlsym(RTLD_NEXT, "setsockopt");
  if (shared_port && level == SOL_SOCKET && name == SO_REUSEPORT) name = SO_REUSEADDR;
  return set(fd, level, name, value, size);
}

static int option(int name, int value)
{
  return pgm_setsockopt(sock, IPPROTO_PGM, name, &value, sizeof(value));
}

static int connect_peer(struct pgm_addrinfo_t *info, int udp)
{
  struct pgm_sockaddr_t addr = { .sa_port = 21200 };
  struct pgm_interface_req_t nic = {
    .ir_interface = info->ai_send_addrs->gsr_interface,
    .ir_address = info->ai_send_addrs->gsr_addr
  };
  int heartbeat[] = {100000, 200000, 400000};
  return pgm_socket(&sock, AF_INET, SOCK_SEQPACKET, udp ? IPPROTO_UDP : IPPROTO_PGM, NULL) &&
    (!udp || (option(PGM_UDP_ENCAP_UCAST_PORT, udp) && option(PGM_UDP_ENCAP_MCAST_PORT, udp))) &&
    option(PGM_MTU, 1500) && option(PGM_TXW_SQNS, 32) &&
    option(PGM_RXW_SQNS, 1024) && option(PGM_AMBIENT_SPM, pgm_secs(10)) &&
    pgm_setsockopt(sock, IPPROTO_PGM, PGM_HEARTBEAT_SPM, heartbeat, sizeof(heartbeat)) &&
    option(PGM_PEER_EXPIRY, pgm_secs(300)) &&
    option(PGM_SPMR_EXPIRY, pgm_msecs(250)) &&
    option(PGM_NAK_BO_IVL, pgm_msecs(20)) &&
    option(PGM_NAK_RPT_IVL, pgm_msecs(100)) &&
    option(PGM_NAK_RDATA_IVL, pgm_msecs(100)) &&
    option(PGM_NAK_DATA_RETRIES, 5) && option(PGM_NAK_NCF_RETRIES, 5) &&
    pgm_gsi_create_from_hostname(&addr.sa_addr.gsi, NULL) &&
    pgm_bind3(sock, &addr, sizeof(addr), &nic, sizeof(nic), &nic, sizeof(nic), NULL) &&
    pgm_setsockopt(sock, IPPROTO_PGM, PGM_JOIN_GROUP,
      info->ai_recv_addrs, sizeof(*info->ai_recv_addrs)) &&
    pgm_setsockopt(sock, IPPROTO_PGM, PGM_SEND_GROUP,
      info->ai_send_addrs, sizeof(*info->ai_send_addrs)) &&
    option(PGM_MULTICAST_LOOP, 1) && option(PGM_MULTICAST_HOPS, 1) &&
    option(PGM_NOBLOCK, 1) && pgm_connect(sock, NULL);
}

static int publish(const void *data, size_t size)
{
  size_t sent;
  return pgm_send(sock, data, size, &sent) == PGM_IO_STATUS_NORMAL && sent == size;
}

// Suppress multicast delivery while retaining originals in the Tx window.
static int loss(unsigned count)
{
  int fd;
  socklen_t size = sizeof(fd);
  if (!pgm_getsockopt(sock, IPPROTO_PGM, PGM_SEND_SOCK, &fd, &size)) return 0;
  unsigned char loop = 0;
  unsigned char hops = 0;
  if (setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop)) ||
      setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &hops, sizeof(hops))) return 0;
  while (count--) if (!publish("repair", 6)) return 0;
  loop = hops = 1;
  return !setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &hops, sizeof(hops)) &&
    !setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop)) &&
    publish("after", 5);
}

static int serve(void)
{
  char data[65536];
  puts("ready");
  fflush(stdout);
  for (;;) {
    size_t bytes;
    int status = pgm_recv(sock, data, sizeof(data), 0, &bytes, NULL);
    if (status == PGM_IO_STATUS_NORMAL) {
      // Only echo marked publications. Avoid feeding our own multicast back.
      if (bytes && (data[0] == 'Q' || data[0] == 'L')) {
	data[0] = 'R';
	if (!publish(data, bytes)) return 1;
      }
      continue;
    }
    if (status == PGM_IO_STATUS_RESET) continue;
    int timeout = -1;
    if (status == PGM_IO_STATUS_TIMER_PENDING || status == PGM_IO_STATUS_RATE_LIMITED) {
      struct timeval tv;
      socklen_t size = sizeof(tv);
      if (!pgm_getsockopt(sock, IPPROTO_PGM,
	  status == PGM_IO_STATUS_TIMER_PENDING ? PGM_TIME_REMAIN : PGM_RATE_REMAIN,
	  &tv, &size)) return 1;
      timeout = tv.tv_sec * 1000 + (tv.tv_usec + 999) / 1000;
    } else if (status != PGM_IO_STATUS_WOULD_BLOCK) return 1;
    struct pollfd fds[1 + PGM_BUS_SOCKET_READ_COUNT] = {{.fd = 0, .events = POLLIN}};
    int n = PGM_BUS_SOCKET_READ_COUNT;
    if (pgm_poll_info(sock, fds + 1, &n, POLLIN) < 0 || poll(fds, n + 1, timeout) < 0)
      return 1;
    if (fds[0].revents) {
      char command;
      if (read(0, &command, 1) != 1 || command == 'q') return 0;
      if (!loss(command == 'r' ? 1 : 40)) return 1;
    }
  }
}

int main(int argc, char **argv)
{
  struct pgm_addrinfo_t *info = NULL;
  if (argc != 4) return 1;
  shared_port = !strcmp(argv[3], "shared");
  pgm_log_set_handler(log_message, NULL);
  if (!pgm_init(NULL)) return 1;
  int result = 1;
  if (pgm_getaddrinfo(argv[1], NULL, &info, NULL) && connect_peer(info, atoi(argv[2])))
    result = serve();
  if (sock) pgm_close(sock, false);
  if (info) pgm_freeaddrinfo(info);
  pgm_shutdown();
  return result;
}
