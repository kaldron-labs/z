# Stage 8 · Intermediate architecture review

A fresh reviewer checked the unchanged [draft](design_draft.md) against
the [initial review](zoom_out_report.md), [comprehension findings](comprehension_report.md)
and [critique](critic_report.md). All eleven baseline sources were
available. A checkout search found an [optional peer](../../../zdf_pq/interop/README.md)
and no equivalent production Arrow implementation.

No new blocker emerged. D2 still applies. The following recommendations
assess the scope of the proposed remedies.

## M1 · Major · Limit the downstream promise

[Non-Goals](design_draft.md#non-goals) and
[Live follow](design_draft.md#live-follow), D2 and I2. Keep one
subscription and limit detection to offset jumps visible in delivered
rows. An indexed search can repeat a trade at the expected offset.
Changing Zdf to track edits exceeds this project's scope. Test rewind,
purge and subscription behavior in `zdf_arrow`. Use a standalone
producer for idle delivery, cancellation and retained dictionaries.

## M2 · Major · Report failure locally

[Live follow](design_draft.md#live-follow), Z1, Z2, I1 and D6. Use the
adapter's completion path to report both offsets. A remote peer may
interpret plain IPC closure as success. A new terminal message would
require cooperation from peers. Reuse Zi output failure and flush
handling and leave asynchronous failure with the owning link. Pause a
full subscription queue. Close a saturated network connection.

## M3 · Major · State ownership and limits once

[Goals](design_draft.md#goals), D3–D5 and S2–S3. Follow a single batch
through C handoff and IPC. Identify backing that can survive consumer
retention while [Zi teardown](../../../zi/README.md#buffers-and-streams)
requires return of dependent buffers. Use existing Z ownership, Zfb
verification and Zi streams. Define producer budgets and ownership of
old dictionaries before designing a cache or allocator. Promise a
wakeup only for Z-owned or cooperating producers.

## M4 · Nit · Keep the alternatives comparison short

[Overview](design_draft.md#overview), D1 and S1. One comparison can
explain why C Data alone omits IPC, independent representations duplicate
work, a Zdf-only path excludes other callers and an external runtime
violates dependency independence. Record the cost of maintaining and
testing native interchange. This advice concerns the size of the
addition. The missing comparison still fails the feature standard.
