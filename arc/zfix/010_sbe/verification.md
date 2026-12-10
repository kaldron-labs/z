# Managed FIXP recovery and independent exchange

The native TCP and TLS recovery suites cover both endpoint roles.
They seed report history through 70, request 71–72, accept a partial
batch containing 71, and request the remaining 72. Live 73 waits behind
72 while admission is paused. The reconnect case checks the original
sequence, backing pointer, and binding identity at resumed admission and
continues through 74. The suites also check duplicate suppression,
Idempotent `NotApplied`, sequencing after `Applied`, and unavailable
history. Serving replay after local completion uses the original
payload bytes. [Transport fixture](../../../zfix/itest/README.md#fixp-tcp-and-tls)

Dedicated mixed-flow cases run the native initiator and acceptor over both
transports. The same UUID reconnects with order 20 and report 72 missing.
The new binding recovers 72 and the held report 73 arrives once with its
original identity. `NotApplied(20)` reaches the application, which retries
as a fresh order at 22. The initiator fixture also injects a failed completion
for a retained old socket buffer after the successor establishes.

The native codec and generated Aeron Java bindings exchanged the
quote and nested-book fixtures in both directions and byte orders.
Each encoder produced the same bytes. The nested fixture carries
embedded zero and high octets in opaque data. The decoded quote's borrowed
venue observes a write into the original bytes, and its owning symbol
survives that buffer's reuse.
[Schemas, pins, and wire hashes](../../../zfix/interop/sbe/README.md#independent-aeron-codec-exchange)

The fix2 peer uses commit `7edb44b50133299038a6a53eb8c8ecf8bb447f7c` as
recorded in the fixture lock. Both roles use standard inclusive SOFH
with encoding identifier `eb50`, FIXP schema 2748, and a fixed
application marker in schema 100, template 1. The client negotiates
Idempotent delivery and the server negotiates Recoverable delivery.
[Pinned peer revisions](../../../zfix/interop/sbe/peers.lock)

| Native role | Plain exchange | Recovery exchange |
|---|---|---|
| Client | Delivered 1–3 once and finalized. | Requested 2–3, matched the correlated batch and original wire bytes, delivered 1–3 once, and finalized. |
| Server | Echoed 1–3 once and finalized. | Served the independent request for 2–3 after FinishedSending. The peer verified both original wire images, reported zero duplicates, and finalized. |

The unmodified fix2 process and native fixture passed all four cases
in 20 consecutive direct runs. The relay withholds complete frames
and checks the range and echoed timestamp. It leaves the underlying
bytes unchanged. [Reproduction commands](../../../zfix/interop/sbe/README.md#independent-fixp-sessions)

The initial Silverflash Idempotent candidate exchanged markers in both
roles. Its Recoverable acceptor failed during establishment. The
independent managed recovery gate uses fix2.
[Early qualification results](peer_qualification.md)

## Lifetime and ownership

The managed TCP test keeps deferred work and the borrowed context from
the first binding while the same application-owned link establishes a
successor and delivers two more requests. Releasing the old work returns
the retained-byte charge and lets its own stop notification finish.
The successor remains usable until its separate teardown.

Valgrind Memcheck passed `ZfixFIXPLinkTest`, `zfix-fixp-tcp`, and
`zfix-fixp-tls` with zero memory errors and zero definite, indirect,
or possible leaks. The configured build has `Z_ASAN=OFF`.

## Configured regression

The broad Linux Clang debug run passed all 168 selected tests. Its
labels cover Zfix unit, integration and interoperability cases and the
TCP, TLS and QUIC unit suites. The confirmed QuickFIX fault test takes
about 144 seconds, so the complete run allowed a 360-second timeout.
The final TLS readiness and mixed-flow changes passed another 125
tests across TLS and Zfix unit and integration suites, including the
retained-context and reconnect cases.

The final FIX interoperability rerun passed all 19 entries, including
eight staging checks, the classic QuickFIX matrix, Aeron codec exchange,
and the fix2 session exchange. The downstream rebuild passed all 86
configured QUIC, HTTP, gRPC, JSON-RPC, and MCP checks.

The repository verifier found no findings on changed source lines or in
new source files. Its 46 findings point to unchanged lines in the selected
files and their dependencies. The archive and documentation checks passed.
