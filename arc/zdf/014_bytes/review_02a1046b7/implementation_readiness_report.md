# Implementation readiness

Three independent reviewers examined [steps 1–4 and verification](../plan.md#detailed-implementation-plan), lines 574–899, against Zdf `02a1046b7`. The readiness reviewer also consulted the surrounding design decisions. No code ran.

## Implementation

- **R1 · Blocker · Step 3, lines 765–770, 790–794, 804–812.** Append-local storage can expire before a [live bulk flush](../../../../zdf_db/src/ZdfDBRead.cc#L506). Specify stable backing until delivery or discard. Overwrite inputs immediately and exercise a delayed single append, a full batch across appends, pause, seek and stop before flush.
- **R2 · Major · Step 2, lines 673–687 and 722–727.** “Select the owning form … explicitly” leaves the API undecided. Specify aliases, signatures, selection syntax, cursor and callback replacement, accepted combinations and mismatch errors. Compile examples against [the actual reader](../../../../zdf_db/src/ZdfDBColumn.hh#L161).
- **R3 · Major · Step 2, lines 665–672 and 728–733.** [Save](../../../../zdf_db/src/ZdfDBColumn.hh#L1481) selects insert or update from row state. A new encoded buffer can appear new on a resumed tail. [Load](../../../../zdf_db/src/ZdfDBColumn.hh#L1869) checks the current tail before consulting storage. Describe row identity, pending raw lookup by offset and retirement. Test a cold read after rollover during a delayed commit.
- **R4 · Major · Step 3, lines 762–777.** [Writer startup](../../../../zdf_db/src/ZdfDBTable.cc#L363) and [insert](../../../../zdf_db/src/ZdfDBTable.cc#L824) use the value type to select symbol code operations. Dispatch on the writer type. Exclude text and bytes from numeric neighbor validation.

## Codebase details

- **K1 · Blocker · Step 3, lines 765–770 and 790–794.** The [live path](../../../../zdf_db/src/ZdfDBRead.cc#L538) skips `ReadJoin`. Copying a span descriptor cannot extend its payload lifetime. Give pending batches stable bytes and cover overwritten input, multiple writes and cancellation.
- **K2 · Major · Step 2, lines 665–672 and 728–731.** A detached raw working buffer loses the persisted row's identity. Keep these roles separate. Identify an update even when the encoding changes. Ensure new readers can obtain raw bytes by offset until commit.
- **K3 · Major · Step 2, lines 673–687.** One `Value` currently drives callbacks, events, spans and cursors. Define owning forms and both mismatch outcomes. Include [`Ctrl::findFwd` and `findRev`](../../../../zdf_db/src/ZdfDBColumn.hh#L175) in compile-time exclusions.
- **K4 · Major · Step 3, lines 762–777.** [Insert validation](../../../../zdf_db/src/ZdfDBTable.cc#L765) instantiates numeric neighbors for non-text values, including proposed binary spans. Use compile-time dispatch for both spans and test historical and tail insertions.

## Implementation wording

- **T1 · Major · Step 2, lines 687–694.** Replace “In the same file” with `zdf/src/ZdfSeries.hh`. The preceding path names a test.
- **T2 · Major · Verification plan, lines 862–870.** Replace “Plugin name” with “canonical codec name” and give one expected value distinct from the plugin filename.
- **T3 · Nit · Step 3, lines 763–764.** CALIBRATE. The test of `m_labels` misses direct-only frames once label slots are restricted to symbols. Explain the order of these changes.
- **T4 · Nit · Verification plan, lines 879–884.** Name all three phase 011 inputs. Define how to measure backend overhead separately from the original serialized record counts.
