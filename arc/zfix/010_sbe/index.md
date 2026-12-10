# ZfixSBE and FIXP

The standalone Simple Binary Encoding adapter lives in `libZfixFmt` and
managed FIXP sessions live in `libZfix`. Applications describe the wire
layout with C++ field metadata and exchange typed messages through a
managed endpoint.

The [TCP](../../ztcp/000_refactor/plan.md) and [TLS](../../ztls/014_refactor/plan.md) refactors and dependent migrations precede this phase.
The [joint Linux verification](../../ztcp/000_refactor/dependents.md) released
the codec work. The standalone codec, socket-independent FIXP state,
and managed TCP and TLS attachment passed their configured checks.
Both managed roles recover independent order and report gaps across TCP
and TLS reconnects. Aeron matched codec bytes in both byte orders, and
fix2 matched the original replay bytes in both native roles. The configured
regression and retained-buffer checks are recorded in the handoff below.

- [Codec and session requirements](requirements.md)
- [Implementation plan (author-approved)](plan.md)
- [Codec and FIXP state verification](codec_verification.md)
- [Managed recovery and independent exchange](verification.md)
- [Independent peer qualification and control vectors](peer_qualification.md)
- [Stage 9 implementation readiness review](implementation_readiness_report.md)
- [Stage 9 review of the TCP, TLS, QUIC and SBE sequence](sequence_review/implementation_readiness_report.md)
- [Stage 9 blocker decisions](goldfish_review_report.md)
- [FIX Simple Binary Encoding 1.0 technical standard with November 2020 errata](spec.md)
- [FIX Performance Session Layer 1.0 technical standard](https://fixtrading.org/packages/fixp-session-layer-technical-specification-v1-0-technical-standard/)
