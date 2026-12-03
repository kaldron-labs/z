# Rebuild Phases 8 and 9

Prerequisite: Phase 6 must complete before any module build/test in these phases.
All builds use the existing Clang debug configuration and shared eight-slot GNU
make jobserver through `/tmp/naming-repair/make.py`. Root runs socket-capable
suites through `/tmp/naming-repair/phase89_test.py`; child executors do not request
interactive approvals.

## Independent naming audit

The Phase 9 mappings were inspected against current owning declarations and
implementations. Zpb's `ioGrow` is the namespace-local allocation growth policy;
`ctorState` gathers field state before the separate constructor/allocation
operations. Zprotoc's `symbolKind`, `mapSymbol`, `arraySymbol`, and `unionSymbol`
change only the owned classification and temporary names; generated names and
collision diagnostics are preserved.

Zgrpc's CallCore claim/rollback and send-credit functions are independent atomic
operations, rather than numbered completion stages. ClientWorkT/ServerWorkT
failure/result actions respond to independently arriving protocol, application,
and timer events. EndpointCalls' start/stop families preserve the ordered
continuations recorded in `naming_zgrpc_execution.md`. BodyBuilder's effective
message limit and buffer-growth policy have no wrappers requiring their old
suffixes. The obsolete `allocatedBuf_` row is superseded by direct writer-owned
storage in the pre-existing implementation.

A corrected identifier lexer that recognizes numeric separators confirms all
2 Zpb and 28 Zgrpc old conditional tokens are absent from owned C++ roles. In
20 changed C++ files, literal/comment/numeric-token sequences match HEAD exactly
after normalizing only the three prescribed header include basename changes.
No source repair was required by this independent audit.

## Header verification

Actual `distdir` targets were run for `zpb/itest`, `zgrpc/itest`, and
`zgrpc/interop`, each using a task-owned temporary directory. The output contained
`zpbtestutil.hh`, `zgrpcwire.hh`, and `zgrpcmatrix.hh`, respectively. Each current
header has the prescribed lowercase basename guard. The regenerated Makefiles
list them under `noinst_HEADERS`; `install-data` dry runs passed. Temporary
distribution output was removed after checking it. This verifies inclusion in
distribution and intentional exclusion from public installation.

## Build and test results

Pending the Phase 6 prerequisite.
