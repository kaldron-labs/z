# Context consolidation

The [implementation plan](plan.md) follows
[receive context storage](../022_rx_context_storage/index.md),
[final sends](../030_final_buffer_fin/index.md) and
[raw IP](../036_raw_ip/index.md). The baseline was the working tree at
`9b89c7d7c`, including the pending TCP receive addresses and epoll changes.

## Contract

[ZiRxContext and ZiTxContext](../../../zi/src/ZiIOContext.hh) each expose
`src` and `dst`. [ZiConnection](../../../zi/src/ZiMultiplex.cc) initializes
both TCP pairs once. Epoll resolves a wildcard listener's accepted local
address before invoking the factory. TCP rearm leaves both addresses intact.

UDP and raw Rx report the delivered packet. Tx `src` is the configured
local endpoint, possibly wildcard or absent. An explicit `dst` applies
to one send. The next queued datagram starts without an override or traffic
class. The [connection defaults](../../../zi/src/ZiMultiplex.hh) stay stable
while Rx and Tx run concurrently. See the [I/O contract](../../../docs/io.md).

Migrate Tx `addr` to `dst` and read the derived family through `ipType()`.
Rebuild callers and providers together. The old field names and aggregate
layout have no compatibility layer.

## Linux x86-64 layout

The Clang debug records in `build/mq` show the following sizes and offsets
in bytes. Each member list is ordered by decreasing size. The
[context tests](../../../zi/test/ZiIOContextTest.cc) check both declaration
order and adjacent member sizes.

| Object | Before | After | Offset in connection |
| --- | ---: | ---: | ---: |
| ZiCxnInfo | 192 | 176 | 32 |
| ZiRxContext | 120 | 120 | 256 |
| ZiTxContext | 80 | 112 | 384 |
| ZiConnection | 512 | 512 | 0 |

The new connection information has 11 bytes of tail padding. Both contexts
have five each. The independent Rx and Tx groups still start on 64-byte
boundaries. The additional Tx address uses the former 32 bytes of trailing
space after the sync callback. The full connection still spans eight lines.

## Verification

- Built Zi incrementally in `build/mq`. The unit suite passed after the
  factory migration. Zi unit and integration tests passed after the context
  migration.
- Ran the [isolated raw fixture](../../../zi/itest/README.md) with
  `ZI_RAW_IP_TEST=exchange` and the unprivileged permission case. In both
  IPv4 and IPv6 the fixture held Tx across a unicast receive and checked
  the outgoing multicast destination. It repeated the exchange with the
  directions reversed and checked the default loopback destination.
- The Zmq and Zmq PGM unit suites and both epoll exchanges with OpenPGM
  passed. The concurrent build-system migration renamed the integration
  role to `itest`. The equivalent targets now use `zi-itest-tests` and
  `zmq_pgm-itest-tests`.
- IOCP source migration is included. IOCP verification is excluded.
- In `build/mq-provider`, both `pgmnet.sh --afp` and the additional
  `--native` variant passed against the independent peer.
- In `build/clang-network-audit`, Zutcp, Ztcp and Zhttp unit suites passed.
  The Zutcp veth driver passed all eight cases with `ZPKT_RUN_FIXTURE=1`
  and `ZUTCP_TEST_RAW_AFP=1` across IPv4 and IPv6. These covered UDP,
  mixed TCP and UDP, raw and AF_PACKET raw.
- Zquic socket tests and `zquicnativeudpqueuetest` passed. The Zquic unit
  suite failed only in `ZquicLogTest::testQLogTypedSecEvents`. Checks 30
  and 31 for zero-RTT logging failed identically in the prior
  `build/clang-debug/bin/ZquicLogTest` and the rebuilt executable. This
  matches the [phase 036 observation](../036_raw_ip/index.md).
- Built Zi examples and Zdb. Syntax-checked the FIX and MCP callers.
  Compiled and ran the context test against the installed Zi SDK and
  the packaged TCP, TLS, QUIC and D-Bus tests against installed headers
  and libraries. Valgrind reported zero errors and zero definitely lost
  bytes for `ZiIOContextTest` and `ZiTxTest`.
- Searched tracked source for former field accesses and checked the
  affected diff with `git diff --check`. The broad `scripts/zverify` run
  remains nonzero on existing findings in unchanged code, including
  alignment and base order. No new rule failures were identified in the
  changed lines. Local logs are in `build/mq/context`.
