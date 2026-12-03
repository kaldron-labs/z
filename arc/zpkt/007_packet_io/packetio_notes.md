Keep the planned recvmmsg() / sendmmsg() design for libZpkt_afp. Packetio supports the Tx choice
and gives a concrete reason to benchmark a second Rx path. Its mapped receive ring addresses
burst loss, but adds memory, a copy into application-owned storage, and a block-retirement delay
that matters for sparse FIX traffic. The clearest optimization to borrow immediately is in the
existing AF_XDP backend. AFP plan (zpkt_afp.md:55) · Packetio AF_PACKET implementation
(https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afpacket/tpacket.go#L12-L23)

### How the existing backends differ

 Backend                 AF_XDP
 Significant difference  Packetio pairs Rx and Tx on each queue, gives each socket its own UMEM,
			 and submits a validated descriptor slice in one call. zpkt shares one
			 registered arena across queues, sends through queue zero with a
			 dedicated sender, and implements vector send by calling scalar send
			 once per packet.
 Implication for zpkt    Keep the shared arena. Borrow the batch submission idea. For an
			 already-available vector, zpkt could publish the accepted prefix and
			 update the sender’s pending count once. That reduces ring and cross-
			 core bookkeeping without waiting for another packet or delaying a
			 singleton. Packetio queue layout (https://github.com/atoonk/packetio/
			 blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afxdp/afxdp.go#L210-L250)
			 · Packetio Tx (https://github.com/atoonk/packetio/blob/
			 a92b0d6187cb553d235deb98f59f2fab30023f43/afxdp/queues.go#L120-L142) ·
			 Zpkt arena (zpkt/INTERFACE.md:92) · Zpkt Tx (zpkt/xdp/ZpktXDP.cc:634)
────────────────────────────────────────────────────────────────────────────────────────────────
 Backend                 DPDK
 Significant difference  Both use native PMD burst I/O. Packetio supports multiple hardware
			 queues and uses custom mempool operations to receive the identities of
			 freed mbufs. zpkt configures one Rx/Tx pair and, after asking the PMD
			 to clean up, checks a bounded set of outstanding mbufs for retirement.
 Implication for zpkt    Packetio can avoid scanning outstanding frames. Its return mechanism
			 cannot directly tell zpkt when the driver releases a frame that TCP
			 still holds for retransmission. Preserve that ownership distinction.
			 Revisit completion handling if profiling shows the scan costs
			 appreciable time. Packetio queue configuration (https://github.com/
			 atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/dpdk/
			 options.go#L130-L162) · Packetio reclaim (https://github.com/atoonk/
			 packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/dpdk/internal/
			 queue/queue.go#L556-L583) · Zpkt queue setup (zpkt/dpdk/
			 ZpktDpdkNif.cc:296) · Zpkt retirement (zpkt/dpdk/ZpktDpdkNif.cc:519)

### Where the AF_PACKET plan agrees and diverges

Tx agrees. Both use batched sendmmsg(). Packetio also tried PACKET_TX_RING and reports that it
was slower on its setup. That supports the planned Tx path. Packetio AF_PACKET README
(https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afpacket/README.md#L6-L11)
· Planned Tx path (zpkt_afp.md:75)

Rx differs materially. The plan receives directly into the final, independently retainable pool
slots. Packetio previously used recvmmsg() and reports roughly 600–700 kpps forwarding, with
substantial drops at higher offered loads on its setup. It switched to TPACKET_V3 so the kernel
could absorb bursts while the reader was busy. Packetio then copies each frame from the ring
into its application pool, allowing the ring block to be recycled while the application retains
a packet. Its default geometry costs 10 MiB per Rx queue, plus an 8 MiB application region
shared across the device. A partially filled block has a 1 ms retirement timeout, so a sparse
request can wait for block retirement before userspace sees it. Packetio’s forwarding result
establishes a burst-throughput risk for the plan. It does not establish a FIX latency advantage
for the ring. Ring rationale and geometry
(https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afpacket/tpacket.go#L12-L60)
· Receive copy
(https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afpacket/tpacket.go#L413-L422)
· Pool defaults
(https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afpacket/options.go#L31-L40)

### What I would test for latency and memory efficiency

1. Measure sparse requests and short bursts separately. Keep the planned managed FIX p50/p99 and
   add a burst-size sweep that records peer-observed loss, actual socket receive-buffer size,
   and bytes allocated to pools and rings. Include per-core softirq CPU alongside process CPU.
   Packetio saw kernel receive processing dominate under overload. This would show whether
   recvmmsg() loses packets at loads zpkt actually needs to sustain, and whether a ring earns
   its memory and latency cost. Planned benchmark (zpkt_afp.md:118) · Packetio load measurements
   (https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afpacket/README.md#L167-L190)

2. A/B test PACKET_QDISC_BYPASS on AFP Tx. Packetio requests it to avoid queueing before the
   driver. A full device queue can then drop a frame, so compare FIX p99 and TCP retransmissions
   under contention before choosing a default. A shorter local send path can still produce a
   longer request/response tail. Packetio socket setup
   (https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afpacket/afpacket.go#L177-L186)

3. Test packet placement before spending more memory on buffers. On Zen, packetio reports that
   shifting the packet start by one 64-byte cache line reduced one 1,500-byte Tx copy from 933
   to 188 cycles by avoiding 4 KiB aliasing. That is a copy microbenchmark worth repeating at
   actual FIX frame sizes. Test an alignment-compatible offset for data pools and preserve the
   existing small control-packet backing stride. Packetio measurement
   (https://github.com/atoonk/packetio/blob/a92b0d6187cb553d235deb98f59f2fab30023f43/afpacket/rxqueue.go#L89-L99)
   · Zpkt pool geometry (zpkt_afp.md:45)
