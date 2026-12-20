# Goldfish Annotated Review Report

**Target:** `arc/zdf/014_bytes/plan.md` (full file, lines 1–899)

The [consolidated review](consolidated_review_report.md#traceability-matrix)
maps each reviewer ID to its original finding. The review covered the original 843-line draft.
The locations below refer to the 899-line draft. The current
[plan](plan.md#design-decisions) supersedes the creation-time compression
setting and block compression proposals with per-value tags. Issue 1 was addressed in
the local build. Issues 2 and 3 are resolved in the plan. The existing
dataframe API now uses callback-scoped tuples. The proposals below
record the earlier review. See the [subsequent dispositions](review_02a1046b7/consolidated_review_report.md#resolution-status)
for the revised plan. Issues 4–8 correspond to A6 and A8, A5, A8, A1
and A2 respectively. Issues 9, 11 and 12 are covered by N1. Issue 10
is covered by B1 and A1.

## Prioritized Findings & AI Suggestions

### [Issue 1] [`Readiness and codebase · R1, K1`] - Severity: Blocker

**Restore the verification path before the first handoff**

*   **Affected Scope:** [Lines 853–857](plan.md#verification-plan) (Verification plan)
*   **Discrepancy Description:** [Verification plan](plan.md#verification-plan) requires “the configured Clang debug build.” Both suite selectors in that tree currently contain only `zcomp`. The generated graph lacks the four suite targets.
*   **Rationale:** This is a local setup blocker. No production failure was observed.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** The local build now selects `zcomp`, `zdf` and `zdf_pq` for both unit and integration tests. CTest listed all four Zdf and ZdfPq suites.
*   **Disposition:** Resolved locally by reconfiguring `build/clang-debug`. No plan change required.

### [Issue 2] [`Zoom out, catalyst, design and readiness · Z1, I1, D2, M2, R3, K3`] - Severity: Major

**Keep application values independent of internal codec buffers**

*   **Affected Scope:** [Lines 362–380](plan.md#tail-resume-and-offline-edits) (Tail resume and offline edits)
*   **Discrepancy Description:** The original plan allowed a new writer to change the series compression setting. It also left a live reader's cursor unspecified when the tail buffer changed.
*   **Rationale:** A borrowed value needs stable bytes through callback return. A live reader needs a valid decoder range when a pending load completes or a paused reader resumes.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** [Reader::loaded](../../../zdf_db/src/ZdfDBColumn.hh#L1944) and [Reader::drain](../../../zdf_db/src/ZdfDBColumn.hh#L2044) must take their bounds from the same buffer. Stable bytes matter through delivery even when the writer changes policy on the next open.
*   **Disposition:** Resolved and revised. [Standalone series](plan.md#standalone-series) allow a new write policy on every open. [Read ownership](plan.md#read-ownership) follows the stored tag of each value. Even raw fallback shadows a pinned block. Encoded values decompress into owned arrays. [Step 2](plan.md#2-deliver-standalone-direct-series-with-optional-compression) tests mixed tags, delayed loads and paused readers. Implementation and runtime checks remain pending.

### [Issue 3] [`Zoom out, catalyst, comprehension, style and readiness · Z2, I2, C1, F1, M1, R4, K2`] - Severity: Major

**Close the standalone and mixed-read lifetime gaps**

*   **Affected Scope:** [Lines 387–417](plan.md#read-ownership) (Read ownership)
*   **Discrepancy Description:** The proposed result owner gave direct spans and dictionary text different lifetime rules. The existing vector adapter also accumulates values across callbacks.
*   **Rationale:** A caller needs to know when it must copy a value. Stopping or seeking in the callback must leave the current value valid through return.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** The application can copy only the values it needs. Zdf can release blocks after the last internal use without exposing a new owner.
*   **Disposition:** Resolved by the author's [callback lifetime rule](plan.md#read-ownership). Borrowed data expires on callback return, including bulk completion. Compressed reads deliver owning values. The public range stays unchanged. [Step 2](plan.md#2-deliver-standalone-direct-series-with-optional-compression) covers internal retention and excludes adapters that would accumulate borrowed spans.

### [Issue 4] [`Design and intermediate zoom out · D3, M3`] - Severity: Major

**Protect absolute block addresses and account for the index**

*   **Affected Scope:** [Lines 564–568](plan.md#compatibility-and-resource-limits) (Compatibility and resource limits)
*   **Discrepancy Description:** [Compatibility and resource limits](plan.md#compatibility-and-resource-limits) says “Bound memory by reading in batches”.
*   **Rationale:** This bounds result storage only. At 4,094 bytes per value, one million values need one million index entries, about 24 MB before page and container overhead. Compression preserves that count. Opening the series scans all retained entries.

    [The page mask](../../../zdf_db/src/ZdfDBColumn.hh#L413) is unsigned. On a 32-bit `unsigned`, the complemented mask clears the high bits of a 64-bit block number. Use full-width page arithmetic in append, load and purge. Widen or explicitly bound [the retained count](../../../zdf_db/src/ZdfDBColumn.hh#L535) separately. Test a tiny retained window straddling block 2³².
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** The [page mask](../../../zdf_db/src/ZdfDBColumn.hh#L413) and [retained count](../../../zdf_db/src/ZdfDBColumn.hh#L535) narrow different numbers. A small retained count cannot prevent a high absolute page address after purging. The [block layout](../../../zdf_db/src/ZdfDBBlk.hh#L165) establishes the footprint.
*   ***Proposed Edit:***

    *   Location: [Line 564](plan.md#compatibility-and-resource-limits)
    *   Change: Insert after this line.

        ```markdown
        - Opening scans every retained block header. Each 512-entry index page
          holds 12,288 bytes of block descriptors before container overhead.
          A million maximum-size values use a million descriptors, about 24 MB
          before page rounding and container costs. Compression leaves the
          logical block count unchanged.
        ```

    *   Location: [Line 660](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
    *   Change: Insert after this line.

        ```markdown
        - In `zdf/src/ZdfSeries.hh`, form and complement the page mask in
          `BlkOffset` width for `pushBlk`, `setBlk` and purge. Return a 64-bit
          retained count from `blkCount()` and preserve its width through size
          calculations and searches. Keep the existing packed value-offset limit.
          In `zdf/test/ZdfSeriesTest.cc`, seed consecutive pages across block 2³².
          Exercise append, seek, purge and reopen with a small retained window.
          Check count arithmetic above the 32-bit boundary without allocating
          that many blocks.
        ```

### [Issue 5] [`Comprehension, zoom out and catalyst · C2, Z3, I3, M4`] - Severity: Major

**Make prefix insertion and failure ordering explicit**

*   **Affected Scope:** [Lines 426–440](plan.md#offline-insertion) (Offline insertion)
*   **Discrepancy Description:** [Offline insertion](plan.md#offline-insertion) and the [step 2 packing formula](plan.md#2-deliver-standalone-direct-series-with-optional-compression) leave `G` implicit.
*   **Rationale:** Reuse [the current calculation](../../../zdf_db/src/ZdfDBTable.cc#L809). For an insertion at rank 6 before old start 10, the first old value moves to 11. A present value at 6 makes 6 the new start, with four stored nulls at 7–10. A null insertion keeps that whole prefix implicit and moves the start to 11. Test both after reopening.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** [DFWriter::Insert::apply](../../../zdf_db/src/ZdfDBTable.cc#L809) already computes the gap and holds the edit through completion. The three-output bound applies to a splice of one existing block. A long implicit prefix can require many blocks.
*   ***Proposed Edit:***

    *   Location: [Lines 434–440](plan.md#offline-insertion)
    *   Change: Replace these lines.

        ```markdown
        For an ordinary splice, encode all replacement blocks before moving
        any successors. A conversion error then leaves the successors untouched.
        Move successors tail first by the output count minus one. Publish the
        new offsets after all saves succeed.

        Before an old start S, inserting a present value at rank R makes R the
        new start. Store G = S − R nulls after it. Earlier positions stay
        implicit. A null insertion instead advances the start to S + 1 without
        writing a prefix. For S = 10 and R = 6, a present value at 6 requires
        stored nulls at 7–10. A null keeps offsets 0–10 implicit. Both cases put
        the first old value at 11. Check both after reopening.
        ```

    *   Location: [Lines 659–660](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
    *   Change: Replace these lines.

        ```markdown
          paths unchanged. A standalone edit copies the input once before
          returning. A dataframe edit supplies its already owned value and
          retains it through the component completion callback.
        ```

    *   Location: [Line 688](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
    *   Change: Replace this line.

        ```markdown
        - In `zdf/src/ZdfSeries.hh`, replace the two fixed edit outputs for direct values
        ```

    *   Location: [Line 692](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
    *   Change: Replace this line.

        ```markdown
          `floor((4094 - L) / 2)` nulls. Use G = old start − insertion rank.
          Stream the remaining nulls in groups of at most 2,048 using one
          prefix buffer at a time. Apply the existing edit failure policy if
          a save or conversion fails after movement starts.
        ```

### [Issue 6] [`Implementation readiness · R2`] - Severity: Major

**Keep plugin loading on the owning shard**

*   **Affected Scope:** [Lines 192–207](plan.md#store-configuration-and-codec-lifetime) (Store configuration and codec lifetime)
*   **Discrepancy Description:** [Store configuration and codec lifetime](plan.md#store-configuration-and-codec-lifetime) requires shard-local instances. [Step 2](plan.md#2-deliver-standalone-direct-series-with-optional-compression) says “Check each stored name during the scan.”
*   **Rationale:** [SQLite select](../../../zdb_sl/src/ZdbSL.cc#L2076) delivers on its worker through [Zdb](../../../zdb/src/Zdb.hh#L2423). Keep one owned canonical name in scan state across all pages, ignoring raw entries and rejecting a second distinct name. On the shard in [openEnd](../../../zdf_db/src/ZdfDBStore.hh#L308), acquire or reuse the codec and compare before publishing the handle. Test a cold read-only reopen with separate workers and a compressed header beyond the first scan page.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** [SQLite select](../../../zdb_sl/src/ZdbSL.cc#L2076) and [Zdb delivery](../../../zdb/src/Zdb.hh#L2423) can run off the owning shard. [Series::openEnd](../../../zdf_db/src/ZdfDBStore.hh#L308) already crosses back to that shard before calling the application.
*   ***Proposed Edit:***

    *   Location: [Lines 192–207](plan.md#store-configuration-and-codec-lifetime)
    *   Change: Replace these lines.

        ```markdown
        For a compressed series, load or reuse the shard's codec before
        creating metadata or returning a handle, even if every block is raw.
        An uncompressed series never loads a codec and must reject any
        nonempty block codec name. For a compressed series, across all pages,
        ignore raw entries, copy the first nonempty codec name into scan-owned
        storage and reject any different nonempty name. The scan worker must
        never touch a shard codec or retain a borrowed name.

        On the owning shard, after the scan succeeds and admission is rechecked,
        finish the open. Check for `ZeException` and cache the instance
        and `Zcomp::Kind::name(codec->kind())` on that shard. Compare the stored
        name with the cached name before publishing the handle. Reuse the same
        plugin path per kind within a process. Each shard owns its workspace.
        On a missing path, load failure or mismatch, report the cause and
        complete the open once with an empty handle.
        Leave unrelated raw series available. Keep the plugin path out
        of stored data. Never derive a path from a stored name. Drain codec calls
        and pending saves before releasing the shard references.
        ```

    *   Location: [Lines 667–668](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
    *   Change: Replace these lines.

        ```markdown
          Collect the stored name in scan state. Complete the comparison in the
          shard callback of `Series::openEnd` in `zdf/src/ZdfStore.hh`. Write
          the cached name on compressed saves and clear it on raw saves.
        ```

    *   Location: [Line 743](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
    *   Change: Insert after this line.

        ```markdown
          Exercise a cold read-only reopen on separate SQLite and shard workers
          with the first compressed header beyond the first index page. Reject
          a conflicting name on a later page before publishing a handle.
        ```

### [Issue 7] [`Implementation and codebase · R5, K4`] - Severity: Major

**Separate symbol operations from span types**

*   **Affected Scope:** [Lines 762–777](plan.md#3-bind-direct-fields-to-dataframe-tuples) (Bind direct fields to dataframe tuples)
*   **Discrepancy Description:** [Step 3](plan.md#3-bind-direct-fields-to-dataframe-tuples) says “Reserve label slots only for symbol codecs.” [Writer startup](../../../zdf_db/src/ZdfDBTable.cc#L358) and [insert dispatch](../../../zdf_db/src/ZdfDBTable.cc#L824) currently select code operations by `ZuCSpan`.
*   **Rationale:** Direct text has that same type. Dispatch `writeCode` and `insertCode` by concrete symbol writer. Direct writers use `write` and `insertAt`. Exclude both span types from numeric neighbor instantiation, including [the insertion check](../../../zdf_db/src/ZdfDBTable.cc#L777). Exercise text, symbols and bytes together on both write paths.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** Both text writers accept `ZuCSpan`. Only the dictionary writer can consume a prepared code. A compile-time check on the writer also prevents instantiation of unsupported operations on binary spans.
*   ***Proposed Edit:***

    *   Location: [Line 777](plan.md#3-bind-direct-fields-to-dataframe-tuples)
    *   Change: Insert after this line.

        ```markdown
        - In `zdf/src/Zdf.cc`, dispatch by concrete writer type in
          `DFWriter::start` and `DFWriter::Insert::apply`. Only
          `StringSeries::Writer` gets a label slot and uses `writeCode` or
          `insertCode`. Use `write` and `insertAt` with the staged span for
          `StrSeries` and `ByteSeries`. Forward the gap on insertion. Exclude
          both span types from numeric neighbor checks at compile time.
        ```

    *   Location: [Line 804](plan.md#3-bind-direct-fields-to-dataframe-tuples)
    *   Change: Insert after this line.

        ```markdown
          Append and insert into the same frame, including a gap before a
          later series. Verify text and binary values at each offset and check
          that only the symbol updated the dictionary.
        ```

### [Issue 8] [`Implementation · R6`] - Severity: Major

**Read selected series without changing catalog identity**

*   **Affected Scope:** [Lines 460–469](plan.md#frame-reads-and-writes) (Frame reads and writes)
*   **Discrepancy Description:** [Frame reads and writes](plan.md#frame-reads-and-writes) says “Check the logical value type”. [DataFrame::Mapping](../../../zdf_db/src/ZdfDBTable.cc#L262) currently uses the same [codec comparison](../../../zdf_db/src/ZdfDBTable.cc#L196) as a catalog open.
*   **Rationale:** Specify whether a projection lacking key metadata may read a symbol as a string. The stated logical binding rule supports allowing this while keeping strict representation checks for catalog opens. Test both cases and rejection of a binary destination for text.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** [The reader](../../../zdf_db/src/ZdfDBTable.cc#L262) selects series by field ID. [DataFrame::write](../../../zdf_db/src/ZdfDBTable.cc#L319) requires a full ordered schema. The frame already knows how to decode a symbol. A read destination needs a string setter, while [catalog reopen](../../../zdf_db/src/ZdfDBStore.cc#L653) must preserve the storage decision.
*   ***Proposed Edit:***

    *   Location: [Line 469](plan.md#frame-reads-and-writes)
    *   Change: Insert after this line.

        ```markdown

        When reading selected series through `DataFrame::project`, match fields
        by ID. A destination `String` series field may omit the key declaration
        of a stored symbol. For example, read just `venue` and `price` into a
        smaller `ZfVTuple` or native object. The frame resolves the symbol and
        supplies its text. A `Bytes` destination cannot receive that text.
        Keep representation checks for writers and catalog opens.
        ```

    *   Location: [Line 783](plan.md#3-bind-direct-fields-to-dataframe-tuples)
    *   Change: Insert after this line.

        ```markdown
          In `DataFrame::Mapping`, allow an unkeyed output string to receive a symbol
          only for a read of selected series. Keep all other compatibility
          checks. Leave `DataFrame::compatible` strict for catalog opens.
        ```

    *   Location: [Line 793](plan.md#3-bind-direct-fields-to-dataframe-tuples)
    *   Change: Replace this line.

        ```markdown
          Deliver the selected series in a `ZfVTuple` for replay and live callbacks.
        ```

    *   Location: [Line 803](plan.md#3-bind-direct-fields-to-dataframe-tuples)
    *   Change: Insert after this line.

        ```markdown
          Reopen a frame with a symbol redeclared as unkeyed text and require
          failure. With the original frame open, read that symbol into unkeyed
          native and runtime string fields through `project`. Reject a binary
          destination and reject a writer using that read schema.
        ```

    *   Location: [Lines 806–809](plan.md#3-bind-direct-fields-to-dataframe-tuples)
    *   Change: Replace these lines.

        ```markdown
          reads of selected series in a different order, native borrowed and
          owning fields, pause and resume across the 32-tuple batch boundary,
          and reentrant live delivery. Repeat the rejection with a bytes-only
          native tuple and a direct-only runtime tuple.
        ```

### [Issue 9] [`Codebase · K5`] - Severity: Major

**Define a reproducible storage comparison**

*   **Affected Scope:** [Lines 879–884](plan.md#verification-plan) (Verification plan)
*   **Discrepancy Description:** [Verification plan](plan.md#verification-plan) asks to “Report index and backend overhead separately.” The [phase 011 fixture](../../../zdf_db/test/ZdfOpenFailureTest.cc#L53) decodes integer payloads and measures nested FlatBuffers only.
*   **Rationale:** Add direct header accounting and sum used payload bytes by series and block. Report serialized header size separately. Define a fresh-store backend measurement or explicitly exclude it as phase 011 did. Keep the raw reference at 49,152 bytes across 13 blocks and require the same boundaries across codecs.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** The [phase 011 samples](../011_strings/index.md) specify three exact inputs. Counting each final block once keeps rewritten tails from inflating the total. Separating the two measurements reveals the cost of storing the plugin name even if the payload shrinks.
*   ***Proposed Edit:***

    *   Location: [Line 721](plan.md#2-deliver-standalone-direct-series-with-optional-compression)
    *   Change: Insert after this line.

        ```markdown
        - In `zdf/test/ZdfOpenFailureTest.cc`, add a direct-series measurement
          alongside `DictWrites::record`. Match committed `zdf.blk_bytes` and
          `zdf.blk_data` records by series ID and block number. Keep the latest
          version of each and verify that the two sets of keys match after
          writer stop. Report used payload and serialized index bytes separately.
        ```

    *   Location: [Lines 879–884](plan.md#verification-plan)
    *   Change: Replace these lines.

        ```markdown
           For each direct type, use a fresh store and one series per run.
           Repeat the [phase 011 samples](../011_strings/index.md) with 8,192
           values each. Use constant `XNAS`, alternating `XNAS` and `ARCX`, then
           distinct decimal strings `1000` through `9191`. Use identical input
           bytes for binary. Run each sample raw and with each plugin enabled.
           Require the same first offset and count for every corresponding block.
           The raw reference is 49,152 bytes including prefixes, with 12 blocks
           of 682 values and a final block of 8.

           Sum the used payload lengths once per final block. Each plugin must
           reduce that sum for both repeating samples and must never increase
           it for the distinct sample. Separately sum the nested FlatBuffer sizes
           of the final `zdf.blk_bytes` records. Exclude the catalog, payload
           wrappers, replication envelopes and backend storage overhead.
        ```

### [Issue 10] [`Design · D1`] - Severity: Major

**Make the feature contract match the implementation steps**

*   **Affected Scope:** [Lines 305–309](plan.md#block-capacity-and-append-order) (Block capacity and append order)
*   **Discrepancy Description:** [Block capacity and append order](plan.md#block-capacity-and-append-order) requires validation before append.
*   **Rationale:** [Step 3](plan.md#3-bind-direct-fields-to-dataframe-tuples) already requires fetching each value once. State that the same validated bytes reach persistence and live notification. Exercise two getters sharing scratch, a bytes-only native tuple and a recursive append.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** Two getters can share a scratch buffer even when both lengths are valid. Copying the first span before calling the second getter keeps its contents stable. An append inside a live callback needs separate storage for the same reason.
*   ***Proposed Edit:***

    *   Location: [Lines 305–309](plan.md#block-capacity-and-append-order)
    *   Change: Replace these lines.

        ```markdown
        Reject an oversize standalone write without advancing the writer.
        For a dataframe, fetch each direct value once. Validate its full length
        and copy the bytes into storage owned by this append before invoking
        another getter. Finish validation before committing a symbol or advancing
        any series. Persist and deliver the same bytes. Keep them through the
        last live callback, even when that callback appends another tuple.

        Report the offending field and offset on rejection. Stop the failed
        dataframe writer. A rejected last field must leave every series length
        and dictionary budget unchanged. A new writer can retry at that offset.
        ```

    *   Location: [Line 812](plan.md#3-bind-direct-fields-to-dataframe-tuples)
    *   Change: Insert after this line.

        ```markdown
          Give two native getters the same scratch buffer and distinct values.
          Count one call per getter. Append recursively in the live callback
          and inspect the outer values again after the inner append. Compare
          live bytes with persisted bytes after reopen. Repeat the live and
          reopen checks for bytes-only native and direct-only runtime tuples.
        ```

### [Issue 11] [`Feature style, design and readiness style · F2, D4, T1`] - Severity: Major

**Clarify plugin configuration and migration**

*   **Affected Scope:** [Lines 121–128](plan.md#open-without-the-plugin) (Open without the plugin)
*   **Discrepancy Description:** The original plugin example started with a raw-only store and later required a compressed block.
*   **Rationale:** The revised example and verification matrix now distinguish a missing plugin from a mismatched series setting. The remaining edit explains the migration cost of a single configured plugin.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** A shard can reuse one codec across compressed series. Opening data encoded with another kind requires the original plugin.
*   ***Proposed Edit:***

    *   Location: [Lines 541–543](plan.md#compression)
    *   Change: Replace these lines.

        ```markdown
        - **Choose a codec on each open (Q13).** This would let one store read
          multiple compression formats concurrently. Rejected by author: callers
          choose compression at creation. One store path lets each shard reuse
          a single codec without a registry of workspaces. A different kind
          requires [migration](#compatibility-and-resource-limits) before the
          new configuration can read the old data.
        ```

### [Issue 12] [`Comprehension, feature style and readiness style · C3, C4, F3–F5, T2–T4`] - Severity: Nit

**Tighten vocabulary and verification instructions**

*   **Affected Scope:** [Lines 49–51](plan.md#goals) (Goals)
*   **Discrepancy Description:** Distinguish series type, dictionary encoding and block compression.
*   **Rationale:** Call 4,094 bytes the new direct value limit derived from the existing block capacity. Move the checksum caveat to plugin selection. Link the [example outputs](../../../zdf_db/example/README.md) and record how to capture baseline diagnostics before editing. Remove the duplicate build instruction and describe the staged-write risk as a consequence of the proposed label change. The baseline header is `zdf_pq/src/csnappy/csnappy.h`.
*   ***AI Suggestion:*** PROPOSE FIX
*   ***Justification:*** Readers need to know which decision controls a series and which controls an individual block. Naming the inputs also makes the example and diagnostic checks repeatable. Link the four example outputs in the verification instructions.
*   ***Proposed Edit:***

    *   Location: [Line 49](plan.md#goals)
    *   Change: Replace this line.

        ```markdown
        - Keep the existing 4,096-byte block payload capacity. The two-byte
          length prefix leaves a new limit of 4,094 bytes per direct value.
        ```

    *   Location: [Line 190](plan.md#store-configuration-and-codec-lifetime)
    *   Change: Insert after this line.

        ```markdown
        Check the selected plugin's checksum coverage before deployment.
        Structural validation cannot detect every payload bit flip.
        ```

    *   Location: [Line 259](plan.md#dataframe-series)
    *   Change: Replace this line.

        ```markdown
        Change `DataFrame::Codec` selection in [Zdf.cc](../../../zdf_db/src/ZdfDBTable.cc) and series
        ```

    *   Location: [Lines 357–358](plan.md#saving-and-loading-a-block)
    *   Change: Replace these lines.

        ```markdown
        Never retry failed input as raw.
        ```

    *   Location: [Lines 464–467](plan.md#frame-reads-and-writes)
    *   Change: Replace these lines.

        ```markdown
        Use the same text buffer for symbols and direct strings. Add a binary
        buffer of `ZuBSpan` values and populate `Bytes` fields in `ZfVTuple`.
        Use `DataFrame::Codec` to open the appropriate series reader or writer.
        The `codec` field of `zdf.blk_bytes` identifies compression for one block.
        Check the logical value type when binding native objects and runtime tuples.
        ```

    *   Location: [Line 490](plan.md#public-api-and-schema)
    *   Change: Replace this line.

        ```markdown
          callers dictionary-encode repeated labels independently of key membership.
        ```

    *   Location: [Line 577](plan.md#detailed-implementation-plan)
    *   Change: Replace this line.

        ```markdown
        unless marked new. At each handoff,
        ```

    *   Location: [Lines 763–764](plan.md#3-bind-direct-fields-to-dataframe-tuples)
    *   Change: Replace these lines.

        ```markdown
          containing symbols, direct text or bytes. Reserve label slots only
          for symbols. Once that changes, testing `m_labels` alone would skip
          staging in direct-only frames.
        ```

    *   Location: [Line 857](plan.md#verification-plan)
    *   Change: Replace this line.

        ```markdown
           and compare the four examples with their [documented output](../../../zdf_db/example/README.md).
        ```

    *   Location: [Lines 894–897](plan.md#verification-plan)
    *   Change: Replace these lines.

        ```markdown
        5. Before editing, record the starting revision and save the output of
           `scripts/zverify --json` for the existing files in scope. Include
           `zdf_pq/src/csnappy/csnappy.h` to identify its baseline findings.
           At handoff, repeat the check on the same paths plus all new files.
           Compare diagnostics by file and rule, resolve new findings and run
           `git diff --check`. Record any verification that could not run.
        ```
