# Residual C++ audit repairs

Repaired the confirmed source findings from the
[repository-wide audit](../068_full_codebase_audit/index.md).

- Replaced all 19 fixed-underlying unnamed declarations. Compact fields
  keep their explicitly sized storage types. Wide masks, role IDs, and
  slot sentinels use typed constants.
  [Enum sites](../068_full_codebase_audit/index.md#fixed-underlying-enum-sites)
- Restricted the TCP disconnect callback's template parameter so an
  explicit template argument cannot bypass substitution.
  [TCP callback](../../../zutcp/src/ZutcpCliCxn.hh)
- Reserved `ZuAddr` for constant evaluation in the union storage paths
  and used ordinary address-taking in the MCP accessors. Union storage
  still handles alternatives that overload unary `&`.
  [Union](../../../zu/src/ZuUnion.hh)
  [MCP response builder](../../../zmcp/src/ZmcpServer.hh)
- Fenced the FIX gate on network Rx before the two borrowed semaphores
  leave scope. In the TLS stub fixture, finish the posted drain after a
  timeout and detach the provider's wire view on its owner before freeing
  the buffer. The AF_XDP restart case now waits for the completion of its
  own submission, so a signal from a previous timed wait cannot satisfy it.
  [FIX setup](../../../zfix/itest/session_io_test.cc)
  [TLS stub](../../../ztls/test/ZtlsRxStubTest.cc)
  [AF_XDP fixture](../../../zpkt/itest/zpktpackettest.cc)
- Added the direct includes needed to parse four public headers on their
  own and wrapped the overlong FlatBuffers consumer line.
  [ZmCondition](../../../zm/src/ZmCondition.hh)
  [ZtBuiltin](../../../zt/src/ZtBuiltin.hh)
  [ZuMArray](../../../zu/src/ZuMArray.hh)
  [ZuVArray](../../../zu/src/ZuVArray.hh)
  [FlatBuffers consumer](../../../packaging/tests/fb/main.cc)

## Verification

- Source and syntax checks returned zero findings over the original
  1,646-file audit scope. The FlatBuffers consumer also passed its
  supplementary syntax check.
- All 14 focused tests passed. They covered five foundation tests,
  four network unit tests, the kernel and AF_XDP FIX session tests
  over TCP and TLS, and the AF_XDP sender case. AF_XDP tests ran in
  private network namespaces.
- Compile probes covered union storage with an overloaded address-of
  operator and positive and negative explicit TCP callback constraints.
  The ztc agent, Zum bootstrap, and ping HTTP consumer passed syntax
  checks using their recorded flags.
- Semantic checks completed for all 22 affected module files without
  compiler or coverage gaps. Seven callback diagnostics in the FIX
  and TLS fixtures remain false positives. The network Rx fence,
  the unconditional drain after a timed failure, and the fixture
  shutdown paths establish the reported captures' lifetimes.

## Follow-up on callback diagnostics

Added line-level suppressions at the five FIX and TLS callback sites.
Each comment identifies the Rx fence or completion wait that keeps the
borrowed state alive.
