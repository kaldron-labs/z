# Zutcp performance comparison close-out

Scope revised by the user on 2026-11-16: delete the expanded pilot/archive work,
reproduce the existing performance comparison, report the gain and close out.

Compare kernel/kernel and Zutcp/Zutcp using the existing uninstrumented optimized
Clang application and direct private veth fixture. Use the published milestone
settings: plain FIX order exchanges; IPv4 and IPv6; one connection/pipeline1 and
128 connections/pipeline32; 256 warmup and 2000 measured exchanges per connection.
Keep the same CPUs, spin 20000, LL0, 65536-byte scheduler queues, reserve 4096,
ACK hold 25000us and allocation tuning. Native congestion control remains disabled;
kernel congestion control remains enabled, as in the original comparison.

Run two small matched repetitions, reversing backend order in the second.
Report completed exchanges/second, median, p99, p99.9 and p99.99 RTT and native/kernel
ratios. Preserve all outcomes; do not retry to obtain favorable results. Verify
exact delivery, backend/settings and clean drain. Retain aggregate results only;
no packet capture, traffic tracing or raw sample archive. Compute RTT summaries
in memory after measured work using the benchmark's existing samples.

Reuse current production binaries and correctness evidence. No new transport
optimization, broad workload/load-grid campaign, ten-group pilot, holdout,
archive/restore or compression work is required. Completion is the reproduced
comparison, an accurate concise results report and updated close-out status.

Completed 2026-11-16: all 16 runs passed, covering 2,064,000 measured replies.
The [reproduction report](../../../zutcp/bench/MILESTONE.md#reproduction-and-close-out--2026-11-16)
and [complete aggregate results](../../../zutcp/bench/results/2026-11-16-reproduction.json)
record the measured gains. No remaining work under this scope.
