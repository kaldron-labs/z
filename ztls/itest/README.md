# Vault integration test

`ztlsvaultdbustest` starts an isolated session bus using the in-tree
`zdbus/util/zdbusbus` fixture, then serves Secret Service calls with
`ZdbusServer`. On Linux, select `-DZ_INTEGRATION_MODULES=ztls`, build
`ztls-integration-tests`, and run the `ztls-integration` CTest label.
The test uses an isolated keyring.

`ztlstxpackettest` establishes a TLS client/server pair over kernel TCP. Separate
small TxTCP allocators split a full 16 KiB record across packet buffers while
TxTLS retains complete plaintext records. The pair checks payload integrity in
both directions, KeyUpdate, once-per-record protection, per-packet completion,
and zero kernel headroom. A syscall fixture applies seven-byte partial writes
and EAGAIN. The test explicitly triggers the retry because the synthetic error
leaves kernel writability unchanged. The retained ciphertext must resume
without duplicate TLS/application bytes. A two-buffer queue limit rejects output after a
ciphertext prefix and verifies failure callbacks for rejected and abandoned
packets before terminal teardown.
Every reservation position for a full record is failed in turn after
establishment, checking unchanged retained plaintext, no protected/published
application record, origin disconnection and final retirement of all packet
references. A synchronous Tx-owner stream also fails its final flush, checks
failed(), and dispatches disconnect before any protection/publication. A finite custom pool also permits handshake output but fails the
maximum-record capacity probe, verifying that application connected() is never
published and the session terminates. Failing the first ClientHello record's
reservation separately verifies terminal handshake teardown without publishing
any failed-record bytes. Run the `ztlstxpackettest` CTest case to focus on Tx.
`ztls/test/ZtlsTxPacketTest` separately exercises fixed fake-provider headroom
and tail sentinels, all reservation failure positions, payload caps and retirement
of unpublished reservations after publication fails.

The kernel pair also runs with duplicate TCP delivery in an isolated network
namespace. This keeps host interfaces unchanged:

```sh
sudo unshare --net -- sh -c 'ip link set lo up && tc qdisc add dev lo root netem duplicate 100% && build/gcc-release/bin/ztlstxpackettest'
```

Capture that namespace's loopback traffic with tcpdump to verify identical
ciphertext payload ranges recur at their original TCP sequence positions. The
pair still requires exact plaintext, one protection per application record and
normal reference retirement. This exercises TCP duplicate suppression; it does
not claim AF_XDP or NIC zero-copy operation.

`ztlsrxpackettest` uses a kernel TCP pair with deliberately small, unequal
Rx capacities and small TxTCP packet spans. It sends application frames
spanning multiple full authenticated TLS records in both directions and exercises
KeyUpdate. Runs with mux Rx equal to and different from TLS Rx verify RxTLS
allocator identities, fixed input capacity, payload integrity, retained plaintext
lifetime and exactly-once input release after owner drain. An fd-backed signer
deterministically suspends the real certificate-signature callback, checks
resume on both owner arrangements, then closes a suspended connection and
restarts the hubs for a successful reconnect. Input and async-job counts must
balance after final drain. Run the `ztlsrxpackettest` CTest case to focus on Rx.
The same fixture completes an unbound client and server handshake, replies
under TLS before binding, consumes a fragmented identity and hands its unread
suffix to the selected link. The connection moves A to B to A while preserving
application records. Separate cases queue bind and finish in both orders and
exercise both cancellation and hub stop while a dial remains unbound after
its handshake. An ALPN policy refusal keeps the incumbent socket live and
verifies protected output on it after refusing the incoming connection.
Authentication gating and the absence of ciphertext
gathering are established separately by the isolated sink/parser tests.
