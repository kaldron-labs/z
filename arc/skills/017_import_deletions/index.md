# Removing redundant C code during import

The [initial backend plan](../../zmq/003_initial_pgm/plan.md) allowed
OpenPGM to own sockets and internal storage. The [integration goal](../../zmq/004_zmq_pgm/goal.md)
and [nine-stage plan](../../zmq/004_zmq_pgm/plan.md) made that arrangement
temporary. They required natural C++, deletion of duplicate facilities
and a native backend. The [source survey](../../zmq/004_zmq_pgm/source-survey.md)
and [adoption map](../../zmq/004_zmq_pgm/adoption.md) already identified
many of the intended deletions.

The [handoff results](../../zmq/004_zmq_pgm/index.md#final-verification)
established wire compatibility, installation and memory behavior. Those
checks could pass while unnecessary allocations, wrappers and entire
private services survived. For example, balanced allocation and free
counts established that a packet heap drained. A later stage needed to
show that the heap itself had disappeared.

The [main and side transcripts](../../zmq/014_pgm_cleanup/index.md)
illustrate three decisions now made during the [import workflow](../../../skills/import-c-library/SKILL.md).

| Decision | Evidence from the cleanup |
| --- | --- |
| Delete work that serves no current requirement | The [configuration template and probes](../../zmq/009_pgm_build_config/index.md) lost their consumers. The [prefetch macros](../../zmq/012_pgm_prefetch/index.md) lacked measurement support. The SIMD checksums remained. |
| Simplify the callers before replacing helpers | Keeping the selected address eliminated reverse lookups. Moving [interface selection](../../zmq/011_pgm_network_parsing/index.md) to Zi and using scoped scratch eliminated the remaining [allocation wrappers](../../zmq/010_pgm_interface_lookup/index.md). Dropping network aliases was a separate configuration decision. |
| Recheck ownership and C++ design after adoption | [Packet and connection cleanup](../../zmq/013_pgm_zi_integration/index.md) removed private packet lifetime management, put metadata in the windows, encapsulated connection state and moved timer updates to Rx. Shared eviction and repair still required synchronization. The review also reached diagnostics, headers, operators, casts and optional SIMD paths. |

The skill keeps the minimal comparison build and all nine stages.
Planning now traces required uses inward. Each handoff checks the actual
remaining code against those uses, including new wrappers and code for
which no framework substitute exists. The last handoff closes temporary
entries and repeats the review after ownership changes.

## Transcript coverage

The table groups the user turns in the [main transcript](../../zmq/014_pgm_cleanup/transcript.md)
(M) and [side transcript](../../zmq/014_pgm_cleanup/transcript_side.md)
(S), counting each file's `## User` headings from 1. It includes repairs
discovered during implementation in commit `5beb610b3`. The stages refer
to the [import skill](../../../skills/import-c-library/SKILL.md).

| Turns | Stage | Required repair when applicable |
| --- | --- | --- |
| M1–2 | 2 | Delete config templates, guarded includes, probes and definitions as consumers disappear. |
| M3, M5–6 | 8 | Retire PacketBuf, WindowSlot and the private heap. Keep metadata in windows and retain Zi backing through wrap, repair and parity. Update allocation checks. |
| M4, M57 | — | Session instructions about execution permissions. No source repair. |
| M7–9, M11–16, M36 | 4, 5, 8 | Remove localization, private interface and socket address layers. Use Zi membership and selected addresses directly. Keep typed IP wire fields and size checks. Rename by role, including Rx and Cxn, and remove inherited header suffixes. |
| M10, M20–21, M37, M84 | 3 | Replace GNU alignment syntax, enforce the [verifier rule](../../zverify/012_gnu_alignment/index.md), eliminate other unnecessary attributes, CPU probes and C casts. Exercise optional optimized paths. |
| M17–19 | 3, 4, 7 | Scope error enums and remove prefixes. Name the fixed-point type, preserve precision and rounding, and reindent the entire import. |
| M22–27, M52–54, M60 | 3–5, 7 | Remove unnecessary alias promises, EOF markers, redundant conversions and length scans. Distinguish heap-identified owners from spans. Carry slices into checksum APIs and use ZuAssert. |
| M28–30, M61, M64, M78 | 4 | Replace umbrella headers and include restrictions with grouped direct dependencies. Move declarations below includes, relocate isolated counters and compile headers independently. |
| M31–33, M38–41 | 8, 9 | Replace message handlers and printf calls with deferred Zi logging. Return structured results by value. Move worker reservation into Protocol and remove the engine. |
| M34, M68–70 | 6 | Use concrete derived types for strings, lists, callbacks and other complex instantiations. |
| M35, M65–67 | 4 | Group types, constants and methods. Order fields by purpose, size and logical relationship within equal sizes. |
| M42–44, M71 | 3, 5 | Remove sequence wrappers, unused widths and constant macros. Preserve wrap and half-range comparisons. Simplify equivalent zero tests. |
| M45–46, M72 | 6 | Use scoped scratch for formatting and algorithm workspaces, and worker-local random state for jitter. |
| M47–48, M55–56 | 3 | Replace initializer macros, creation helpers, manual static registration, empty teardown, byte copies and comparison wrappers. Migrate callers to constructors, value factories, assignment, operators and stream output. |
| M49–51 | 4, 8 | Delete the empty header, keep useful implementation and respect provider headroom. |
| M58–59, M82–83, M85 | 3, 9 | Keep data records as structs. Convert types that encapsulate state to classes, including Cxn. Migrate adapter setup, callback installation, queries and tests to methods. |
| M62–63, M73–75 | 6, 8 | Post completion times to the timer owner. Inline the window, protect eviction and repair together, synchronize shared counters and recheck slot identity after unlocked sends. Measure layout. |
| M76–77, M80–81 | 4 | Convert standalone and trailing comments, preserving license text and labeled preprocessor endings. |
| M79 | 4 | Resolve protocol TODOs across related packet types. Check mixed address widths, option bounds and full list confirmations. |
| S1–2 | 6 | Remove all allocation wrappers and debug switches. Respect native release pairs. |
| S3–9 | 5, 8 | Share interface selection in Zi across users and platforms. Delete network database, conversion and reverse lookup code. Distinguish devices, literals, subnets, zones and hostnames. |
| S10–12 | 3 | Delete unsupported prefetch hints and their header while preserving SIMD paths. |
