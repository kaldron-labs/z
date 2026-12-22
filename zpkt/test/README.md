# Zpkt isolated tests

Configure the `packet` bundle and select any optional backends for the run.
Use `make -C zpkt/test test` from the repository root, or select
`-DZ_TEST_MODULES=zpkt`, build `zpkt-unit-tests`, and run the
`zpkt-unit` CTest label. The build graph includes the common library and the
enabled backends. Follow the [repository rebuild guide](../../docs/rebuilding.md).
These TAP programs need no network privileges.

* `ZpktRingTest`: queried layouts, capacity, descriptor/cursor wrap, exact and partial reservations,
  cancellation and release/acquire publication between concurrent kernel peers.
* `ZpktPoolTest`: intrusive configuration, count/size layout, independent
  reserves, exhaustion, advanced pointer return, retained mapping lifetime,
  malformed configuration, direct Zi metadata allocation/return over native slots,
  cache-line sizing with and without private Tx metadata, and contended payload-overlay recycling.
* `ZpktAfpPoolTest`: cache-line geometry, logical extents, transactional allocation
  and rollback, and caller/submission leases with off-owner returns.
* `ZpktAfpInstanceTest`: runs production socket admission and lifecycle with
  injected syscall results. Covers burst delivery, VLAN auxdata, wake/stop,
  qdisc policy, Tx pressure and telemetry without raw-socket privileges.
* `ZpktOffloadTest`: bounded TCP header classification, VLAN/IP/TCP options,
  padding, malformed input, unaligned metadata placement, generic-netlink scalar
  reply parsing and private arena-prefix geometry including full-page fallback.
* `ZpktInstanceTest`: direct private pool geometry and unbacked allocation
  refusal, without opening a Linux interface.
* `ZpktEnvTest`: actual module loading, missing module/symbol, null/throwing factory
  and construction failure, successful module residency, owned Cf lifetime,
  query substitution surviving init, metadata forwarding, early loopback capability
  and structured rejection without host lookup, query-error isolation,
  name-keyed idempotence while stopped/running, conflicting multiplexer, failed
  creation without caching, child retirement/recreation, tree reference ownership,
  idempotent finalization and last-reference Plugin destruction. It checks
  original loader/factory event context and multiple retained children, including
  an injected child finalization failure, retry, cache/reference retention and
  child-before-Plugin finalization order. Nested missing-required and malformed
  numeric fields, including a valid map node preceding an invalid node, exercise
  scoped map-construction rollback and successful initialization after failure.
* `ZpktClassifierTest`: unconditional XSK redirect instruction emission,
  and guarded attachment preconditions.

Ring publication tests intentionally run producer/consumer service loops to
exercise their memory ordering. They join both owners before examining results.
Actual sockets and packet exchange belong to [itest](../itest/README.md).
`ZpktEnvTest` links common Zpkt only and supplies a static synthetic query function;
it needs no kernel interfaces. The test-only normal, null-result, throwing-entry,
construction-failure and missing-symbol modules are not installed. Backend-private
pool/ring/offload tests include private headers and link their one backend directly.
`ZpktTestCf.hh` builds owned ZfCf trees shared with native fixtures.

For a native module loading smoke test, set `ZPKT_NATIVE_MODULE` to its explicit
shared-library path and run `ZpktEnvTest` through `zprove`. This mode runs only
module initialization, finalization and last-reference release through common
Env, with an empty interface map. Set `ZPKT_NATIVE_DPDK=1` for DPDK; it supplies
regular-memory, no-PCI, no-shared-configuration EAL options. Give that run a
private `RUNTIME_DIRECTORY` and remove its empty runtime directories afterward.
The executable links common Zpkt only, so the same mode checks staged installed
modules and each backend in a directory without the other backend's file.

Run a selected binary from the configured build under Memcheck.

```
valgrind --error-exitcode=99 --leak-check=full \
  --errors-for-leak-kinds=definite,indirect build/packet/bin/ZpktPoolTest
```

## DPDK

The build adds two TAP programs when DPDK is enabled. Use DPDK 25.11 or newer
with the stock `net_ring` driver installed. Run them as an unprivileged user
with regular memory and software ports.

* `ZpktDpdkInstanceTest` runs EAL option cases in fresh processes. It checks
  automatic and explicit lcore affinity, named and raw arguments, native errors
  and one process-wide initialization attempt. It covers native success followed
  by a later initialization error and cleanup. Empty, overlong and embedded-NUL
  configured ports are rejected before EAL consumes its one process-wide attempt;
  a valid empty-interface Plugin can still initialize in the same fresh child.
  Device lifecycle assertions live in privileged `../itest/zpktniftest`,
  which opens DPDK ports through Env.
* `ZpktDpdkPoolTest` checks direct mbuf identity, offset lookup, cache-line pool
  geometry, exhaustion, independent leases, retransmission and rollback.

After a DPDK-enabled build, run both programs from the repository root.

```sh
zprove -- build/packet/bin/ZpktDpdkInstanceTest build/packet/bin/ZpktDpdkPoolTest
```

## Mellanox software loopback

With an mlx enabled build, `ZpktMlxTest` loads the mlx module through common
Zpkt and opens the configured `_loop` interface. Run it as an unprivileged user
with `zprove -- build/packet/bin/ZpktMlxTest`. It requires the mlx userspace libraries and
uses a software queue for packet delivery. The suite covers exact frame bytes,
accepted-prefix backpressure, off-owner Rx replenishment, idle Tx completion,
pool backing across restart, and removal of the finalized Nif from Env.
It also checks RDMA netlink port matching and uses a simulated provider to
exercise registration rollback, raw QP attributes, partial Rx posting, a
single verbs commit for a Tx burst, rollback on failed commit, and safe
retention when QP teardown fails. A loopback wake check verifies that the
next Rx turn resumes the pulled suffix.

## Solarflare software and ef_vi tests

Select `pkt_sf` and run `zprove -- build/packet/bin/ZpktSfTest`.
The Env loopback cases use ordinary memory and need no Solarflare port or
device permissions. Provider injection covers the physical pool transaction,
page boundaries, posting groups, one push for a partially accepted DMA burst,
bundled completions, reference release, and CTPIO refusal and teardown. The
loopback cases check that a callback wake preserves the remainder of a burst.

The packet integration suites check `TxRaw` pool geometry beside TCP and UDP
pools and verify independent caller and device retirement. The instrumented
AF_XDP fixture also sends TCP-formatted bytes from a raw slot and checks
that its descriptor carries no transport checksum request.
