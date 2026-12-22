# Zi adoption checks for C library imports

For I/O, follow [Z's ownership rules](../../../docs/io.md). Migrate one
complete path at a time, including retry and recovery.

## Provider and setup

- Choose `ZiRx` and `ZiTx` where their framing and queues fit, or direct
  `ZiMultiplex` callbacks where the module already owns those decisions.
  Trace actual operations through the workload's selected provider. Watching
  a private socket for readiness leaves the library in control of I/O.
- If a required capability is missing, map affected providers, define the
  common contract and unsupported behavior, and isolate shared framework
  work as a verified prerequisite of the affected cutover. Avoid silent
  fallback to a private path.
- Trace setup as well as traffic. Replace private network databases,
  parsers, address wrappers and index conversions with `ZiIP`,
  `ZiSockAddr`, `ZiIf`, `ZiMReq` and Zi resolution as applicable.
  Put missing common operations in Zi, migrate affected sibling users
  and check supported platforms. Keep wire encoding in the protocol.
  Select devices and literals before DNS. Test defaults, names, CIDR,
  IPv6 zones and family mismatches without unintended fallback. Document
  changes to supported selectors.

## Storage and retention

- Register allocators on the workload multiplexer before use. Keep the
  registrations and accessors on the owning hub. Trace each
  `ZiIOBuf` and range through construction, handoff, partial progress,
  retry, retention and final release. Budget headroom and tailroom.
  Separate provider retirement, logical completion and consumer release.
  If a retry changes bytes still in use, protect the original backing and
  account for any separate storage.
- Check for a second packet object around Zi backing. Retire private
  allocators, reference counts, parallel cursors and slot wrappers.
  Store domain metadata directly in windows, with buffer references
  and range snapshots for retained bytes. Leave gaps metadata-only.
  Delete branches that override provider headroom based on buffer
  registration. Trace gaps, parity, control and repair separately.
  Test retention across slot reuse,
  including completion after eviction, and check which pools allocated.

## Concurrency and shutdown

- Assign mutable state to its Rx or Tx shard. Post operations to the
  owner and transfer references. Seal admission, cancel absolute-deadline
  timers on their owners, drain callbacks and resolve pending operations
  before releasing state. Cover partial startup and retained buffers that
  outlive the module.
- Revisit every lock, counter and timer after assigning owners. Keep
  deadline policy in the module and wakeups on `ZmScheduler`. Post
  completion timestamps to the deadline owner. Remove locks on
  owner-only state. Use atomics for independently shared counters and
  sequence boundaries. Put locks with the state whose updates must be
  indivisible, e.g. eviction and repair unlink. Retain backing across
  unlocked sends, recheck slot identity on completion and test eviction
  during submission and retry after failure. Measure object layout
  before and after inlining state or changing cache-line placement.
