The first change I’d make is to send H3 headers and the final FIN in one QUIC stream operation
for bodyless requests. In a decoded 300-request run, every GET sent 7 bytes, then 52 bytes, then
a zero-length FIN, in three separate datagrams. Every response also sent its FIN separately.
Reducing that packet count saves work on both endpoints, including ACK processing, thread
wakeups, and AF_XDP kicks. Decoded frames (/home/ubuntu/zhttp-xdp-nIfRti/tx-audit-A9E6Kp/
frames.tsv)

### What the syscall counts show

I ran three release-build zhttp → zhttpd H3 trials per backend at -j3 -n10000 on the same
private veth pair. QUIC Tx shared multiplexer Tx, and QUIC Rx remained separate. These are
median counts per endpoint for the whole run.

Calls per 10,000 requests                  zhttp     zhttpd
━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━  ━━━━━━━━━  ━━━━━━━━━
AF_XDP sendto() kicks                     22,577     27,058
───────────────────────────────────────  ─────────  ─────────
Kernel UDP sendmsg() calls                53,070     54,893
───────────────────────────────────────  ─────────  ─────────
AF_XDP process-wide futex() calls        116,991    152,520
───────────────────────────────────────  ─────────  ─────────
Kernel UDP process-wide futex() calls    127,674    153,591

AF_XDP already used roughly half as many transmit syscalls as kernel UDP. The earlier AF_XDP
throughput regression cannot be explained by a higher transmit syscall count. A separate call-
stack trace showed scheduler-ring waits and wakes dominated the recorded futex calls. Recurring
wake sites included the dedicated XDP sender, multiplexer Rx handing packets to QUIC Rx, and
QUIC Rx posting ACK ranges to Tx. The counts include startup and shutdown and measure frequency
rather than time spent. AF_XDP counts (/home/ubuntu/zhttp-xdp-nIfRti/tx-audit-A9E6Kp/counts.tsv)
· Kernel counts (/home/ubuntu/zhttp-xdp-nIfRti/tx-audit-A9E6Kp/kernel-counts.tsv) · Call-stack
breakdown (/home/ubuntu/zhttp-xdp-nIfRti/tx-audit-A9E6Kp/stack-summary.txt)

### Improvements in priority order

1. Submit all ready H3 ranges and FIN together. H3 submits encoded header ranges individually.
   Each admitted QUIC stream operation calls notifyTx(), which immediately flushes the link. H3
   subsequently sends FIN through a separate finish path. StreamTxOp already carries multiple
   ranges and a FIN bit. Use one operation for a bodyless GET, and attach FIN to the final DATA
   or trailers operation when the producer knows it is finished. Keep Rx’s logical-close
   bookkeeping and the server’s early-response handling. For streaming responses, send ready
   headers immediately and combine only bytes already available in the same producer turn. H3
   header writer (zhttp/src/ZhttpH3.hh:1650) · QUIC stream admission (zquic/src/
   ZquicStream.hh:960) · Client finish (zhttp/src/ZhttpClientImpl.hh:3234) · Server finish
   (zhttp/src/ZhttpServerImpl.hh:1541)

2. Return stream credit immediately on Rx and advertise it in larger increments. In the 300-
   request capture, zhttpd sent MAX_STREAMS_BIDI in 242 datagrams. 227 carried only that update,
   optionally with an ACK or padding. returnStreamCreditRx() currently extends the limit by one
   and posts a flow update for each eligible stream. Track the latest earned limit on Rx and
   publish it when the peer’s remaining advertised allowance falls to a low-water mark. Send
   promptly for small windows or a blocked peer. This preserves early credit return and removes
   a frequent reason to wake Tx and emit a control packet. Credit return (zquic/src/
   ZquicLink.hh:10469) · Flow-update post (zquic/src/ZquicLink.hh:1153) · Wire counts (/home/
   ubuntu/zhttp-xdp-nIfRti/tx-audit-A9E6Kp/wire-counts.tsv)

3. Batch ordinary ACK-range handoffs within an available Rx burst. noteAck() posts a lambda for
   each newly accepted packet. In the capture, 782 client datagrams and 597 server datagrams
   carried only ACKs or ACKs with padding. First remeasure after reducing H3 and credit packets,
   since both generate ACK demand. For the remaining traffic, capture same-path, same-space
   range updates already available in one Rx turn and apply them together on Tx. Preserve
   eliciting counts, ECN totals, receive timestamps, immediate-ACK triggers, and the earliest
   deadline. Flush at the end of the available burst so an isolated packet never waits for
   another arrival. The pending ACK state stays Tx-owned. ACK handoff (zquic/src/
   ZquicLink.hh:5612) · ACK due rules (zquic/src/ZquicRecovery.hh:305)

4. Check actual ring work before each AF_XDP kick. The dedicated sender calls sendto() before
   reading the consumer index. I observed a median 948 client kicks and 1,043 server kicks
   entering with an empty published ring, about 4% of calls. Reconcile consumer progress first,
   then kick when descriptors are published and the Tx ring requests a wakeup. Preserve the
   atomic last-drain handoff and recheck publication before relinquishing ownership, since the
   producer increments m_txPending before ring.commit(). On this veth, XDP_OPTIONS confirmed
   copy mode and NEED_WAKEUP was set at every measured kick. Checking that flag alone would have
   skipped none of them. Sender loop (zpkt/xdp/ZpktXDP.cc:469) · Descriptor publication
   (zpkt/xdp/ZpktXDP.cc:648) · Linux AF_XDP wakeup semantics
   (https://docs.kernel.org/networking/af_xdp.html#xdp-use-need-wakeup-bind-flag)

The middle of the path already avoids an extra syscall per layer. With colocated Tx, zquic
submits directly to the endpoint, Zi invokes the plugin on its owner thread, Zutcp reuses the
resolved UDP path for the same peer IP, and completion polling reads the mapped CQ. One separate
opportunity applies to a server alternating among different peer IPs. Its one-entry path cache
can repeatedly trigger interface and netlink queries. A bounded path cache with route and
neighbor invalidation would address that workload. The single-peer benchmark exercised the
cache-hit path after setup. Endpoint submission (zquic/src/Zquic_.hh:1040) · Zi plugin dispatch
(zi/src/ZiMultiplex.cc:2099) · Zutcp route lookup (zutcp/src/ZutcpUDP.cc:145) · CQ drain (zpkt/
xdp/ZpktXDP.cc:739)

I’d validate the first two changes independently against datagrams per request, kicks per
request, and single-request latency. They have the clearest wire-level evidence and can reduce
syscall frequency without introducing a batching delay. No repository code was changed for this
audit.
