# Phase 014 initial architecture review

The two independent reviewers examined [the plan](../plan.md) against Zdf `02a1046b7`.

## Zoom out

- **Z1 · Blocker · Step 3, lines 765–770 and 790–794.** Append-local storage expires after notification. [FollowCtrl::append](../../../../zdf_db/src/ZdfDBRead.cc#L506) copies spans into subscriber slots and posts a later flush. Even a full batch can refer to earlier appends whose storage has expired. Retaining replay batches does nothing for those slots. Point live slots into pinned series blocks or use the existing bulk range reader. Exercise partial flushes, nested writes and cancellation with reused getter storage in [ZdfFloatTest](../../../../zdf_db/test/ZdfFloatTest.cc#L212).
- **Z2 · Major · Frame reads and writes, lines 464–468 and step 3.** [Tuple mapping](../../../../zdf_db/src/ZdfDBTable.cc#L280) and [catalog comparison](../../../../zdf_db/src/ZdfDBStore.cc#L653) both require identical codecs. A projection that omits a symbol key can lose access to the text. Specify logical text compatibility for reads, retain other field constraints and require strict catalog checks. Test both cases.
- **Z3 · Nit · Read ownership and step 2, lines 673–679.** The handle stays the same across compression modes. Today's reader selects one result type per decoder. Show how callers select owning seek, follow and bulk read and whether raw series accept owning destinations.

## Inventive catalyst

- **I1 · Major · Step 3, lines 765–770 and 790–793.** One append to two slots exposes the delayed flush problem. Immediate tuple delivery can borrow staging. Deferred delivery can pin the appended blocks through completion or cancellation at the cost of accounting and retained memory per batch. Overwrite input before the posted flush.
- **I2 · Major · Saving and loading a block, lines 328–343 and Offline insertion, lines 434–436.** [Successor moves](../../../../zdf_db/src/ZdfDBColumn.hh#L1066) precede replacement saves. A conversion failure may then follow a successful move. Consider preparing the up to three ordinary splice outputs first. This costs up to three retained buffers. Inject failure on the last conversion and verify that successors remain unchanged. Backend failures still follow the existing policy.
- **I3 · Nit · Compatibility and resource limits, lines 565–568.** Caller spans set bulk capacity. At one value per block, 65,536 slots can pin 256 MiB per direct field. Show how smaller buffers and `ReadRange.next` bound memory at the cost of additional callbacks.
