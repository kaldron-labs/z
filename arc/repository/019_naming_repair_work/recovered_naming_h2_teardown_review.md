# H2 teardown completion review

The native h2spec run captured in `h2-hang-backtrace.log` was spinning while
`ServerAppLink::disconnected_` attempted to retain its raw physical native link.
Full h2spec under Valgrind subsequently passed with zero reported memory errors.
That establishes a timing-sensitive runtime failure, but does not independently
identify the original free or prove that the owner-drain defect below caused
that specific spin.

The owning component is `H2_::Wire` in `ZhttpH2Hub.hh`. Its existing
`removeStream` immediately removes the stream's Rx registry entry, then queues
Rx → Tx → bounded `removeFrames_0` → Tx → Rx before invoking the removal
completion. Physical disconnection calls `clearStreams`, which only collects
entries still in the Rx registry, then runs its own bounded Tx cleanup and
Tx → Rx completion barriers.

Two concurrent bounded cleanup sequences can overtake one another. A removal
turn yields behind clear's cleanup; clear retires the remaining windows. When
the removal continuation then sees no window, its final Tx barrier is appended
behind clear's barrier. Clear can consequently report completion on Rx before
the earlier removal's Rx callback. That callback still owns the logical
application link and accesses the raw physical native link. The Rx registry is
therefore not a complete inventory of outstanding owner-dependent work.

The required invariant follows `docs/IO.md`: physical teardown completion must
follow every previously admitted removal callback, and its final Tx/Rx barriers
must drain Tx work posted by those callbacks. Retaining a physical link in each
populous per-stream closure would add owner reference churn and leave the
incomplete teardown invariant in place.

`ZhttpH2HubTest::runRemovalTeardown` demonstrates the ordering deterministically
with the existing fake scheduler. Two streams each queue `FrameDrainBatch + 1`
DATA frames while peer credit is zero. Both removals start before clear, and
the scheduler executes FIFO turns on each shard. Root ran the pre-fix binary
unrestricted: exit 1, only the new callback-order assertion failed; every
existing top-level case passed (`h2-removal-before.log`, lines 138–146).

The regression also models each removal callback posting Tx native-handle
retirement. A separate assertion requires that work to run before clear's
completion. This checks the final owner barrier, in addition to callback order.

The HTTP owner is implementing an Rx-owned pending-removal count and an
event-driven continuation that delays clear's final Tx cleanup until removals
complete. Production review and post-fix verification are pending. No polling,
locks, or per-stream physical-owner references are required.
