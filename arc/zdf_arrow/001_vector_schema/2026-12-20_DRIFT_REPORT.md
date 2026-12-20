## plan.md

*   **[Medium] Unexplained deviation**: Parquet setup errors point to row zero of group zero.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1676–1689` requires known source coordinates and unknown markers where necessary. `zdf_pq/README.md:53–55` specifies both markers.
    *   Code: `zdf_pq/src/ZdfPq.cc:64–81,490–492,558–560,622` routes open failures, duplicate positions and invalid mappings through `issue()` before the first decode. It adds zero to the default index and copies the default group from `zdf_pq/src/ZdfPqWire.hh:111–114`, overriding the unknown defaults in `zdf_pq/src/ZdfPq.hh:32–39`.
    *   Priority: An operator investigating a configuration or file error can be sent to a valid input row.
    *   Proposed action: Code change

*   **[Medium] Unexplained deviation**: Arrow builds a temporary array of label descriptors for every base and delta.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1141–1159` requires offsets during construction and descriptors only for publication. See also `index.md:17–20`, `arrow_representation.md:72–75` and `concepts_brief.md:340–342`.
    *   Code: `zdf_arrow/src/ZdfArrowDictionary.cc:82–107` decodes a temporary `ZfVArray suffix`, scans the spans for combined size and creates a second set in `Labels::store`. `zdf_arrow/src/ZdfArrowConvert.cc:100–101,119–123` allocates and populates the first set. The descriptor probe at `zdf_arrow/src/ZdfArrowDictionary.cc:101–110` omits that work.
    *   Priority: Each update incurs an extra allocation and descriptor pass that the growth test cannot see.
    *   Proposed action: Code change

*   **[Medium] Missing implementation**: The dictionary growth test omits a retained middle slice, growth after reset and verification of final storage release.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1165–1185` requires all three checks and reuse of the input at completion.
    *   Code: `zdf_arrow/test/ZdfArrowDictionaryTest.cc:113–152` holds three complete native batches, resets to empty and immediately finishes. Lines 231–251 end the replacement stream at `XNYS`. `zdf_arrow/itest/zdfarrowheaptest.cc:170–193` runs no reader growth or reset sequence against the heap baseline.
    *   Priority: A stale post-reset count or a retained dictionary allocation can escape these assertions.
    *   Proposed action: Code change

*   **[Medium] Missing implementation**: There is no Arrow-to-Zdf test for reassignment of source index zero.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1290–1292` requires stored rows to retain `XNAS` and `XNYS` after a stream reset.
    *   Code: `zdf_arrow/test/ZdfArrowDictionaryTest.cc:231–251` compares Arrow views. `zdf/test/ZdfStoreTest.cc:2220–2239` uses a fixed dictionary. `zdf_arrow/test/ZdfArrowFrameTest.cc:119–128` restricts the reopened frame to Float and Int32.
    *   Priority: Independent checks at each endpoint would miss a cached source index being reused as a stored symbol code.
    *   Proposed action: Code change

*   **[Medium] Intentional deviation**: The delayed Parquet failure fixture substitutes a stop error with no series or block.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1683–1691` requires a failed block save after later input release, preserving known frame, series and block with unknown row and group.
    *   Code: `zdf_pq/test/ZdfPqLoadTest.cc:360–365,401–409` sets `failStop` and checks unknown row and group. `zdf/src/Zdf.cc:698–701` injects `NoSeries`. The fixture never asserts `issue.block` or the field from `zdf_pq/src/ZdfPq.cc:522–534`.
    *   Record: `implementation.md:117–119` explicitly splits the stop fault and Zdf saga disposal checks.
    *   Priority: A regression that loses the failed block or attributes it to the wrong field would go undetected.
    *   Proposed action: Accept deviation

*   **[Medium] Intentional deviation**: Overlapping saves delay stop until the last shared owner releases.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1487–1493` restores the historical `savedBlk()` stop path, also described in `round_4/goldfish_review_report.md:147–156`.
    *   Code: `zdf/src/ZdfSeries.hh:498–507,1933–1949` shares a `SaveDrain` across saves and calls `savedBlk()` from its destructor. `zdf/test/ZdfOpenFailureTest.cc:1421–1430` settles the tail before the failed rollover.
    *   Record: `removals.md:40–47` and `recovery_checks.md:126–139` record the race and the decision.
    *   Priority: Restoring the historical stop rule could allow a success callback before an earlier save reports failure.
    *   Proposed action: Design correction

*   **[Medium] Missing implementation**: The mixed-mode Parquet load fixture does not distinguish the outcomes of swapping the modes.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1307–1309` requires checking converted values by field name after destination reordering.
    *   Code: `zdf_pq/test/ZdfPqLoadTest.cc:416–443` alternates modes on `Good` and checks the same frame values as the default load. `zdf_pq/src/ZdfPq.cc:126–132,221–224` maps one required time field and excludes secondary timestamps. `zdf/src/Zdf.cc:354–369,411,512–527` makes the choice observable only for UInt128 overflow or optional instants, neither supplied by `zdf_pq/src/ZdfPqRead.cc:1070–1087`.
    *   Priority: An ordinal mix-up can pass the value checks, so the fixture needs to inspect the bound modes by destination field.
    *   Proposed action: Code change

## arrow_representation.md

*   **[Medium] Missing implementation**: The Arrow matrix measures surviving storage but misses transient peaks and allocation totals.
    *   Design: `arc/zdf_arrow/001_vector_schema/arrow_representation.md:100–111` asks for the resulting descriptor layout, allocation counts and peak pinned bytes through settlement. See `plan.md:722–727,1838–1842` and `concepts_brief.md:352–354`.
    *   Code: `zdf_arrow/itest/zdfarrowheaptest.cc:24–41,60–70,92–125` subtracts frees from allocations and samples retained and native bytes after each reader scope. Writer checks end before the first byte sample. `zdf_arrow/src/ZdfArrow.hh:69–77` has no peak or external-owner counter. Searches for `sizeof(ZfVArray)` and `sizeof(ZfVBatch)` in `zdf_arrow` found no layout measurement.
    *   Priority: Temporary buffers freed before sampling and external owners can raise peak memory without changing any reported value.
    *   Proposed action: Code change

## dispatch.md

*   **[Medium] Unexplained deviation**: Parquet export repeats Zdf destination binding on every fill.
    *   Design: `arc/zdf_arrow/001_vector_schema/dispatch.md:22–28` requires address refresh independently of type selection for unchanged columns. See `batch_hypothesis.md:60–64` and `plan.md:58–61,1608–1611`.
    *   Code: `zdf_pq/src/ZdfPqWrite.cc:465–490` resets the same columns and calls `DataFrame::read` every 32 rows. `zdf/src/ZdfRead.cc:603–623,549–567,468–498` creates a new join and dispatches both series and span tags again. `zdf_pq/itest/zdfpqpersistencetest.cc:692–699` counts exporter bindings at `zdf_pq/src/ZdfPqWrite.cc:288–295` only.
    *   Priority: A 1,024-row export repeats the read binding 32 times per series while the measured exporter count stays fixed.
    *   Proposed action: Code change

## round_3/goldfish_review_report.md

*   **[Medium] Missing implementation**: No test rejects an ambiguous Arrow name mapping.
    *   Design: `arc/zdf_arrow/001_vector_schema/round_3/goldfish_review_report.md:283–286` requires exactly one match for an external name. `plan.md:944–946` specifically requests rejection of duplicate `price` names. See also `index.md:126–127`.
    *   Code: `zdf_arrow/test/ZdfArrowBatchTest.cc:11–21,69–89` checks names and values by ordinal. `zdf_arrow/test/ZdfArrowFrameTest.cc:69–76` uses fixed slot pairs. Searching `zdf_arrow/src` and `zdf_arrow/test` for `ambiguous`, `lookup` and `unique` found no resolution check for `price`.
    *   Priority: A mapper that silently takes the first matching field would pass the current fixtures.
    *   Proposed action: Code change

## round_4/goldfish_review_report.md

*   **[Medium] Unexplained deviation**: Persistence tests pass stack-allocated batch headers to native reads and writes.
    *   Design: `arc/zdf_arrow/001_vector_schema/round_4/goldfish_review_report.md:273–279` explicitly excludes stack allocation for `ZfVBatch`.
    *   Code: `zdf/itest/zdfpersistencetest.cc:1970,1997–2015,2096–2114` passes local headers by address. `zdf/src/ZdfRead.cc:201,348,553` borrows the output header and `zdf/src/Zdf.cc:448–460` retains individual input columns. `zdf/README.md:566–570` requires the caller to keep the output alive.
    *   Priority: The tests rely on borrowing, so changing the reader to retain the header through `ZmRef` would make final release unsafe.
    *   Proposed action: Code change

## round_2/implementation_readiness_report.md

*   **[Medium] Intentional deviation**: The block atomicity premise overstates what the storage layer guarantees.
    *   Design: `arc/zdf_arrow/001_vector_schema/round_2/implementation_readiness_report.md:15` describes a whole block as a single atomic operation with no partial-block recovery work.
    *   Code: `zdf/src/ZdfSeries.cc:51–59,116–120,155–160` journals the prior header and submits separate header and payload phases. `zdf/README.md:209–222` requires an ordered persistence prefix.
    *   Record: `round_3/goldfish_review_report.md:47–59` adopted compensation and `recovery_checks.md:35–50` records the limit under selective SQLite failure.
    *   Priority: Treating selective backend rejection as recoverable can leave mismatched headers and payloads.
    *   Proposed action: Design correction

## verification.md

*   **[Medium] Missing implementation**: The heap balance check omits the dictionary registry and its hash nodes.
    *   Design: `arc/zdf_arrow/001_vector_schema/verification.md:18–23,58–63` requires checking the concrete allocation behind each owning type, including the reader hash. See `plan.md:1796–1805`.
    *   Code: `zdf_arrow/src/ZdfArrowWire.hh:188–196` names `ZdfArrow.Dictionaries`, `ZdfArrow.DictIDs` and `ZdfArrow.DictIDs.Node`. None appears in `zdf_arrow/itest/zdfarrowheaptest.cc:13–18`, whose final comparison at lines 193–198 covers only listed IDs.
    *   Priority: An unreleased registry or hash node can fall outside the named heap balance check.
    *   Proposed action: Code change

## plan.md (continued)

*   **[Low] Intentional deviation**: Fixed-width scalar writes now have a separate tuple access path.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1209–1217` limits the binding change to batches and leaves scalar tuple access unchanged.
    *   Code: `zdf/src/Zdf.hh:625–653,723–727,743–751` selects a typed writer at acquisition and calls reflected getters directly to stage values before dispatch.
    *   Record: `arc/zdf/022_native_appends/index.md:6–8` documents the new scalar path.
    *   Priority: A maintainer changing only runtime tuple access could miss the fixed-width path.
    *   Proposed action: Design correction

*   **[Low] Intentional deviation**: The block cache reference now lives in a shared base for several index entry layouts.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:591–594,1422` describes the restored `Blk::blkData` member and a single block size assertion.
    *   Code: `zdf/src/ZdfBlk.hh:149–173,313–322` places `blkData` in `BlkCache`. The `Blk` alias covers only the 32-byte layout, alongside 24-byte and 16-byte specializations.
    *   Record: `arc/zdf/022_native_appends/index.md:9–12` records the codec-specific entries.
    *   Priority: Using the legacy block size for every series would overestimate index memory.
    *   Proposed action: Design correction

*   **[Low] Missing implementation**: The epoch fixture covers only one placement of the optional property.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1311–1314` requires separate coverage of field and type optionality.
    *   Code: `zdf/test/ZdfWriteSeriesTest.cc:803–808,983–1020` exercises a single `Opt` declaration. `zdf/src/Zdf.cc:411` combines two distinct property masks.
    *   Priority: Dropping one mask could leave the current test green.
    *   Proposed action: Code change

*   **[Low] Unexplained deviation**: Writer metadata lifetime checks moved to a shared batch fixture.
    *   Design: `arc/zdf_arrow/001_vector_schema/plan.md:1051–1055` places delayed open, layout release and metadata overwrite in the stream and file tests.
    *   Code: `zdf_arrow/test/ZdfArrowBatchTest.cc:33–65,79–99` runs the common `emit<Writer>` fixture for both outputs.
    *   Priority: The named test targets alone omit the required check.
    *   Proposed action: Design correction

## concepts_brief.md

*   **[Low] Missing implementation**: The native dataframe round trip omits signed durations.
    *   Design: `arc/zdf_arrow/001_vector_schema/concepts_brief.md:309–328` requires duration, instant and integer values to remain distinct after reopen.
    *   Code: `zdf_arrow/itest/zdfarrowinteroptest.cc:41–53` checks IPC values and `zdf/test/ZdfStoreTest.cc:518–557` exercises scalar tuples. The native fixture at `zdf_arrow/test/ZdfArrowFrameTest.cc:119–128` admits only Float and Int32. Searches for `column<ZuTime>`, `ZuSpan<ZuTime>` and `ZfArray<ZuTime>` in `zdf/test` and `zdf/itest` found no native duration fixture exercising `zdf/src/Zdf.cc:533` and `zdf/src/ZdfRead.cc:457–463`.
    *   Priority: An epoch shift or loss of the fractional part in the dataframe conversion would escape IPC-only checks.
    *   Proposed action: Code change

## batch_hypothesis.md

No drift detected.

## float_capacity.md

No drift detected.

## goldfish_review_report.md

No drift detected.

## implementation.md

No drift detected.

## implementation_readiness_report.md

No drift detected.

## index.md

No drift detected.

## recovery_checks.md

No drift detected.

## removals.md

No drift detected.

## round_2/goldfish_review_report.md

No drift detected.

## round_3/inputs.md

No drift detected.

## round_4/inputs.md

No drift detected.

## round_4/parquet_encodings.html

No drift detected.
