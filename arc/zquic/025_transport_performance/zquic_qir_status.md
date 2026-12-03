# zquic QIR conformance report

2026-11-23. The repaired release image completed the 176-cell matrix with
**143 succeeded, 21 unsupported, and 12 failed**. Both ngtcp2 directions
passed every exercised QUIC v1 case. The matrix records 42 successes across
those directions and two unsupported `v2` cells. The results preserve the
runner's verdict for every cell. [Raw matrix and artifacts](/home/ubuntu/zquic-qir-conformance/repaired-matrix/report.md)

## Repairs and verification

- Duplicate `RETIRE_CONNECTION_ID` frames for previously issued sequences
  are accepted after the storage slot is reused. In the original quic-go
  loss trace, the second retirement of sequence 0 preceded missing STREAM
  bytes in the same packet. The API regression covers slot reuse and the
  existing upper bound on issued sequences.
  [CID packet trace and regression](/home/ubuntu/zquic-qir-conformance/diagnosis.md)
- When PTO leaves space for a companion probe, `zquic` tries retained
  Initial or Handshake CRYPTO before PING. Initial packets in flight use
  the dedicated Initial secret for eligibility. The implementation uses
  the existing amplification checks and the two-datagram probe budget.
  A deterministic loopback drops the first coalesced flight and verifies
  that the first companion carries data. Five focused quic-go loss flows
  show the repaired pair reaching the client after the original flight
  disappears. Both server-side focused fault cells passed.
  [Focused fault results](/home/ubuntu/zquic-qir-conformance/focused-quicgo-pto/report.md) ·
  [RFC 9002 §6.2.4](https://www.rfc-editor.org/rfc/rfc9002.html#section-6.2.4)
- The key-update qlog event now captures the typed reason by value. The
  debug API fixture supplies its synthetic binding and wakes on migration
  completion or failure. The debug stream fixture supplies the candidate
  local address for probe accounting. These repairs were verified in the
  complete sanitizer suite and the sanitized QIR endpoint tests.
  [Sanitizer suite](/home/ubuntu/zquic-qir-conformance/sanitizer-suite-repaired.log) ·
  [Sanitized endpoint tests](/home/ubuntu/zquic-qir-conformance/sanitizer-qir-test.log)

Retry retains packet numbers across the Retry exchange and accepts the short
source CIDs seen with quic-go. Dual-stack UDP marks IPv4 packets and receives
their ECN metadata. The full matrix also exercises ChaCha20, key update,
HTTP/3, preferred-address migration, resumption, and 0-RTT.
All 16 resumption and 0-RTT cells passed. [Full matrix](/home/ubuntu/zquic-qir-conformance/repaired-matrix/report.md) ·
[Focused Retry run](/home/ubuntu/zquic-qir-gaps-20261123/qir-quicgo-retry-e/report.md)

## Results by pairing

| Server | Client | Succeeded | Unsupported | Failed | Failed cases |
|---|---|---:|---:|---:|---|
| zquic | ngtcp2 | 21 | 1 | 0 | |
| ngtcp2 | zquic | 21 | 1 | 0 | |
| zquic | quiche | 16 | 4 | 2 | multiplexing, connectionmigration |
| quiche | zquic | 17 | 3 | 2 | rebind-port, rebind-addr |
| zquic | quic-go | 17 | 2 | 3 | handshakeloss, handshakecorruption, connectionmigration |
| quic-go | zquic | 17 | 3 | 2 | handshakeloss, handshakecorruption |
| zquic | MsQuic | 18 | 3 | 1 | connectionmigration |
| MsQuic | zquic | 16 | 4 | 2 | handshakeloss, rebind-port |
| **Total** | | **143** | **21** | **12** | |

Eight unsupported cells are `v2`, which the current endpoint reports as
unsupported. The raw export lists every other unsupported peer and case.
[Matrix summary](/home/ubuntu/zquic-qir-conformance/repaired-matrix/summary.tsv)

The completed CID-only baseline also reported 143 succeeded, 21
unsupported, and 12 failed. Four individual outcomes changed. Quiche-server
handshake corruption and MsQuic-server address rebinding passed on the
repaired image. MsQuic-server handshake loss and port rebinding failed on
that image. The independent runs encountered different fault schedules.
The deterministic fixture and the packet traces establish the PTO change
at the level of the transmitted packets. [CID baseline](/home/ubuntu/zquic-qir-conformance/full-cid-resumed/report.md)

## Remaining failures

| Cells | Finding |
|---|---|
| Preferred-address migration with quiche, quic-go, and MsQuic clients | All three file comparisons passed. The clients used the original tuple throughout. Each pair of simulator captures contains zero UDP packets on the advertised port 8443. |
| Quiche client multiplexing | For the first empty file in the repaired run, quiche sent a 23-byte prefix of the request on stream 4672 with FIN clear. It never sent the remainder. The client timed out after 1,989 of 1,999 responses. Quiche's HQ application advances the request on any successful `stream_send` return, whose byte count can represent a partial write. |
| Quiche server port and address rebinding | Both path challenges were answered on the new tuple. The earliest holes at the client are offsets 257,964 and 226,826. Quiche's ACK log leaves the underlying packets unacknowledged, and its captures show no retransmission filling those holes after rebinding. The receive window stalled behind the missing bytes. |
| Quic-go client handshake loss and corruption | The server sent paired Initial and Handshake CRYPTO on PTO. In the failed loss flow the Handshake copies are absent at the client. In corruption the valid Handshake CRYPTO arrives about seven seconds after start, just before the client exits. The focused run passed under a different fault schedule. |
| Quic-go server handshake loss and corruption | The first valid client Finished reached the server only after earlier client transmissions were lost or damaged. The recorded server timeouts, later drops, and absence of response STREAM data locate these failures before application-data transfer. The focused corruption case passed. |
| MsQuic server handshake loss | The client exited successfully after 50 response streams reached 1,024 bytes and FIN. MsQuic emitted two Initial source CIDs on client port 55976, in response to transmissions with the same client SCID and original DCID. Only the second server attempt reached that client. QIR counted 51 server source CIDs and stopped before its file comparison. |
| MsQuic server port rebinding | MsQuic logged `Send failed, 0x1` on the rebound tuple. Its PATH_CHALLENGE is visible on the server side and absent at the client. The address-rebinding cell in this run passed. |

The packet findings use captures from both sides of the simulator and the
endpoint logs. In the peer control, ngtcp2 as server passed both quic-go
fault cases. Its image uses 100 ms initial RTT and 180-second handshake
and idle deadlines in `multiconnect`. The zquic code starts with the RFC
9002 recommended 333 ms initial RTT. In the reverse control, corruption
passed and loss failed on a missing output file.
[Packet diagnosis](/home/ubuntu/zquic-qir-conformance/diagnosis.md) ·
[Peer controls](/home/ubuntu/zquic-qir-conformance/peer-controls) ·
[ngtcp2 endpoint settings](/home/ubuntu/zquic-qir-conformance/ngtcp2-reference-endpoint.sh) ·
[Quiche HQ request handling](https://github.com/cloudflare/quiche/blob/master/apps/src/common.rs#L420-L445) ·
[RFC 9002 §6.2.2](https://www.rfc-editor.org/rfc/rfc9002.html#section-6.2.2)

## Upstream migration checker

The 176-cell matrix uses upstream runner revision `19016767e70789d70416442a1118ad82b5b5fc2e`
with the repository's preferred-address checker. It permits PATH_RESPONSE
before the server's own PATH_CHALLENGE and checks subsequent challenge
coverage, matched responses, CID change, and file contents.

Unmodified QIR reported both ngtcp2 migration directions as failures.
The first server datagram on the preferred path carried PATH_RESPONSE
and padding in each run. Its subsequent PATH_CHALLENGEs received matching
replies, STREAM data continued on the preferred port, and the file
comparisons passed. The observed probe order follows RFC 9000 §9.6.2.
[Unmodified runner results](/home/ubuntu/zquic-qir-conformance/stock-migration) ·
[RFC 9000 §9.6.2](https://www.rfc-editor.org/rfc/rfc9000.html#section-9.6.2)

## Build and local checks

| Check | Result |
|---|---|
| Release zquic unit suites | 279 groups across 25 programs passed |
| Release queue integration | 7 groups passed |
| Release QIR endpoint | 22 groups passed, plus the runner script fixture |
| AddressSanitizer and LeakSanitizer | 288 zquic groups across 25 programs and 22 QIR endpoint groups passed |
| Memcheck | API and final runtime invocations passed with zero unsuppressed errors and zero definite, indirect, or possible leaks. Earlier instrumented runtime attempts hit handshake deadlines. One capture shows client Initials without a server response before the deadline. |

The clean release build was configured with `z.config`. Repository-wide
`make -j8` failed on stale `ZiMultiplex::plugin(...)` calls in
`ZiIOBufTest.cc`. The keep-going run found the same API mismatch in
`ZiRxTest` and `zutcp` fixtures. The QIR dependency target built from
that clean tree, and the module and endpoint checks above ran on it.
The image SHA-256 is
`98c5c7289df4b778a73b2f2c43c5b4b5db5e8872743487e730b604b4d93b8e1a`.
The image predates the debug qlog and fixture corrections. The release
transport excludes the qlog statement at preprocessing. The sanitized
endpoint build includes the final sources.
[Release unit results](/home/ubuntu/zquic-qir-conformance/test-scoped-zquic.log) ·
[Queue integration results](/home/ubuntu/zquic-qir-conformance/test-scoped-zquic-itest.log) ·
[Endpoint results](/home/ubuntu/zquic-qir-conformance/test-scoped-qir.log) ·
[Runtime Memcheck](/home/ubuntu/zquic-qir-conformance/valgrind-syscalls/runtime.valgrind.log) ·
[Earlier loopback trace](/home/ubuntu/zquic-qir-conformance/valgrind-trace) ·
[Top-level build](/home/ubuntu/zquic-qir-conformance/build-final.log) ·
[Image manifest](/home/ubuntu/zquic-qir-conformance/images-final.txt)
