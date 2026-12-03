## What this proposes

The document proposes Zutcp, a user-mode TCP transport derived by copying Zquic, removing excluded features, and incrementally converting its surviving transport mechanisms to TCP. A separately tested Zpkt module supplies AF_XDP packet I/O, registered application-buffer backing, scheduler integration, and explicit ring ownership. Each conversion phase must preserve a working client/server, dedicated Rx/Tx ownership, bounded resources, and asynchronous teardown; integration through ZiMxPlugin preserves existing Ztcp/Ztls applications. Final acceptance includes kernel TCP interoperability and reproducible performance measurements, without assuming a performance improvement or imposing numerical performance gates.

## How the existing system works, per this document

Applications use Ztcp and Ztls through ZiMultiplex, whose installed plugin selects an alternative transport and allocator path while the no-plugin path uses kernel transport. Zquic already separates protocol Rx and Tx ownership and supplies link/stream callbacks, acknowledgment tracking, recovery, flow control, congestion handling, and retained buffers. Its current establishment depends on TLS secrets and TLS-carried transport parameters, while transmission encrypts retained plaintext ranges into final packet backing. Existing framework facilities provide scheduler execution, layered buffer geometry, plugin allocator adapters, telemetry interfaces, and staged teardown contracts.

Findings:

- **[Nit] Undefined project concept — lines 12, 47, 501, 509: `QIR`.** The document repeatedly requires deleting QIR and locating its dependencies, but never expands or briefly explains the term or directly links its documentation. The overall proposal remains understandable, but a fresh reader cannot identify what capability this exclusion removes or distinguish its scope from the separately listed encryption, migration, and multiple-stream removals. Add a short definition or a specific documentation link at first use.

No Blocker or Major comprehension findings. Every section could be paraphrased; deliberately deferred declarations, capacity formulas, file lists, and retirement events were treated as implementation-planning work rather than missing architectural explanations.

Reading coverage: the complete persona and target lines **1–617**, including tables and the setup-exchange diagram. DetailedRange: **N/A**; the document has no Detailed Implementation section. Review was strictly read-only and limited to those two files; linked targets, source, prior reports, review context, memory, and conversation history were not inspected. No document standard or code-level completeness standard was applied. Fresh conversation isolation was enabled; exclusion of host instruction files remains unverified.

## Author disposition after Stage 6

The QIR terminology finding is resolved by the author's definition: QUIC Interop Runner, integrated for Zquic in zhttp/interop with zhttp/itest coverage because its H3 tests require Zhttp. The draft now defines/links QIR and distinguishes external test integration from transport features. The author also reported the new ZiMxPlugin allocator count argument; the draft was synchronized to the current source. These are post-review updates, not a re-audit; the paraphrase and finding above preserve the original reviewer result.
