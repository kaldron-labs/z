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
verdict and passed the local recheck with preserved upstream results.
[Probe checker](../../../scripts/qir-probes) · [Probe fixtures](../../../zhttp/itest/qir-probes-test)

The completed ngtcp2 pairings each have 21 passes and one unsupported
case, QUIC v2. The other six pairings were still running at this checkpoint.
The focused probe tests passed all four cases. The Node suite recorded
119 passes and one skip, and the Node lint and QIR script fixtures passed.
