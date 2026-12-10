# TLS connection ownership and link binding

The [implementation plan](plan.md) moves the native TLS driver and its pending work onto the connection and supports link selection after handshake. It shares the [TCP binding contract and migration gate](../../ztcp/000_refactor/plan.md) and precedes [SBE and FIXP](../../zfix/010_sbe/index.md).

[Stage 9 implementation readiness findings](../../zfix/010_sbe/sequence_review/implementation_readiness_report.md#2-tls)

## Implementation

The native `LinkCxn` owns the TLS driver, transport queues, plaintext receive
stream, handshake readiness, signing watch and binding generation. The hub
owns pending and retiring sockets. Each logical link owns its current
connection, and the connection borrows the link on application Rx. A stream
writer captures its physical connection and binding generation. The send queue
retains the origin through admitted packet completion, including failure during
abrupt replacement. [Native driver](../../../ztls/src/Ztls.hh)

The native client can dial and cancel a pending TLS connection. The server can
accept without a preselected link. Application Rx can inspect plaintext,
send an encrypted reply and bind the connection after admission. The
application Tx order of a bind and a final send decides whether the bind
commits or the existing connection finishes. [TLS API and ownership](../../../ztls/README.md)

## Verification

- The kernel receive fixture passed pending client and server startup,
  fragmented identity with a coalesced suffix, a protected prebind reply,
  same-link binding, A → B → A, and both finish orders with an occupied
  destination. It also passed cancellation after a pending client handshake
  and async signer retirement. The finish-first case exchanged a protected
  byte on the incumbent after the bind was refused. The bind-first case
  observed the incumbent close and continued protected output on the moved
  connection. A separate ALPN policy rejection kept the incumbent usable
  while refusing an incompatible TLS connection. The exact final native
  receive fixture passed all sixteen cases, including queued retry retirement,
  foreign constructor-link rejection without callbacks, and physical and pending
  connection counts during admission and after hub stop. The stop test holds
  the Tx-key installation job, waits for shutdown to queue its close, and
  verifies that releasing the job does not publish pending readiness. The
  signer replacement test establishes a successor while the incumbent's
  OpenSSL signature is suspended, releases the old readiness events, and
  verifies one job retirement and a protected payload exchange on the
  successor. [Native integration fixture](../../../ztls/itest/ztlsrxpackettest.cc)
- The native Tx packet fixture passed short writes, queue overflow and
  reservation failures. The provider stub passed partial ingress, reconnect
  and stale-generation checks. [Tx fixture](../../../ztls/itest/ztlstxpackettest.cc) ·
  [Provider stub](../../../ztls/test/ZtlsRxStubTest.cc)
- The classic FIX kernel TLS transport fixture passed all ten cases, including
  delayed retirement, replacement and rejection of an old writer.
  The AF_XDP variant passed all eight configured cases including stale
  completion delivery. [FIX transport fixture](../../../zfix/itest/transport_test.cc)
- The configured TLS and D-Bus run passed 21 TLS unit tests, three TLS
  integration tests, the GNOME Keyring and D-Bus interoperability tests, and
  their staging checks.
- A two-connection loopback with the native examples negotiated TLS 1.3 and
  HTTP/1.1 ALPN, resumed on the second connection, and left early data
  disabled. [Client example](../../../ztls/example/ztlsclient.cc) ·
  [Server example](../../../ztls/example/ztlsserver.cc)
- Focused Valgrind Memcheck passed six cases covering both occupied-destination
  finish orders, ALPN refusal, pending client cancellation, hub stop with an
  unbound socket, and retry fencing. A later Memcheck run passed all sixteen
  receive cases, including stop during Tx-key installation and replacement
  during signing. Both runs reported zero memory errors and zero definite,
  indirect or possible leaks with uninitialized-value errors disabled.

The dependent closure and release gate are shared with the
[TCP refactor](../../ztcp/000_refactor/plan.md#dependent-migration-and-joint-release-gate).
