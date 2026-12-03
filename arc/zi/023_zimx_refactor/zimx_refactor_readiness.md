# Implementation readiness review: `zimx_refactor_plan.md`

* **Target:** [zimx_refactor_plan.md](zimx_refactor_plan.md)
* **Reviewed range:** lines 186–261, starting at `## Detailed implementation`; earlier sections were read for context
* **Context:** [zimx_refactor.md](zimx_refactor.md)
* **Reviewers:** implementation readiness — completed; codebase details — completed; style — completed
* **Result:** Not ready for implementation. Two blockers and several major gaps require design decisions or a closed file inventory.

## Findings

### 🔴 IR-1 — The file boundary is open

* **Plan lines:** 191–232, 234–238
* **Evidence:** The detailed table presents the files to change, then tells the implementer to find and update other dependents. The search already missed [`zfix/util/load_native.cc`](./zfix/util/load_native.cc), whose server and client paths call `attachAFXDP` after constructing `ZiMultiplex`, and [`ztls/test/ZtlsRxStubTest.cc`](./ztls/test/ZtlsRxStubTest.cc), whose provider binds itself after mx construction.
* **Why this blocks work:** The implementer must choose new files and migration behavior outside the reviewed plan. The stated per-file rationale requirement cannot be checked.
* **Required change:** Run the repository-wide usage search during planning, add every expected file and its exact change to the table, and turn the final search into a verification gate: any newly found file requires an explicit plan revision before implementation.
* **Raised by:** implementation readiness, codebase details.

### 🔴 IR-2 — The backend contract is not defined

* **Plan lines:** 193–201; architecture context at 111–135
* **Evidence:** [`ZiMxPlugin`](./zi/src/ZiMultiplex.hh) currently has allocator, start/stop, `rx`, `listen`, `connect`, `udp`, `recv`, `send`, `disconnect`, `close`, and `wake`, but built-in code also owns listener/connect requests, kernel registration, completion helpers, telemetry, and watchers. The plan calls for “required common completion hooks” without naming them.
* **Why this blocks work:** A fresh implementer must decide the interface and ownership boundary that make the extraction possible. Those choices affect `Zutcp::Instance` and both default backends.
* **Required change:** Specify every added or changed virtual method and common helper with a signature, access level, owning shard, callback and error behavior, and mapping to the current `ZiMultiplex` method. State where listener/connect/connection objects and registries live and how the backend calls common completion functions.
* **Raised by:** implementation readiness, codebase details.

### 🟡 IR-3 — `zutcp` construction order is still unresolved

* **Plan lines:** 207–209, 214–226; architecture context at 144–161
* **Evidence:** [`Zutcp::Instance::init`](./zutcp/src/Zutcp.cc) currently takes `ZiMultiplex*` and an already bound `Zpkt::Nif`, then reads device geometry, creates pools and allocator wrappers, and assigns queue owners. [`ZutcpTest::Context`](./zutcp/test/ZutcpTestInstance.hh) constructs `MxStorage<M>` before its `Instance` base, so the plugin it would need to pass to that mx does not yet exist. The test fixture also accepts derived `M` types.
* **Why this matters:** “Prepare the plugin before constructing mx” does not identify the new input contract or the fixture layout. A move-only plugin pointer cannot be passed from a later-constructed base.
* **Required change:** Give the exact new `init` signature and owned interface-name type, repeat-init rules, and the ordered `mx(this)` setup steps. Define how the test `Zpkt::Nif` is selected by name, how `Context` owns the plugin before mx while supporting derived `M`, and what remains valid after each failure.
* **Raised by:** implementation readiness, codebase details.

### 🟡 IR-4 — Constructor binding failure has no complete rollback contract

* **Plan lines:** 193–197; architecture context at 94–107
* **Evidence:** [`ZiMultiplex` construction and destruction](./zi/src/ZiMultiplex.cc) currently create common maps, publish to the manager, and finalize the plugin in the destructor. If a derived `mx(this)` throws during construction, the `ZiMultiplex` destructor does not run. An externally retained plugin may still hold a raw pointer to the failed object.
* **Why this matters:** A failed device open or pool reservation can leave an unusable plugin, leaked resources, or a dangling owner pointer. The plan promises cleanup but does not assign each action.
* **Required change:** Define a transactional bind: precise pre-bind common state, derived resource acquisition, failure catch/rollback, base pointer clearing without re-entering derived binding, manager publication only after success, and whether the same plugin may be retried with a new mx. Test each failure point.
* **Raised by:** implementation readiness.

### 🟡 IR-5 — The Zfix fixture cannot follow the proposed order as written

* **Plan lines:** 227–229
* **Evidence:** [`zfix/itest/transport_fixture.hh`](./zfix/itest/transport_fixture.hh) constructs `m_mx` in the fixture constructor. Its later `init()` resets the device, initializes the packet environment, creates a Nif, and attaches the plugin. `zfix/util/load_native.cc` has the same post-construction pattern in two paths.
* **Why this matters:** Selection cannot move to the mx constructor without moving or splitting device preparation. Current setup failures are returned as `bool`; constructor-time failures need an explicit reporting path.
* **Required change:** Specify the new member order or factory that prepares plugin configuration before `m_mx`, the bound setup in `mx(this)`, how the fixture and native loader expose failures, and the exact server/client call-site changes.
* **Raised by:** codebase details.

### 🟡 IR-6 — Test plugin constructors still require an existing mx

* **Plan lines:** 203–205, 209–213, 230–232
* **Evidence:** `MxPlugin` in [`ZiIOBufTest.cc`](./zi/test/ZiIOBufTest.cc), `RxPlugin` in [`ZiRxTest.cc`](./zi/test/ZiRxTest.cc), and test plugins in [`ZdbFBTest.cc`](./zdb/test/ZdbFBTest.cc) and [`ZquicBufferTest.cc`](./zquic/test/ZquicBufferTest.cc) take an mx pointer during construction. The plan tells callers to construct those plugins first but does not change the constructors or delayed uses of the pointer.
* **Why this matters:** The proposed order is impossible for these fixtures until their own binding step replaces constructor-time mx access.
* **Required change:** For each test plugin, remove the mx constructor parameter, defer mx-dependent behavior to binding, and state any assertions that must move. Include the provider in [`ZtlsRxStubTest.cc`](./ztls/test/ZtlsRxStubTest.cc), which also invokes `mx(mx_)` after construction.
* **Raised by:** codebase details.

### 🟡 IR-7 — The work has no buildable checkpoints

* **Plan lines:** 186–240
* **Evidence:** The detailed section is a file table without ordered phases or intermediate test gates.
* **Why this matters:** Moving both backends and all dependents at once makes it difficult to identify when API, ownership, or platform behavior regressed.
* **Required change:** Define ordered, buildable checkpoints for the plugin API and caller migration, Linux backend extraction, Windows backend extraction, and final verification. Name the build/test command and required result for each checkpoint.
* **Raised by:** implementation readiness.

### 🟡 IR-8 — Verification names outcomes but not reproducible cases

* **Plan lines:** 203–232, 242–259
* **Evidence:** “Preserve”, “migrate”, “affected tests”, and “changed test programs” omit exact executables and assertions. The benchmark clause does not identify a workload, metric, or baseline. The sanitizer and valgrind clause does not provide commands. `ZiMxConfig.hh` is said to have a “corresponding configuration field” without naming `epollMaxFDs` and its Linux guard.
* **Why this matters:** A tester cannot tell whether default selection, binding failure, restart, socket completion, and native plugin behavior have each passed.
* **Required change:** Name test binaries and cases per modified test file, including default backend identity, wake/stop/restart, constructor failure without manager publication, raw pointer clearing, resource cleanup, and retry. State Linux and Windows commands, sanitizer/valgrind commands or precise project targets, and the benchmark workload/metric if performance comparison is required. Name `epollMaxFDs` in the configuration row.
* **Raised by:** implementation readiness, codebase details, style.

### 🟢 IR-9 — Minor document noise

* **Plan lines:** 188–189, 261
* **Evidence:** “The following is one implementation list” is redundant, and the EGM provenance line appears after engineering verification steps.
* **Suggested change:** Start directly with the file table and keep provenance outside the implementation instructions or omit it.
* **Raised by:** style.

## Readiness decision

The backend interface and file boundary are blockers. The other major findings
should be addressed before implementation begins because they affect the
construction graph, rollback behavior, and the ability to verify both default
and application plugins. This report does not change the design document.
