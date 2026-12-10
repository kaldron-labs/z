# Stage 9 blocker decisions

Status: resolved

These decisions apply to the blocker findings in the
[implementation readiness review](implementation_readiness_report.md).

| Finding | Disposition | Applied edit |
| --- | --- | --- |
| B1 · Managed header | Contest the original blocker premise. The technical plan already selected the layout through endpoint configuration. | [Slice 4](plan.md#4-deliver-typed-fixp-traffic-through-the-managed-endpoint) specifies the application header type, inclusive and exclusive framing, fixed-only framing from `BlockLen`, and the on-stack header copy. |
| B2 · Receive ordering | Accepted fix. | [Slice 5](plan.md#5-recover-each-direction-independently-across-reconnect) uses the existing bounded sequence queue after assigning absolute numbers and tests interleaved replay after TCP or TLS reconnect. |
| B3 · Silverflash qualification | Accepted fix. | [Slice 6](plan.md#6-demonstrate-independent-interoperability-and-hand-off) pins Silverflash as the initial candidate with a six-byte excluded framing prefix. [Requirements](requirements.md#managed-fixp-sessions) exclude template 19. |

The runtime acceptance gate requires both native handshakes and an independent
replay exchange. Silverflash qualified for its Idempotent handshake profile.
Its Recoverable acceptor failed, so fix2 supplied both native handshakes and
the recovery exchange in the selected profile. [Qualification](peer_qualification.md) ·
[Interop handoff](verification.md)

The [readiness report](implementation_readiness_report.md#major-findings)
tracks the remaining findings and native late binding for UUID-based acceptor routing (M2).
The [transport prerequisites](plan.md#transport-prerequisites) include classic FIX and the other dependent protocols.
