# packet backend comparison


## Sessions

- [2026-11-12 20-41-40](../../../transcripts/rollout-2026-11-12T20-41-40-01a1d17e-a532-7722-bd70-6f12238406e3.jsonl) — Identify AF_XDP and DPDK equivalents. For raw packet I/O with kernel bypass, the closest equivalents are Mellanox raw Ethernet verbs and Solarflare `ef_vi`. | Purpose | NVIDIA / Mellanox | AMD / Solarflare | |---|---|---| | Direct userspace Ethernet packet I/O, comparable in role to AF_XDP / DPDK | `libibverbs` raw packet queues (`IBV_QPT_RAW_PACKET`), with `mlx5` extensions for more direct hardware access | `ef_vi`, providing direct NIC queues, packet buffers, filtering, and completion events | | Accelerate existing TCP/UDP socket applications | VMA and XLIO | Onload / OpenOnload | | Explicit low-latency userspace TCP/UDP API | XLIO Ultra API |…
