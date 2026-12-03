## Latest requested cleanup — completed 2026-11-20

The user-requested macro/type/include/formatting pass is complete. It uses the
updated project `.clang-format`, preserving the user's configuration file.
Internal macros use `Ztls_CamelCase`; build tunables use guarded
`ZtlsCamelCase` defaults. Deleted the entire old Engine.hh77–102 compatibility
block and unused stringification helpers, deprecated aliases/markers and other
unnecessary C aliases. Array extents use ZuTraits; branch hints and compile-time
assertions use ZuLikely/ZuUnlikely and ZuAssert. Dependent Zquic macro callers
were migrated without compatibility aliases. P384 HPKE availability now follows
its overrideable provider switch consistently.

Anonymous structs/unions were replaced with named types throughout Ztls,
including Context, HandshakeProps and Ech. Client CA names are a borrowed span;
ticket-request fields are flattened. The OpenSSL async header/public aliases and
combined StreamRecord bitfield declaration requested earlier are retained.
Includes follow the layer order; each library header first includes guarded
ZtlsLib.hh. Manual house-style corrections cover hard8-column tabs for909 data
members, friend/namespace/constructor layout, prose comments and awkward aggregate
initializers. No trailing whitespace or repeated blank lines remain. Only three
unbreakable test literals exceed98 columns; fixture bytes/licenses are preserved.

Authoritative current-source evidence under `macro-cleanup/`:

- `build-final.log`: full Ztls build passed without compiler diagnostics.
- `validation-results.json`: Ztls unit21/122, integration3/15, native vault1/1;
  age allfive modes both directions and HTTP request/output/error checks passed;
  Zquic full build plus unit25/248 and integration1/6 passed.
- `validated-source.json` / `validated-source-drift.json`: exact snapshot, no drift.
- `header-results.json`: all27 library headers compile standalone.
- `defaults-results.json`: override/preprocessor checks and disabled-provider
  syntax checks passed; all tunables guarded and requested overrides honored.
- `review/REPORT.md`: independent review; all concrete findings corrected.
- `completion-audit.json`: all86 C++ files checked, no naming/guard/anonymous
  violations; libcrypto required and present, libssl absent.
- `whitespace-audit.json`: no trailing/repeated whitespace; three literal-only
  line-length exceptions. Native repeated-pause integration retains the known
  ASan makecontext/swapcontext support warning; no sanitizer failure occurred.

This focused pass does not claim completion of the larger original REBUILD
matrix. Its unfinished phases and interrupted QIR run below remain historical
pending work; no old network/benchmark jobs were resumed for this cleanup.
All checks for this focused pass are terminal. The shared broker is retired.
All source changes remain uncommitted; the dirty starting worktree was preserved.

# Ztls C++ repair execution

Status: Ztls implementation/source audit complete and frozen; dependent REBUILD validation in progress.

The starting worktree at `92423e40ac2f1585a9a73cc1705a69831a828a9d` was already
dirty. Its source archive, diff and tracked-file hashes are retained under
`/home/ubuntu/ztls-repair2-evidence/pre-rebuild/ztls-repair2-start`.
Existing repairs and unrelated worktree changes were preserved.

## Verification policy

The user's later instruction to adopt [REBUILD.md](./REBUILD.md) supersedes the
plan's separate GCC/release configurations and unconditional clean rebuild.
All remaining verification uses the existing Linux x86-64 Clang ASan configuration,
`/usr`, with DPDK, SQLite and Gtk enabled, PostgreSQL and QuickFIX disabled.
Builds are reused and batched. All top-level make calls share one eight-slot
GNU-compatible FIFO jobserver through
`/home/ubuntu/ztls-repair2-evidence/run-make`; recursive makes inherit it.
Subagents own independent phases. No Ztls dependency source may be changed.
Completed phases are frozen. Disabled top-level modules are skipped, including
`zdb_pq` and the commented-out `zdash` traversal.

## Defect coverage

| Defect | Implementation | Evidence currently available |
| --- | --- | --- |
| D1: block comments | Converted 709 comments in 33 scoped C++ files with a lexical scanner; strings, raw strings, character literals, directives and disabled diagnostics were protected. License text and standalone license files were retained. | Original conversion verified unchanged non-comment tokens. Independent review matched all nine upstream licensing notices to the source archive after marker/whitespace normalization. Final lexical scan: 86 C++ files, zero real block comments; all 82 extant source license preambles match baseline, including nine upstream notices. `final-audit/lexical-results.json`. |
| D2: behavioral function-pointer members | Virtual crypto factories/contexts, digest selection, named hooks, typed RNG/extension collector, virtual message emission and owned signature verifiers. Deleted the unused extension decoder type. | Native crypto, mixed-provider supplementary encryption, complete raw handshakes and verifier retirement tests pass at the latest focused checkpoint. All 53 Linux translation units parse without errors; 1,062 typed data-member declarations contain zero function-pointer members. Native boundaries are inventoried in `final-audit`. |
| D3: C prefix/tail storage | Complete concrete contexts use their own first-base named ZmNHeap. Fusion GCM widths inherit the common context, own their GHASH arrays and implement growth/setup. Virtual destructors clear secret state and release native resources. | Secondary-base fixture verifies nonzero interface offset, correct behavior, one destructor, safe pre-release clearing and matching heap release. Fusion width/alignment checks and native provider-failure tests pass. |
| D4: C tag/typedef declarations | Native type definitions and forwards, normal using aliases at the foreign module boundary, framework state enums. Hash/callback declaration macros were removed. | Complete lexical/AST review finds no owned legacy C tag typedefs, legacy owned type names, fake super storage or offset-zero assertions. OpenSSL/native OS type spellings remain at their boundaries. |
| D5: names/files | Six engine file renames, native PascalCase types, camelCase members and new virtual methods, updated includes/build inputs/maintained documentation and Zquic callers. | Complete [name map](ztls_repair2_names.json): 71 type mappings, 51 baseline tag aliases, six file renames, removed aliases and RecordPublisher. Final AST/name/navigation audit passed; dependent rebuilds remain in progress. |

## Ownership inventory

| Family | Creator and lifetime | Destruction, failures and secrets |
| --- | --- | --- |
| Algorithm descriptors | Static complete OpenSSL/Fusion provider objects; catalogs borrow const pointers/references. | Virtual factories construct contexts; descriptors are never sliced or prefix-copied. |
| EC key exchange | Concrete named heap, owned by handshake or HPKE caller. | Destructor frees private EC key and BN context; public backing is an owned secret array. Derivation and deletion are separate. |
| EVP/KEM key exchange | Concrete named heap; explicit KEM mode selects native operation. | Destructor releases EVP private key and native get1-encoded public-key backing. Partial native failure preserves the original caller ownership contract. |
| Cipher contexts | Concrete OpenSSL/Fusion named heaps. | Virtual destruction frees EVP state or clears/releases expanded AES keys and block state. Native initialization failure deletes the constructed object. |
| AEAD contexts | Concrete OpenSSL/Fusion named heaps; direction fixed at creation. | Required virtual IV/vector/decrypt operations; serial capability methods and explicit unsupported errors with zero written bytes. Destructors clear static IV/serial state and release native/key state. |
| Fusion GCM storage | Constructed 128/256-bit inherited storage on separate named heaps; aligned types and allocation checks. | Each derived destructor clears its GHASH array; base destruction clears expanded keys. Growth clears displaced tables. |
| Hash/HMAC | Named concrete SHA and HMAC heaps. | Native-state clone constructs a new object without copying a vptr. Finalization never deletes. Snapshot/reset independence is tested. HMAC rejects snapshot with NOT_AVAILABLE, leaves output/state unchanged and returns null for unsupported clone. |
| Clock/RNG/stateless hooks | Statically retained or embedded borrowed interfaces, installed in Context. | No allocation per record and no owner reference churn. Owners outlive connections. |
| Signing/chain verification | Credential holders embed concrete virtual providers and own native keys/stores. | Native cleanup is deterministic; existing paused signing jobs retain their independent resume/retire protocol. |
| VerifySignature | Certificate provider transfers a concrete named-heap object to Cxn. | Exactly-once release after verification, malformed/unexpected input, provider rejection, reset or teardown. Native destructor owns the EVP public key. |
| Tickets/compression | Named TicketKey heap or caller-owned compression emitter; static decompressor. | Ticket secret arrays are wiped. Compression arrays have normal C++ lifetimes; delegation remains explicit. |
| Message/extension hooks | Stack record/raw emitters, statically retained Zquic collector. | Real inheritance and virtual calls replace self pointers and function-address identity checks. |

The Fusion one-shot supplement path now checks actual concrete type and matching
AES rounds once at the operation boundary. Generic providers, secondary-base
wrappers and different key widths use their virtual supplementary operation only
after all ciphertext/tag output is available. The native fused fast path remains.

## Retained native boundaries

- OpenSSL `ASYNC_start_job` entry functions and RSA_METHOD fixture callbacks
  retain their C-compatible signatures because those native APIs require them.
- The ticket EVP helpers accept callback parameters with the native ticket-key
  signature; they do not store callback tables in engine objects.
- `VaultStoreFn` and `ZtlsVaultStoreFn` use C++ alias syntax. The exported
  `ZtlsVaultStore` dynamic-module factory keeps its required C linkage/ABI.
- The object test interposes the native `EC_POINT_point2oct` C entry point to
  inject a single encoding failure and observes final native-key release through
  OpenSSL ex-data cleanup. This does not modify libcrypto.
- Existing ZmFn signature continuations are owned scheduling/retirement state,
  not a replacement C dispatch table.
- SIMD pointer casts describe native vectors; no cast assumes an enclosing
  object begins at its interface address. Whole-object clearing remains only
  for non-polymorphic value state. Fusion ECB key storage now owns its native
  arrays through a noncopyable object with deterministic destruction and explicit
  field reset.

## Current validation

The complete pre-publication-audit Ztls pipeline passed: 21 unit executables /
122 top-level tests, 3 integration executables / 15 tests, and the native vault
interop executable / 1 test (`phase3-ztls-owned-*`). The EC failure regression
passed after the ownership repair (`ownership-fix-after.tap`). Fresh age reference
round trips passed in both directions for all five modes, and the HTTP example
passed request/output bytes, usage/port diagnostics and output-open failure
checks (`phase3-age-reference-final.log`, `phase3-http-example-final.log`).

The final audit then found retained behavioral function-pointer fields in
`RecordSink`. They are now replaced by a borrowed `RecordPublisher` interface:
mandatory virtual publication and optional ready notification. `PacketTarget`
is the concrete transport publisher, preserving Tx shard checks and payload
telemetry before publication. No context pointer or callback table remains.
Packet tests now also check ready ordering, tail identity and publication failure.
The complete final pipeline passed: build without compiler warnings, 21 unit
executables / 122 tests, 3 integration executables / 15 tests, native vault
interop / 1 test, age reference round trips in all five modes both directions,
and HTTP byte/diagnostic/output-failure checks. The full source-model audit is [recorded here](/home/ubuntu/ztls-repair2-evidence/final-audit/REPORT.md). Current runtime evidence is
`phase3-publisher-*`; `source-checkpoint-publisher-final.json` records the
source/build-input snapshot. The repeated-pause native integration retains the
known ASan makecontext/swapcontext support warning; assertions passed.

REBUILD phase status:

| Phase | Status | Evidence |
| --- | --- | --- |
| 1: foundation | Passed, frozen unchanged | 137 test executables, 2,245 top-level tests; `rebuild-foundation/phase-1-*`. |
| 2: Ztcp | Passed, frozen unchanged | 3 executables, 7 tests; `rebuild-foundation/phase-2-*`. |
| 3: Zdbus | Passed and frozen unchanged | 7 executables, 26 tests; `rebuild-foundation/phase-3-*`. |
| 3: Ztls | Passed and frozen | `phase3-publisher-*`: unit21/122, itest3/15, vault1/1, age and HTTP reference checks. |
| 5: Zpkt | Passed, frozen unchanged | 6 unit executables, 18 tests; all AF_XDP lifecycle/filter/wake/standalone and DPDK integration cases passed without skips; `rebuild-linux/phase5-results.json`. |
| 4: Zquic | Passed and frozen unchanged | 25 unit executables / 248 tests, 1 integration executable / 6 tests; `phase4-zquic/results.json`. |
| 6, 8, 15 | Running as dependency gates allow | Shared eight-slot jobserver; current configuration only. |
| 14: Zdb | Passed unchanged | Full build; 5 executables / 110 tests; `rebuild-branches/14-*`. |
| 16: Zrl | Passed, unchanged | 2 executables / 2 tests; `rebuild-branches/16-*`. |
| 19: Zgtk | Required build/unit passed, unchanged | 1 executable / 1 test. Extra Xvfb integration assertions pass but process reports independently reproduced native GTK/fontconfig leak; `rebuild-branches/19-summary.json`. |
| 7, 9–13, 17–18 | Pending dependency gates | Current enabled modules only. |
| 15: zdb_pq; 20: zdash | Skipped | Disabled/commented-out top-level traversal. |

All evidence paths in the table are below `/home/ubuntu/ztls-repair2-evidence`.
Completed implementation-stage temporary files were moved there; test fixtures
and phase owners clean newly created temporary/crash residue. No existing user
files or unrelated dirty changes were removed.

## Remaining completion audit

Finish current REBUILD phases and integration/reference/example checks; record
current source hashes, warning scans, lexer/AST inventories, linkage, complete
maps and frozen dependency comparisons. Record unsupported-platform checks
separately. The previously identified optimized-libcrypto Memcheck report remains
external historical evidence and is not silently suppressed or claimed fixed.
Do not mark this repair complete until the current implementation and all
required current-configuration checks have authoritative passing evidence.

The EC initialization failure regression first reproduced premature native-key
release and an ASan crash on caller release (`ownership-probe-before.tap`). The
repair detaches the transfer-on-success reference before deleting the partial
context; `ownership-fix-after.tap` proves zero native releases before caller
release and exactly one afterward. Owning native sign/verify hooks,
crypto context bases and Fusion ECB storage are noncopyable.

The extra Zgtk Xvfb startup integration reports 320 leaked bytes in three native
fontconfig/expat/Pango/GLib allocations. An independent ASan program containing
only `gtk_init`, a short wait and return (no Z libraries) reproduces the same
report. Both reports remain unsuppressed; native dependency implementations were
not modified. Evidence and the minimal source/linkage are retained in
`rebuild-branches/19-summary.json` and `native-gtk-probe.*`.

Phase6 exposed independently reproduced fixture defects in Zutcp integration
tests. The open phase permits dependent-module repairs: `zutcptlsapptest` links
Ztls; libZutcp itself is not a Ztls dependency. The fixes in
`zutcp/itest/zutcpstacktest.cc`, `zutcpdpdktest.cc` and `zutcprecovery.py` preserve
successful buffer detachment, explicitly test refusal metadata preservation,
gate concurrent completion during a pool-admission snapshot, snapshot callback
state before self-destruction, and allow independently progressed duplex SEQ
while retaining the first reopening ACK frontier. Original failures, GDB and
Valgrind/ASan evidence are retained. Independent final source review found no
remaining concrete issue (`rebuild-linux/phase6-independent-review.md`). The
full repaired native/UDP/kernel matrix is running; no final Phase6 pass is
claimed yet.
