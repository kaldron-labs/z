# Goldfish Annotated Review Report

Status: resolved

**Target:** [AFP implementation plan](../zpkt_afp.md), full file. The [Stage 9 readiness report](implementation_readiness_report.md) records the original findings and reviewer traceability. The decisions below reflect the interactive breakdown and supersede the initial proposals.

**Resolution:** 11 accepted and applied, 0 contested, 0 escalated, 0 declined, 0 unaddressed. Resolution applies to the plan. Implementation, runtime verification and benchmarking are future work.

## Applied decisions

| Finding | Severity | Accepted decision | Updated section |
| --- | --- | --- | --- |
| B1 | Blocker | **Bound wake latency and finish the dequeued batch.** Cap the dequeue at the smaller of the backend burst limit and `rxQuantum`. Finish it on an ordinary wake and return before a second dequeue. A stop gates further callbacks and releases the suffix. | [Start and receive](../zpkt_afp.md#start-and-receive) |
| B2 | Blocker | **Isolate host TCP in the test namespaces.** Add test-flow-specific host input suppression for both endpoints and address families. Check rule counters, peer captures, checksums and payload. | [Verification](../zpkt_afp.md#verification) |
| M1 | Major | **Preserve the existing small control allocator.** Honor the existing dedicated, sub-MTU control allocation. Check physical backing stride and exact-fit sends as a regression. Define the slot extent, interior offsets, frame bounds and reserve overlap. | [Provision pools and completion storage](../zpkt_afp.md#provision-pools-and-completion-storage) |
| M2 | Major | **Restore stripped VLAN tags from auxdata.** Honor TCI and TPID validity independently. Insert the outer tag within capacity and verify exact bytes at the boundaries. | [Start and receive](../zpkt_afp.md#start-and-receive) |
| M3 | Major | **Drain notification writers at stop.** Close writer admission, quiesce Rx, await admitted writers asynchronously, drain and close the eventfd, then complete stop. Restart gets a fresh descriptor. Caller-held buffers can survive stop. | [Stop and restart](../zpkt_afp.md#stop-and-restart) |
| M4 | Major | **Distinguish frame refusal, run failure and asynchronous stop.** Keep partial-send checks in Tx admission tests. Cover failed activation and successful retry, fatal failure with accepted Tx and concurrent stop, and asynchronous stop inside a callback. | [Verification](../zpkt_afp.md#verification) |
| M5 | Major | **Name files and buildable checkpoints.** Build and test pools first, then the complete Nif and plugin, then the wire and transport fixtures, then deployment and benchmarking. | [Delivery order](../zpkt_afp.md#delivery-order) |
| M6 | Major | **Use best-effort queue telemetry.** Give sampled fields defined meanings and smoke-test safe reads under traffic. Exact retirement and recycling remain properties of the ownership path. | [Queue telemetry](../zpkt_afp.md#queue-telemetry) |
| M7 | Major | **Benchmark each backend on its optimal supported path.** Match hardware, wire workload, MTU, link and CPU budget. Use batched AFP, native zero-copy XDP where supported, and the NIC’s native DPDK PMD. Record actual settings and keep software measurements separate. | [Benchmark the native paths](../zpkt_afp.md#benchmark-the-native-paths) |
| N1 | Nit | **Describe future tests as planned work.** Introduce the test cases as implementation tasks. | [Verification](../zpkt_afp.md#verification) |
| N2 | Nit | **Specify units and measurement intervals.** Record post-warmup client p50/p99 latency and requests per second, endpoint whole-process CPU seconds, assigned cores and the source and interval for best-effort drop telemetry. | [Benchmark the native paths](../zpkt_afp.md#benchmark-the-native-paths) |
