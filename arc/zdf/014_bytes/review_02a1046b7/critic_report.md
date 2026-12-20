# Feature specification review

Scope is [plan.md](../plan.md), lines 1–573, against Zdf `02a1046b7`. Each reviewer saw the feature range independently.

## Design

- **D1 · Major · Standalone series and Read ownership, lines 171–179 and 387–412.** A runtime flag selects ownership on the same handle. [The series API](../../../../zdf_db/src/ZdfDBColumn.hh#L581) currently ties writer input, reader value and destination type together. Specify the concrete owning types, signatures, misuse behavior and a call example per mode.
- **D2 · Major · Frame reads and writes, lines 305–315, 414–417 and 460–475.** [The writer](../../../../zdf_db/src/ZdfDBTable.cc#L639) can fetch ordinary fields after label commit. [A live batch](../../../../zdf_db/src/ZdfDBRead.cc#L506) can deliver later. Fetch each direct field once, stage it through validation and append, and rebind deferred spans to pinned bytes. Test two getters sharing scratch and immediate input reuse.
- **D3 · Major · Standalone series and Tail resume, lines 175–181, 242–255 and 362–380.** [Separate opens](../../../../zdf_db/src/ZdfDBStore.hh#L159) can create independent indexes. A resumed tail can change size and representation under another handle. Establish one shared handle per name or specify how old metadata stays paired with its payload. Exercise two opens through a tail rewrite.
- **D4 · Major · Compatibility and resource limits, lines 335–343 and 565–568.** At one block per maximum-size value, [pending saves](../../../../zdf_db/src/ZdfDBColumn.hh#L1481) can retain substantial memory. Specify producer pacing, a bound or existing limit, and stop behavior. Check with delayed saves.

## Structure

The reviewer verified the 21 links, headings, tables and fences.

- **S1 · Major · Alternatives Considered, lines 477–543.** Explain the basis for author attribution and the cost of a per-series codec choice in Q13. Link a decision record where available.
- **S2 · Major · Block index and persistence and Compatibility and resource limits, lines 242–255 and 565–568.** State how retained block count drives index memory and open time. Show the one-value-per-block case and effect of purge.
- **S3 · Nit · Goals and Critical User Journeys, lines 39–56 and 110–128.** Make the original LZ4 example traceable to a Zcomp acceptance run while keeping Zdf generic.

## Style

- **F1 · Major · Read ownership and Alternatives Considered, lines 392–412 and 518–521.** “The callback copies just the values it needs after returning” can imply a late copy. Require copying borrowed bytes before callback return. State explicitly that compressed standalone results are owned.
- **F2 · Major · Frame reads and writes, lines 465–467.** Distinguish `DataFrame::SeriesInfo::codec` from the block plugin name. Direct dataframe blocks have an empty plugin name.
- **F3 · Nit · Goals and Offline insertion, lines 49–51 and 438–440.** CALIBRATE. Derive the 4,094-byte limit from the two-byte prefix and 4,096-byte payload capacity. Distinguish the general count limit from the direct limit of 2,048 entries.
