# dpdk ring loopback


## Sessions

- **2026-11-16 19:01:36** — Yes—use a software poll-mode driver (PMD). No physical NIC, VFIO binding, or IOMMU is needed. For a simple TX → RX loopback, use `net_ring`. It exposes an in-memory ring through the normal DPDK Ethernet APIs. DPDK documents this specifically for testing without Ethernet hardware. Ring PMD documentation Assuming `dpdk-testpmd` and the ring driver are installed: ```bash Replace 0-1 with two CPUs available to your process.
