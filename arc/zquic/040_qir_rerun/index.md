# QIR interoperability rerun

The December 10, 2026 run uses a detached checkout of Z revision
`85fdc4764d81b524308c700cac65a755576f2250` and the repository-pinned QUIC
Interop Runner at `6eefc1cd8ee7bf00a31ea902ffbfd420a6b83c2a`. It covers the
default 22 test cases with Zquic in both roles against ngtcp2, quiche,
quic-go, and MsQuic. The endpoint uses the repository's GCC release image
configuration with qlog enabled. [Runner workflow](../../../zhttp/interop/README.md#upstream-runner)

The checkout advanced during the initial build. The initial image and
the runner metadata named different revisions, so the initial run was
stopped and a fresh build started from the detached checkout.

## Preferred-address checker

Commit `e033ea08c` added the local check for RFC-permitted probe ordering.
Commit `e17d63cc4` adapted it to flat QUIC packet fields, and `bca30633e`
moved it to `scripts/qir-probes` as a post-run check. The pinned upstream
runner still checks for a `PATH_CHALLENGE` in the first server packet on the
new path. [Previous verification](../039_refactor/verification.md#qir)

On this host, TShark's AppArmor profile rejected capture reads in the
checkout. The local checker now stages the two captures and the selected
test TLS key log in a private temporary directory, then removes the copies
after the check. Both ngtcp2 directions reproduced the upstream probe-order
verdict and passed the local recheck. The result directories retain
`results.upstream.json`, `runner.status`, and `migration-evidence.json`.
[Probe checker](../../../scripts/qir-probes) · [Probe fixtures](../../../zhttp/itest/qir-probes-test)

## Completed matrix

The image ID was `sha256:984d3b5c3f04586b092dd34eb342bb9864eb23e64058d82e1b391470174e14bc`.
All 176 cases returned a verdict. Upstream QIR recorded 144 passes, 21
unsupported cases, and 11 failures. The two ngtcp2 migration rechecks
yielded **146 passes, 21 unsupported cases, and 9 failures**.

| Server | Client | Passed | Unsupported | Failed | Failing cases |
| --- | --- | ---: | ---: | ---: | --- |
| ngtcp2 | Zquic | 21 | 1 | 0 | |
| Zquic | ngtcp2 | 21 | 1 | 0 | |
| quiche | Zquic | 16 | 3 | 3 | Handshake corruption, port rebinding, address rebinding |
| Zquic | quiche | 16 | 4 | 2 | Multiplexing, preferred-address migration |
| quic-go | Zquic | 18 | 3 | 1 | Handshake corruption |
| Zquic | quic-go | 18 | 2 | 2 | Handshake corruption, preferred-address migration |
| MsQuic | Zquic | 18 | 4 | 0 | |
| Zquic | MsQuic | 18 | 3 | 1 | Preferred-address migration |

Handshake, transfer, Retry, resumption, 0-RTT, and IPv6 passed in all eight
pairings. HTTP/3 passed all six supported pairings, and QUIC v2 was
unsupported in all eight.

In each of the three remaining preferred-address failures, Zquic advertised
IPv4 and IPv6 port 8443 and QIR verified the download. Both simulator
captures for each pairing showed zero datagrams to port 8443. The quiche
client multiplexing run timed out after 1,944 of 1,999 requests completed.
Both behaviors were recorded in the earlier verification.
[Previous verification](../039_refactor/verification.md#qir)

The report records six failures as peer behavior and three as unresolved.
The peer findings cover three clients that stayed on the original path,
one quiche client that left requests unfinished, and two rebind cases
where missing bytes pointed to quiche server recovery. The three corruption
cases leave the responsible endpoint unresolved. [Attribution notes](attribution.json)

The local output retains the per-case JSON, logs, captures, and peer
image digests. [Report](../../../zhttp/interop/qir-results/20261210-85fdc4764/report.md) ·
[Peer image digests](../../../zhttp/interop/qir-results/20261210-85fdc4764/peer-images.txt)

## Checks

The focused probe tests passed all four cases. The Node suite recorded
119 passes and one skip, and the Node lint and QIR script fixtures passed.
Replaying the committed checker on the migration captures reproduced the
two ngtcp2 corrections. The completed matrix contains all 22 test cases for
each of the eight pairings, and its Docker containers and networks were
removed.
