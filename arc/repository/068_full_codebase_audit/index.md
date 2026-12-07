# Repository-wide zverify audit

The audit covers the C++ tree at `60ae14235`, the last of 18 commits that
preserved the pending working snapshot. The changes through `ab748a3c7`
add the pull request workflow and its archive entry. The C++ sources and
verifier are identical at those revisions.

The source and syntax checks selected 1,646 files in 32 modules,
including tests, utilities, examples, integration sources, and Zpkt
backends. A supplemental source pass selected 37 maintained or reference
files outside the verifier's module source roles. All four PGXS C files
and all 33 packaging compiler invocations passed syntax checks. The
packaging Windows-dependency fixture was parsed with the Linux libraries.
The unused MSVC reference and historical C source in the archive have
no supported compiler contexts in this audit.

## Verification results

- `zverify` completed semantic checks for 941 of 942 translation units
  and all 693 headers. The remaining translation unit deliberately
  rejects a foreign FIX schema, as reproduced by CTest
  `ZfixSendSchemaTest-1`. That source received the lexical checks.
- Four headers needed the same include prerequisites their tests use.
  Semantic retries covered `ZmCondition.hh` with `ZmPLock.hh`,
  `ZtBuiltin.hh` with `ZuTraits.hh`, and `ZuMArray.hh` and `ZuVArray.hh`
  with `ZuArray.hh`.
- All 27 additional MinGW compilation contexts completed semantic
  analysis, including the IOCP implementation and multiplexer. These
  were cross-target static checks. The 71 verifier regression tests
  passed on the native host.
- The C++ verifier emitted 289 diagnostics marked `proven` and 4,678
  review notes. The former included 260 callback-capture diagnostics,
  19 enum declarations, nine `ZuAddr` calls, and one template constraint.
  Source review traced many of the callback diagnostics to explicit
  waits and shutdown fences and identified two fixture timeout paths
  with unsafe lifetimes.
- The audit respected 301 suppression directives in 134 source files.
  The one enum suppression intentionally tests named-enum recognition
  in [ZuCmpTest.cc](../../../zu/test/ZuCmpTest.cc).

The semantic pass reused 268 validated ASTs and generated fresh ASTs for
674 translation-unit contexts. It used recorded compiler arguments where
available and derived standalone arguments for 63 of the fresh contexts.
The fresh pass used a compact Clang AST projection and include aliases
that kept the audited module's declarations visible. Six representative
native contexts produced the same preprocessed code after normalizing
include spelling. The installed verifier applied the repository rules.

The separate Markdown pass checked 1,002 files across the baseline and
the CI documentation change. It found 1,739 missing local link targets
and 927 unresolved anchors, all in archive files. Five skill descriptions
received review notes.

## Confirmed source findings

- Nineteen fixed-underlying unnamed enumeration declarations in zhttp
  (14), zum (3), ztc (1), and zutcp (1) violate the enum guideline.
  Examples occur in [ZhttpH2.hh](../../../zhttp/src/ZhttpH2.hh),
  [ZumMgmt.hh](../../../zum/src/ZumMgmt.hh), and
  [ztcagent_daemon.hh](../../../ztc/src/ztcagent_daemon.hh).
  [Enum guidance](../../../docs/cpp.md#enums)
- The `disconnect` callback overload at line 102 has a defaulted type
  parameter that can be supplied explicitly. A compile-only probe using
  `AbortCli` verified that deduction rejects a non-callable type and that
  the explicit second template argument admits it to overload resolution.
  [Declaration](../../../zutcp/src/ZutcpCliCxn.hh)
- The two const `HTTPBuilder` accessors use `ZuAddr` at runtime. The
  calls are dependent on `Catalog`. The manual scan found them regardless
  of whether the enclosing accessor was instantiated in a compile context.
  [Accessors](../../../zmcp/src/ZmcpServer.hh)
- The header pass reported nine `ZuAddr` calls in `ZuUnion` construction,
  assignment, and destruction callbacks. Source review also found
  `ZuAddr` in the runtime placement-new branch of `ZuUnion::p`. The
  shared `new_` and `ptr` methods use it in both evaluation modes,
  including calls from the MCP response builder.
  [Union storage](../../../zu/src/ZuUnion.hh)
  [Builder callers](../../../zmcp/src/ZmcpServer.hh)
- The supplementary source pass found one 98-column violation in the
  FlatBuffers packaging consumer. The module-specific filename check
  has no role for the unused `zu/ref` example.
  [Consumer](../../../packaging/tests/fb/main.cc)
  [Reference](../../../zu/ref/ZuMSVCIntrin.cc)

## Callback lifetime review

- The AF_PACKET failure test waits for the Tx callback to assign the
  result and post the completion semaphore before the borrowed locals can
  expire. Both diagnostics at that callback are false positives.
  [Failure test](../../../zpkt/test/ZpktAfpInstanceTest.cc)
- The FIX recovery and replacement test cases drain or stop their
  network owner before their function-scope state expires. The replacement
  tests also post a `ZmBlock` fence to the same Rx owner. The four
  corresponding `state` capture diagnostics are false positives.
  [Recovery case](../../../zfix/itest/recovery_swap.hh)
  [Replacement cases](../../../zfix/itest/session_io_test.cc)
- The native FIX load acceptor waits without a deadline after a timed
  sampling failure. The wait keeps the sampled result and semaphore alive
  until the Rx callback publishes the result. Both diagnostics at that
  callback are false positives.
  [Load acceptor](../../../zfix/util/load_native.cc)
- The FIX setup test posts a callback borrowing loop-local semaphores
  to network Rx. Its timeout assertions record failure and continue.
  The subsequent snapshot blocks on application Rx and Tx, which are
  distinct shards. On a network Rx stall the test can leave the loop
  with no completion fence for the callback. Both captures at this
  callback share that lifetime problem.
  [Setup timeout case](../../../zfix/itest/session_io_test.cc)
- The HTTP transport cleanup test releases its blocked network Tx
  callback and stops the multiplexer on both exits. Both diagnostics
  at its gate callback are false positives.
  [Cleanup test](../../../zhttp/test/ZhttpTransportContractTest.cc)
- The DPDK loop test wakes Rx and waits without a deadline on the
  timeout path. The Mellanox and Solarflare loop fixtures also wait
  for their Rx turn, and the Solarflare overflow fixture stops the
  scheduler before its capture targets expire. These fifteen packet
  diagnostics are false positives.
  [DPDK](../../../zpkt/itest/zpktdklooptest.cc)
  [Mellanox](../../../zpkt/test/ZpktMlxTest.cc)
  [Solarflare](../../../zpkt/test/ZpktSfTest.cc)
- The AF_XDP completion-queue fixture reuses a semaphore after earlier
  timed waits. A late signal could remain pending when the fixture
  waits for the new Tx callback. The subsequent stop normally fences
  Tx retirement, so the four capture diagnostics at the new callback
  remain under review for the error path.
  [AF_XDP fixture](../../../zpkt/itest/zpktpackettest.cc)
- The QUIC native UDP queue fixture waits for terminal delivery. Its
  timeout path posts cancellation to the same Tx shard and blocks until
  the cancellation completion returns. The six captures in the initial
  Tx turn remain live through both paths.
  [QUIC fixture](../../../zquic/itest/zquicnativeudpqueuetest.cc)
  [Cancellation](../../../zquic/src/Zquic_.hh)
- The TLS Rx stub test keeps its `client` alive through scheduler
  shutdown. Its loop-local `drained` semaphore has a shorter lifetime.
  A drain timeout records failure and continues, and the later timed
  waits can also fail. The loop can then destroy `drained` and dispose
  of the wire buffer while the fixture's queued Rx turns can still
  access them.
  [TLS Rx stub](../../../ztls/test/ZtlsRxStubTest.cc)
- The userspace TCP integration fixtures generate many diagnostics for
  semaphored dispatch and for scope-owned multiplexers. The DPDK pair,
  raw IP, and native stack fixtures await the posted completion before
  reading their borrowed results. The native mux fixtures keep their
  referenced state alive through owner shutdown. These callbacks
  illustrate the verifier's limited model of semaphore synchronization
  and teardown fences.
  [DPDK pair](../../../zutcp/itest/zutcpdpdktest.cc)
  [Raw IP](../../../zutcp/itest/zutcpiptest.cc)
  [Native stack](../../../zutcp/itest/zutcpstacktest.cc)
  [Native mux](../../../zutcp/itest/zutcpmxtest.cc)
- Userspace TCP unit callbacks use unconditional Tx completion waits
  or stop the scheduler while their fixture state is still in scope.
  The retry test also cancels outstanding waiters on the Tx shard
  before scheduler shutdown.
  [Checksum](../../../zutcp/test/ZutcpChecksumTest.cc)
  [Data](../../../zutcp/test/ZutcpDataTest.cc)
  [Runtime](../../../zutcp/test/ZutcpRuntimeTest.cc)

## Fixed-underlying enum sites

| File | Lines |
| --- | --- |
| [Zhttp.hh](../../../zhttp/src/Zhttp.hh) | 39 |
| [ZhttpFieldImpl.hh](../../../zhttp/src/ZhttpFieldImpl.hh) | 500 |
| [ZhttpH2.hh](../../../zhttp/src/ZhttpH2.hh) | 52, 68 |
| [ZhttpH2Hub.hh](../../../zhttp/src/ZhttpH2Hub.hh) | 224, 773, 815, 826 |
| [ZhttpH3.hh](../../../zhttp/src/ZhttpH3.hh) | 44, 2121, 2122 |
| [ZhttpNative.hh](../../../zhttp/src/ZhttpNative.hh) | 87 |
| [ZhttpClientCancelTest.cc](../../../zhttp/test/ZhttpClientCancelTest.cc) | 764, 2534 |
| [ztcagent_daemon.hh](../../../ztc/src/ztcagent_daemon.hh) | 44 |
| [pinghttp.cc](../../../zum/example/pinghttp.cc) | 323 |
| [ZumMgmt.hh](../../../zum/src/ZumMgmt.hh) | 150 |
| [zumd.hh](../../../zum/src/zumd.hh) | 92 |
| [ZutcpCxn.hh](../../../zutcp/src/ZutcpCxn.hh) | 169 |
