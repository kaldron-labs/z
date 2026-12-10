# TCP connection ownership and link binding

The [implementation plan](plan.md) moves physical I/O state onto the connection, specifies late binding and replacement, and tracks dependent protocol migrations. This phase and the [TLS refactor](../../ztls/014_refactor/index.md) precede [SBE and FIXP](../../zfix/010_sbe/index.md).

[TCP and TLS dependent migration and verification](dependents.md)

[Stage 9 implementation readiness findings](../../zfix/010_sbe/sequence_review/implementation_readiness_report.md#1-tcp)

[Native fixture and caller verification](verification.md)
