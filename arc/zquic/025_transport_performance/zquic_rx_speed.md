The first change I’d make is to stop waking multiplexer Rx solely because QUIC Rx returned a
packet buffer while the AF_XDP FILL ring still had ample buffers. On the current build, the
client made a median 3,752 AF_XDP eventfd writes and the server 5,459 per 10,000 GETs. Across
three runs, every observed write occurred with 1,019–1,024 buffers still published and the FILL
ring’s NEED_WAKEUP flag clear. A separate call-stack trace confirmed that releasing QUIC receive
buffers caused these writes during traffic. FILL-ring measurements (/home/ubuntu/rx-audit-
PncCDm/fill-summary.tsv) · Client stacks (/home/ubuntu/rx-audit-PncCDm/client.stacks.tsv) ·
Server stacks (/home/ubuntu/rx-audit-PncCDm/server.stacks.tsv)

### Where the syscalls occur

I measured release zhttp → zhttpd over H3 on the private AF_XDP copy-mode veth pair, with QUIC
Rx separate and QUIC Tx colocated with multiplexer Tx. These are medians from three -j3 -n10000
runs per measurement. The futex and epoll counts cover the whole process. The eventfd probe
identifies the AF_XDP wake descriptor specifically. Syscall counts (/home/ubuntu/rx-audit-
PncCDm/counts.tsv) · Eventfd counts (/home/ubuntu/rx-audit-PncCDm/fill-summary.tsv)

 Calls per 10,000 GETs               zhttp     zhttpd
━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━  ━━━━━━━━  ━━━━━━━━━
 futex() across all threads         63,559    114,323
─────────────────────────────────  ────────  ─────────
 epoll_wait()                        8,754     12,045
─────────────────────────────────  ────────  ─────────
 AF_XDP eventfd writes               3,752      5,459
─────────────────────────────────  ────────  ─────────
 Successful AF_XDP eventfd reads     3,722      5,453
─────────────────────────────────  ────────  ─────────
 poll() across the whole process         1          1

The receive path already avoids a syscall at each layer. Multiplexer Rx consumes mapped XDP
descriptors. Zutcp parses IP and UDP, attaches the registered backing to the Zi receive context,
and calls the endpoint inline. The first routine thread crossing is multiplexer Rx → QUIC Rx,
currently one scheduler submission per datagram. QUIC then delivers contiguous stream data to
the H3 parser on QUIC Rx. When that owner releases the backing, the pool-return callback can
signal multiplexer Rx in the opposite direction. XDP receive loop (zpkt/xdp/ZpktXDP.cc:658) ·
Zutcp delivery into Zi (zutcp/src/ZutcpUDP.cc:104) · QUIC endpoint (zquic/src/Zquic_.hh:692) ·
H3 request processing (zhttp/src/ZhttpServerImpl.hh:1332)

### Improvements in priority order

1. Wake for a returned buffer only when Rx needs it to refill. Today returned() coalesces
   repeated returns and checks whether Rx is parking, but it signals without knowing whether any
   queue is short of buffers. Have the Rx owner arm a refill notification when a queue falls
   below a low-water mark and replenishment is blocked on the shared pool. After arming, recheck
   the pool before sleeping. The first eligible return signals once. Normal packet arrivals
   continue to drive top-ups. Keep scheduler and shutdown wakes independent, and preserve the
   driver kick when FILL NEED_WAKEUP is set. The critical test is exhausting the pool, stopping
   arrivals, and returning the only available buffer from another thread. That return must
   restart receive service. Return callback (zpkt/xdp/ZpktXDP.cc:508) · Refill and park protocol
   (zpkt/xdp/ZpktXDP.cc:658) · Linux AF_XDP wakeup contract
   (https://docs.kernel.org/networking/af_xdp.html#xdp-use-need-wakeup-bind-flag)

2. Hand already-ready datagrams to QUIC Rx together. XDP already consumes up to 64 descriptors
   per turn, but the client and server endpoints each post one closure per datagram. The trace
   shows actual scheduler-ring futex wakes at both dispatch sites. Preserve separate Rx
   ownership and pass a bounded group of existing packet references in one post when several are
   already available for the same endpoint. Dispatch a singleton immediately. Flush a partial
   group before parking, yielding, or tearing down the endpoint. Preserve arrival order, per-
   packet metadata and backing lifetimes. The scheduler already skips the futex wake while the
   consumer is spinning, so the expected saving depends on actual burst sizes and how often QUIC
   Rx parks between packets. XDP descriptor loop (zpkt/xdp/ZpktXDP.cc:713) · Client dispatch
   (zquic/src/ZquicCliLink.hh:1521) · Server dispatch (zquic/src/Zquic.hh:1355) · Scheduler wake
   condition (zm/src/ZmRing.hh:998)

3. Use that same burst boundary for QUIC Rx → Tx work. Local ACK-range updates already pair two
   packets when Rx knows another dispatch is queued. An explicit ingress batch would give Rx the
   actual boundary and remove the need to infer it from a separately published packet sequence.
   Apply compatible range updates in order in one Tx post, cutting the batch at an immediate-ACK
   trigger or deadline. Keep ACK state Tx-owned. A second measured wake site is newStream(),
   which posts Tx registration for each new stream. Where registration and another Tx operation
   are already ready in the same turn, they can share one post, with registration executed
   first. Ordinary incoming peer ACKs already have a separate publication path that wakes a
   waiting sender selectively. Local ACK handoff (zquic/src/ZquicLink.hh:5645) · Stream
   registration (zquic/src/ZquicLink.hh:10645) · Peer ACK handling (zquic/src/ZquicLink.hh:7421)

I’d measure change 1 independently. Its effect should be visible directly in eventfd writes,
reads, and epoll returns. For change 2, I’d record the distribution of datagrams per handoff and
actual futex wakes alongside throughput and serial GET p95. One poll() per process run gives the
AF_XDP driver-kick path little scope for savings on this workload.
