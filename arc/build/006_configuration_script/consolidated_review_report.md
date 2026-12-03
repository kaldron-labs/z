# Overall review of zinstall and zconfig

**Disposition.** The [implementation plan](plan.md) incorporates the decisions from the five review stages and the readiness re-audit. Implementation and its acceptance runs are pending. Finding numbers refer to the [Stage 9 report](implementation_readiness_report.md) unless a different stage is named.

## Resolved build-configuration findings

| Finding | Resolution in the plan |
| --- | --- |
| 1. Cross-build inputs | Require explicit prefix, compiler, architecture and applicable SDK settings. An unattended Linux invocation with only `-m /opt/z` exits nonzero before configure. [Implementation plan](plan.md#2-connect-selections-to-the-build) |
| 2. Native build tools | A separate Linux-native build supplies zfbsave, zflatc, zfbmapexport and zprotoc. The verification covers both generator families and inspects the Windows objects and link commands. [Implementation plan](plan.md#2-connect-selections-to-the-build) |
| 3. SDK results passed into configure | The contract maps each SDK to its enablement, direct-call defaults, flags, paths and consumers. It covers D-Bus and protobuf availability and removes the make-time Brotli and FlatBuffers queries. [SDK handoff](sdk_handoff.md) |

## Disposition of the remaining findings

| Stage 9 IDs | Where the final plan settles the item |
| --- | --- |
| 4, 6 | The SDK handoff covers make-time queries and the selected PG_CONFIG in recursive builds and installs. |
| 5, 7–8 | Section 2 assigns local link creation to the build OS, checks common Zpkt headers with plugins disabled and verifies installed diagnostic settings with a separately built consumer. |
| 9–11 | The implementation order and sections 1, 3 and 4 define fixture entry points, legacy option assignments, native compiler sequencing, package routes, recipe pins as implementation deliverables and reuse of the QuickFIX helper. |
| 12 | Section 4 defines the shared source-root predicate and the pguint128 rules for Git checkouts, client-only builds and extracted archives. |
| 13–14 | Section 5 corrects the distribution paths and verifies both root-level source scripts in the extracted archive. Section 3 defines terminal restoration and cancellation on suspend. |
| 15–16 | Section 4 defines clone failure, destination confirmation and the default of `./z`. |

## Stage record

- The [initial zoom-out review](zoom_out_report.md) identified the SDK ownership, native tool, and verification questions.
- All five [comprehension findings](comprehension_report.md) received dispositions.
- The [critic review](critic_report.md) closed findings 1, 3 and 4 through edits and finding 2 as contested.
- The [intermediate zoom-out review](intermediate_zoom_out_report.md) confirmed the Linux-native generator decision and the paired CLI/menu test. The final plan incorporates its native-compiler sequencing and QuickFIX reuse findings.
- The [implementation-readiness re-audit](implementation_readiness_report.md) assessed the two-program split. The [implementation plan](plan.md) incorporates the subsequent decisions on findings 1–3, 15 and 16.

This report reconciles the stage reports with the current plan. The acceptance tests described in the plan still await implementation.
