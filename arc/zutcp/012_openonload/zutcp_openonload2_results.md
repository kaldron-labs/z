# Zutcp OpenOnload experiments

## Baseline and RX dispatch

The current Clang `-O3` configuration built the scoped phase 1, 2, 3 and 5 dependency closure. Their unit suites passed. The baseline completed 48 private-veth runs across the direct Zi fixture and managed FIX, including kernel TCP, AF_XDP and DPDK `net_af_packet`. The direct runs cover depth one, multiple connections, pipeline, bursts and a solitary request after an idle gap. The benchmark artifacts retain each run, including the startup outliers.

The focused RX comparison used three alternating IPv4 AF_XDP pairs per shape on the same four application CPU placements. Both versions used the same Zpkt module and timestamp implementation. Values below are medians across individual runs. CPU time sums the two processes through owner shutdown, including setup and warmup.

| Shape | Exchanges/s before → cache | RTT p50 µs | p99 µs | p99.9 µs | CPU µs/exchange |
| --- | ---: | ---: | ---: | ---: | ---: |
| One connection, depth one | 22,337 → 22,352 | 43.54 → 43.70 | 60.36 → 60.76 | 74.96 → 77.23 | 72.57 → 72.28 |
| Four connections, depth one | 98,537 → 98,248 | 39.67 → 39.72 | 58.60 → 55.83 | 78.08 → 72.41 | 25.51 → 25.62 |
| Four connections, depth eight | 285,549 → 289,336 | 111.36 → 110.01 | 166.46 → 162.97 | 184.71 → 179.50 | 15.44 → 15.31 |
| 32 connections, depth eight | 338,754 → 353,915 | 752.20 → 724.97 | 907.80 → 878.10 | 2,184.74 → 2,143.80 | 15.43 → 14.62 |

At 32 connections, throughput increased in all three paired runs by 4.5%, 9.5% and 6.3%. p99 improved in two pairs and rose in one. At depth one, throughput and median RTT stayed within baseline variation. Separate uprobes observed 2,305 cache hits over 4,615 total ingress callbacks at one connection, 9,223 over 18,466 at four, and 60,110 over 147,651 at 32. The ingress denominators count both endpoints and include active-path traffic and controls.

[Raw baseline](/home/ubuntu/zutcp-openonload.MMnO5R/baseline) · [Paired RX runs](/home/ubuntu/zutcp-openonload.MMnO5R/rx-paired) · [32-flow counter run](/home/ubuntu/zutcp-openonload.MMnO5R/rx-count-32.log)

The quiet-flow fixture issues single requests on one connection while three depth-eight connections share its TX owner. Across three alternating runs, median overlapping p99 was 147.73 µs before the cache, 145.60 µs with the cache, and 148.41 µs with cache and TX batching. The 327–351 overlapping samples per run support a p99 comparison. This fixture used the default pacing policy.

[Quiet-flow runs](/home/ubuntu/zutcp-openonload.MMnO5R/quiet-paired)

## DPDK RX lookahead

Three alternating on/off pairs used the same managed FIX binary and the same DPDK module source, with the lookahead lowered out of the off arm. With four connections and depth 32 over `net_af_packet`, throughput rose 3.7%, 5.3%, and 6.1% in the three pairs. Prefetching stays enabled on the DPDK receive loop. Depth one stayed within variation.

| Shape | Exchanges/s off → on | RTT p50 µs | p99 µs | p99.9 µs | CPU µs/exchange |
| --- | ---: | ---: | ---: | ---: | ---: |
| One connection, depth one | 10,765 → 10,713 | 74.98 → 75.18 | 147.07 → 147.14 | 156.28 → 155.74 | 98.00 → 98.00 |
| Four connections, depth 32 | 135,771 → 141,449 | 942.58 → 898.65 | 1,095.14 → 984.64 | 1,326.16 → 1,034.02 | 39.25 → 37.50 |

With the final build and TX batching off, lookahead improved pipeline throughput in four of five additional pairs. Median throughput rose from 127,591 to 129,901 exchanges/s, and CPU time fell from 42.25 to 41.50 µs per exchange. Pipeline p99 and singleton throughput had no repeatable improvement. These are software PMD results.

[Paired DPDK lookahead runs](/home/ubuntu/zutcp-openonload.MMnO5R/lookahead-paired) · [Final lookahead confirmation](/home/ubuntu/zutcp-openonload.MMnO5R/final-lookahead/lookahead-paired)

A separate diagnostic module increments one RX-owned counter per nonempty dequeue and prints the histogram at stop. It counted six multiple-packet dequeues out of 22,012 at depth one and 999 out of 86,244 in the pipeline, covering 1,818 lookahead opportunities. The largest observed pipeline dequeue contained 15 packets.

[Dequeue histogram runs](/home/ubuntu/zutcp-openonload.MMnO5R/rx-histogram-pipeline)

## TX provider contract

Zpkt unit tests and the four configured DPDK integration drivers passed. The ring fixture forced zero, each interior prefix and full acceptance of a three-entry submission. It verified accepted slot identity, wire order, suffix resubmission and exact retirement counts. [Provider evidence](/home/ubuntu/zutcp-openonload.MMnO5R/tx-provider-dpdk.log)

The full private-network Zpkt run also passed AF_XDP suffix resubmission, DPDK out-of-order retirement and ordered delivery of a three-packet DPDK Rx burst.

[Private-network provider results](/home/ubuntu/zutcp-openonload.MMnO5R/provider-fixtures.log)

## Zutcp TX accounting

The deterministic provider accepted eight of ten originals with 63 device leases outstanding. The first poll observed 71, retired them in one call, and left two originals queued. Resubmission preserved wire order, sequence, payload bytes and TCP checksums. The same fixture exercised a one-byte peer window and blocked output when congestion allowance was seven bytes for an eight-byte original.

The final Zutcp suite passed 343 subtests across 23 drivers. The batch regression passed with software checksums and with hardware-offload seeds, including the scalar peer-window boundary. The ownership regression also passed under Valgrind Memcheck before the additional offload test was added.

[Zutcp unit results](/home/ubuntu/zutcp-openonload.MMnO5R/final-default-unit.log) · [Offload regression](/home/ubuntu/zutcp-openonload.MMnO5R/final-runtime-offload.log) · [Valgrind runtime results](/home/ubuntu/zutcp-openonload.MMnO5R/window-valgrind-verified.log)

## Managed FIX TX results

The managed FIX comparison kept the RX cache enabled and DPDK lookahead disabled across both arms. Each line is the median across three alternating pairs. Depth one used default pacing. The deep-pipeline runs disabled congestion control and pacing in both arms while retaining flow control. The kernel reference run reached 22,642 exchanges/s with a 42.93 µs median and 58.84 µs p99 at depth one on this private veth.

| Backend and shape | Exchanges/s scalar → batch enabled | RTT p50 µs | p99 µs | p99.9 µs | CPU µs/exchange |
| --- | ---: | ---: | ---: | ---: | ---: |
| DPDK, one connection, depth one | 10,590 → 10,723 | 75.28 → 75.04 | 148.34 → 146.42 | 166.85 → 161.42 | 97.00 → 98.00 |
| DPDK, four connections, depth 32 | 140,122 → 139,873 | 912.76 → 916.03 | 990.56 → 1,004.87 | 1,015.34 → 1,031.90 | 37.25 → 37.50 |
| AF_XDP, one connection, depth one | 18,283 → 18,250 | 54.20 → 54.23 | 73.99 → 73.84 | 82.40 → 80.58 | 99.00 → 99.00 |
| AF_XDP, four connections, depth 32 | 192,131 → 187,369 | 651.10 → 652.18 | 1,549.00 → 1,742.53 | 2,017.03 → 2,011.37 | 23.75 → 24.00 |

Separate uprobes counted 18,478 scalar PMD calls, all accepting one packet, and zero vector calls in an instrumented four-connection, depth-32 DPDK run. The current managed writer typically flushes each original as it becomes ready. An application pipeline alone rarely leaves multiple originals ready at the packetizer. TCP batching is available for further evaluation through `MxParams::txBatch` or `BENCH_TX_BATCH=1` in the managed benchmark and defaults to off.

[Paired TX runs](/home/ubuntu/zutcp-openonload.MMnO5R/tx-paired) · [DPDK submission probes](/home/ubuntu/zutcp-openonload.MMnO5R/dpdk-diagnostic.events) · [Kernel reference run](/home/ubuntu/zutcp-openonload.MMnO5R/final-managed-kernel)

The final managed binary completed kernel TCP, AF_XDP and DPDK runs with both benchmark settings. The kernel retained its own TCP policy, and the AF_XDP and DPDK configuration lines recorded the selected value.

[Final default runs](/home/ubuntu/zutcp-openonload.MMnO5R/managed-final-default) · [Final opt-in runs](/home/ubuntu/zutcp-openonload.MMnO5R/managed-final-enabled)

### Depth-one comparison with the November milestone

The November milestone used a 20,000 spin count and gave each AF_XDP sender a separate logical CPU from its Rx thread. The OpenOnload runs above used a 1,000 spin count and placed each sender on the same logical CPU as Rx. Restoring the milestone settings on the final binary reproduced the IPv4 depth-one advantage over kernel TCP.

| Managed FIX configuration | Exchanges/s | RTT p50 µs | RTT p99 µs |
| --- | ---: | ---: | ---: |
| Final Zutcp, OpenOnload settings | 22,873 | 40.86 | 66.67 |
| Final Zutcp, milestone settings | 36,710 | 26.41 | 43.60 |
| Kernel TCP, milestone settings | 23,441 | 41.77 | 56.87 |
| Pre-cache Zutcp, milestone settings | 37,214 | 25.88 | 41.83 |
| Final Zutcp, milestone settings with spin reduced to 1,000 | 22,570 | 42.52 | 63.74 |
| Final Zutcp, milestone settings with sender sharing the Rx CPU | 6,330 | 158.79 | 181.57 |

Each row is the median of three runs with one connection, 256 warmup and 2,000 measured exchanges. In the milestone setup the client and server sender threads run on CPUs 4 and 6, the SMT siblings of their Rx CPUs 0 and 2. With this placement and spin count, restoring native congestion control produced a 25.83 µs median, and disabling cold allocation tuning produced 25.34 µs. The controls identify the spin and sender placement combination as the main explanation for the reported depth-one gap. The 0.53 µs difference between the pre-cache snapshot and final binary was observed in separate run groups.

[November milestone](/home/ubuntu/src/z/zutcp/bench/MILESTONE.md) · [Depth-one recheck](/home/ubuntu/zutcp-openonload.MMnO5R/depth-one-recheck.H9zkra)

### Managed FIX rerun with the 4,096-poll default

The rerun completed 54 private-veth cases with three repetitions per row and 10,000 measured exchanges per connection after 1,000 warmups. Tx batching was off. Depth one used the default congestion policy. The depth-32 runs used four connections and disabled Zutcp congestion control and pacing, matching the earlier pipeline test. Kernel TCP retained its congestion policy.

The depth-one baseline set spin to 1,000 and shared each AF_XDP sender's logical CPU with Rx. The current default uses 4,096 polls for the scheduler and packet backend and placed the AF_XDP senders on CPUs 4 and 6 for Rx CPUs 0 and 2.

| Depth one | Backend | Exchanges/s, before → default | RTT p50 µs, before → default | RTT p99 µs, before → default |
| --- | --- | ---: | ---: | ---: |
| IPv4 | Kernel TCP | 22,916 → 22,962 | 42.60 → 42.56 | 58.72 → 58.08 |
| IPv4 | AF_XDP | 22,671 → 21,409 | 40.83 → 44.58 | 64.89 → 63.61 |
| IPv4 | DPDK `net_af_packet` | 10,687 → 37,888 | 76.03 → 24.58 | 151.42 → 96.94 |
| IPv6 | Kernel TCP | 23,157 → 23,050 | 42.07 → 42.19 | 57.51 → 57.70 |
| IPv6 | AF_XDP | 22,608 → 21,781 | 41.31 → 44.55 | 65.81 → 60.52 |
| IPv6 | DPDK `net_af_packet` | 10,662 → 38,552 | 76.07 → 24.29 | 150.39 → 96.28 |

DPDK gained 3.5–3.6× in depth-one throughput and used roughly the same combined process CPU time per exchange. Kernel TCP still had the lowest depth-one p99 in both families. AF_XDP's median worsened by 3.2–3.8 µs, with aggregate endpoint CPU time per exchange rising from about 84 to 142–143 µs. That time includes fixture startup, warmup and shutdown.

In a separate 12-run AF_XDP spin control, the senders stayed on CPUs 4 and 6 and congestion control stayed on. At 1,000 polls, IPv4 and IPv6 each reached about 22.2k exchanges/s with 43.1–43.2 µs median RTT. At 20,000 polls, they reached 38.1k and 38.5k exchanges/s with 25.22 µs median RTT and about 40.5 µs p99. Combined CPU time was 152 µs per exchange at 20,000 polls.

| Four connections, depth 32 | Backend | Exchanges/s | RTT p50 µs | RTT p99 µs |
| --- | --- | ---: | ---: | ---: |
| IPv4 | Kernel TCP | 137,543 | 931.99 | 1,093.39 |
| IPv4 | AF_XDP | 166,708 | 764.64 | 961.53 |
| IPv4 | DPDK `net_af_packet` | 122,667 | 1,043.64 | 1,119.48 |
| IPv6 | Kernel TCP | 139,062 | 920.14 | 1,172.35 |
| IPv6 | AF_XDP | 160,820 | 795.47 | 866.27 |
| IPv6 | DPDK `net_af_packet` | 127,222 | 1,002.55 | 1,081.89 |

[Raw rerun artifacts and build identities](/home/ubuntu/zfix-spin-rerun.uiDeDi) · [Computed medians](/home/ubuntu/zfix-spin-rerun.uiDeDi/summary.txt) · [AF_XDP spin control](/home/ubuntu/zfix-spin-rerun.uiDeDi/xdp-spin-summary.txt)

### Independent AF_XDP spin budgets at depth one

The scheduler stayed at 4,096 throughout all 32 managed FIX runs. Each row
shows medians from four runs per IP family, with 10,000 measured exchanges per
run, one connection, congestion control enabled and sender CPUs fixed at 4
and 6. The four settings occupied each run-order position once. Values in
each cell are IPv4 / IPv6.

| AF_XDP Rx / Tx polls | Exchanges/s | RTT p50 µs | RTT p99 µs | CPU µs/exchange |
| --- | ---: | ---: | ---: | ---: |
| 4,096 / 4,096 | 22,117 / 21,740 | 44.16 / 44.61 | 61.78 / 62.58 | 140.0 / 141.0 |
| 20,000 / 4,096 | 29,830 / 29,770 | 32.74 / 32.83 | 48.72 / 48.53 | 137.0 / 137.5 |
| 4,096 / 20,000 | 24,367 / 24,273 | 40.04 / 39.97 | 55.15 / 55.41 | 174.0 / 174.5 |
| 20,000 / 20,000 | 30,024 / 29,249 | 32.53 / 33.30 | 49.21 / 49.07 | 170.0 / 173.5 |

Raising Rx alone cut median latency by 26% and increased throughput 35–37%.
Raising Tx alone cut median latency by 9–10% and raised CPU time per exchange
about 24%. Once Rx was at 20,000, raising Tx added CPU cost with mixed
throughput and latency changes across the two families. CPU time sums the
two processes and includes startup, warmup and shutdown. The earlier
combined 20,000-poll test also raised the scheduler budget and had a lower
median RTT of 25.2 µs. Its scheduler contribution was outside this experiment.

[Raw independent-spin runs](/home/ubuntu/zfix-xdp-spin.XMuYm3) · [Computed medians](/home/ubuntu/zfix-xdp-spin.XMuYm3/summary.txt)

### Managed FIX DPDK ring pair

The DPDK benchmark now uses two `net_ring` ports in one process. The two
endpoints retain their own Rx and Tx CPUs, and a software wire copies frames
into the receiver's mbuf pool on CPU 4. Network namespaces and dummy interfaces
provide route and neighbor metadata. The DPDK results above remain measurements
of the previous `net_af_packet` fixture.

| DPDK ring shape | Family | Exchanges/s | RTT p50 µs | RTT p99 µs |
| --- | --- | ---: | ---: | ---: |
| One connection, depth one | IPv4 | 41,339 | 22.96 | 42.72 |
| One connection, depth one | IPv6 | 40,630 | 23.18 | 43.41 |
| Four connections, depth 32 | IPv4 | 152,515 | 829.90 | 893.63 |
| Four connections, depth 32 | IPv6 | 153,047 | 831.92 | 899.04 |

Values are medians of three runs per row with 10,000 measured exchanges per
connection. Depth one used Zutcp congestion control and pacing. Depth 32 used
the previous pipeline policy with both disabled. IPv4 depth-one p99 ranged from
40.59 to 112.19 µs, and IPv6 ranged from 43.40 to 108.50 µs.

[Ring benchmark runs](/home/ubuntu/zfix-ring.37Zrh2)

### Current kernel TCP, AF_XDP and DPDK comparison

All 36 runs completed exact managed FIX exchanges. The median of three runs
per case is shown below. Values are IPv4 / IPv6. Each connection measured
10,000 exchanges after 1,000 warmups. The scheduler used 4,096 polls,
AF_XDP used its current defaults of 16,384 Rx and 4,096 Tx polls, and TX
batching was off. Endpoint Rx and Tx affinities were the same across the
three backends. DPDK's software wire used CPU 4. AF_XDP's sender slots used
CPUs 4 and 6. The congestion policy matched the preceding ring experiment.

| Shape / backend | Exchanges/s | RTT p50 µs | RTT p99 µs | CPU µs/exchange |
| --- | ---: | ---: | ---: | ---: |
| Depth one, kernel TCP | 23,122 / 23,383 | 42.20 / 41.80 | 57.73 / 56.69 | 62.0 / 62.0 |
| Depth one, AF_XDP | 29,944 / 29,735 | 32.59 / 32.85 | 48.08 / 48.34 | 138.0 / 139.0 |
| Depth one, DPDK `net_ring` | 41,200 / 40,926 | 23.02 / 23.09 | 41.83 / 43.36 | 116.0 / 117.0 |
| Depth 32, kernel TCP | 138,295 / 136,355 | 926.12 / 939.50 | 1,065.16 / 1,194.48 | 31.75 / 32.25 |
| Depth 32, AF_XDP | 162,762 / 164,086 | 784.18 / 772.41 | 903.81 / 997.80 | 43.00 / 42.75 |
| Depth 32, DPDK `net_ring` | 150,181 / 153,041 | 840.25 / 833.98 | 1,075.96 / 908.16 | 42.25 / 41.25 |

Ring had the best depth-one throughput, median and p99. Its depth-one
p99.9 was 127–129 µs, compared with 54 µs for AF_XDP and 61–64 µs for
kernel TCP. AF_XDP had the highest depth-32 throughput, and kernel TCP
spent the least CPU per exchange at both depths. CPU covers the whole
process lifecycle including both endpoints and the DPDK wire worker.
The DPDK case uses the in-process software wire, while kernel TCP and
AF_XDP use private veth.

[Comparison artifacts](/home/ubuntu/zfix-ring-compare.A7ElI8) · [Computed medians](/home/ubuntu/zfix-ring-compare.A7ElI8/summary.txt)

## ACK and receive maintenance

The captured managed FIX replies had zero standalone server ACKs with the same acknowledgment number in the 100 µs leading into a data reply, both at depth one and at depth 32. In a separate instrumented pipeline run, 18,456 data-receive calls generated 73,845 echo-publication calls across the two endpoints. The release-path cycle sample attributed 0.30% of sampled userspace cycles to the two out-of-line echo-publication functions. The measured workload did not support changing ACK priority, receive credit, reassembly or recovery timers. Gap-specific node traversal and ready-to-submit scheduling latency were not measured separately.

[Wire ACK counts](/home/ubuntu/zutcp-openonload.MMnO5R/ack-counts.log) · [Maintenance counters](/home/ubuntu/zutcp-openonload.MMnO5R/maintenance-diagnostic.stat) · [Cycle sample](/home/ubuntu/zutcp-openonload.MMnO5R/maintenance-cycles.report)

## Integration

The five native Zutcp integration drivers passed all 89 subtests. Both Ztcp and Ztls application drivers passed over native and kernel transports, and the DPDK TCP fixture passed.

[Native fixtures](/home/ubuntu/zutcp-openonload.MMnO5R/transport-native-itest.log) · [Application fixtures](/home/ubuntu/zutcp-openonload.MMnO5R/transport-app-itest.log) · [DPDK fixture](/home/ubuntu/zutcp-openonload.MMnO5R/transport-dpdk-itest.log)

The scoped Zfix build, schema checks and unit suites passed, with 390 runtime subtests in the main suite.

[Zfix build](/home/ubuntu/zutcp-openonload.MMnO5R/zfix-build.log) · [Zfix test results](/home/ubuntu/zutcp-openonload.MMnO5R/zfix-unit.log)

The first isolated independent kernel sweep passed 35 of 36 cases. In the IPv6 native-client loss case, the kernel retransmitted its FIN 5,888 µs after the first copy. Zutcp then sent byte-identical ACKs 7,210 and 7,254 µs after the first FIN. The kernel emitted a bare RST at 7,270 µs with its sequence set to the duplicate's acknowledgment, matching the TCP response to an ACK after the connection has closed. The client received exactly 8,198 expected bytes, completed disconnect, and reported zero connection, pending and TX admissions. Both ACKs advertised a nonzero receive window, which identifies live Zutcp output because the closed-history responder advertises zero. The capture cannot identify the cause of the interval before the first ACK.

Three focused reruns and a second full sweep passed. The checker now accepts this terminal pattern in the native-client loss profile after validating the stream, FINs, acknowledgments, injected loss and owner drain. Offline replay accepts the original capture and rejects a reset with the wrong sequence, an earlier reset, a different final ACK, a missing retransmitted FIN, and an additional reset. All 36 cases passed again with the updated checker and retained their wire evidence.

[Interop sweep](/home/ubuntu/zutcp-openonload.MMnO5R/transport-interop-private.log) · [Capture replay](/home/ubuntu/zutcp-openonload.MMnO5R/interop-capture-replay/tcp-evidence.json) · [Retained wire evidence](/home/ubuntu/zutcp-openonload.MMnO5R/interop-after-validator) · [Final test suite](/home/ubuntu/zutcp-openonload.MMnO5R/transport-interop-final.log) · [RFC 9293 reset generation](https://www.rfc-editor.org/rfc/rfc9293.html#section-3.5.2)

## Hardware gate

The visible ENA VF is `1d0f:ec20`, bound to the host kernel `ena` driver. The configured DPDK version is 25.11.3. ENA's native PMD has a negotiated Low Latency Queue feature. The veth benchmarks exercise `net_af_packet`, and the ring tests exercise `net_ring`. Physical-wire measurements and a supported early-RX visibility primitive remain pending. [DPDK ENA PMD](https://doc.dpdk.org/guides-25.11/nics/ena.html)
